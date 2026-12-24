// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Run one command and report the CPU time (user + system) the kernel charged it and every process it
// started. This is the reading the runner's timeout margin is judged against: the process tree's own
// CPU time, not the wall clock, by the rule on the shared host (the rule (a)):
//
//   "改量 CPU 时间，不量墙钟。共享主机上的墙钟随负载漂移 ... 进程的 CPU 时间（用户态 + 内核态）基本
//    不随负载变"
//
// The reading itself is `camel-child-cpu`'s (`test/tools/child-cpu/main.cpp`): a job object's
// accounting on Windows, the delta of `getrusage(RUSAGE_CHILDREN)` on Linux and macOS, the same
// number in milliseconds on all three. This wrapper keeps the channel the runner reads: one JSON
// line on file descriptor 3, opened by the runner as a fourth pipe, with the command's own standard
// output and standard error untouched.
//
//   node test/tools/child-cpu.mjs -- <command> [args...]
//
// Why the figure is not read here: a node process can read its children's CPU only as the delta of
// `cutime` + `cstime` in /proc/self/stat, a file no platform but Linux has. The read lives in a
// program of its own so that the same judgement is possible on every platform and the figure is the
// same one on the host the gate runs on. That program writes its report to a file (`--report`)
// rather than to a descriptor, because a native process on Windows is given descriptors 0, 1 and 2
// and nothing else.
//
// A reading that cannot be made is `cpu_ms: null` with the tool's own words in `reading`; the runner
// fails a test whose margin has no reading, because a margin the runner cannot read is not a bound.
// `CAMEL_CHILD_CPU_TOOL` names another tool: the self-checks use it to ask what happens where the
// reading is refused.
//
// The command's exit status is this process's status: a signal that killed the command is raised
// against this process too, so the test's record keeps the command's own `signal` and not this
// wrapper's.

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.dirname(HERE)

/** The tool that makes the reading: `CAMEL_CHILD_CPU_TOOL`, else the install's bin, else this tree. */
function toolPath() {
    if (process.env.CAMEL_CHILD_CPU_TOOL) return process.env.CAMEL_CHILD_CPU_TOOL
    const home = process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest')
    return path.join(
        home,
        'bin',
        process.platform === 'win32' ? 'camel-child-cpu.exe' : 'camel-child-cpu'
    )
}

/** The reading, on file descriptor 3 when the runner opened it, on standard error otherwise. */
function writeReport(report) {
    const line = `${JSON.stringify(report)}\n`
    try {
        fs.writeSync(3, line)
    } catch {
        console.error(`child-cpu: ${line.trim()}`)
    }
}

/** The last bytes a file holds, enough to quote the tool's final sentence in a reason. */
function tailOf(file, limit = 8192) {
    let fd
    try {
        fd = fs.openSync(file, 'r')
        const size = fs.fstatSync(fd).size
        const start = Math.max(0, size - limit)
        const buffer = Buffer.alloc(size - start)
        if (buffer.length > 0) fs.readSync(fd, buffer, 0, buffer.length, start)
        return buffer.toString('utf8')
    } catch {
        return ''
    } finally {
        if (fd !== undefined) fs.closeSync(fd)
    }
}

/** Copies a file's bytes to standard error without holding them in memory. */
function forwardFile(file) {
    let fd
    try {
        fd = fs.openSync(file, 'r')
        const buffer = Buffer.alloc(64 * 1024)
        let position = 0
        for (;;) {
            const read = fs.readSync(fd, buffer, 0, buffer.length, position)
            if (read === 0) break
            position += read
            let written = 0
            while (written < read) written += fs.writeSync(2, buffer, written, read - written)
        }
    } finally {
        if (fd !== undefined) fs.closeSync(fd)
    }
}

/** The JSON line the tool wrote, or the reason there is none. */
function readToolReport(file, stderrTail) {
    let text
    try {
        text = fs.readFileSync(file, 'utf8')
    } catch (error) {
        const said = String(stderrTail || '')
            .trim()
            .split('\n')
            .filter(Boolean)
            .pop()
        return {
            cpuMs: null,
            reading: said
                ? `the reading tool wrote no report (${error.code || error.message}): ${said}`
                : `the reading tool wrote no report (${error.code || error.message})`,
            timedOut: null,
        }
    }
    try {
        const report = JSON.parse(text.trim())
        return {
            cpuMs: Number.isFinite(report.cpu_ms) ? report.cpu_ms : null,
            reading: Number.isFinite(report.cpu_ms)
                ? null
                : report.reading || 'the reading tool reported no CPU figure',
            timedOut: report.timed_out ?? null,
        }
    } catch (error) {
        // Half a line is what a killed tool leaves behind; it is a reason, not a zero.
        return {
            cpuMs: null,
            reading: `the reading tool's report is not JSON (${error.message}): ${text.slice(0, 120)}`,
            timedOut: null,
        }
    }
}

const separator = process.argv.indexOf('--')
if (separator < 0 || separator + 1 >= process.argv.length) {
    console.error('child-cpu: usage: node test/tools/child-cpu.mjs -- <command> [args...]')
    process.exit(2)
}
const argv = process.argv.slice(separator + 1)
const tool = toolPath()
const directory = fs.mkdtempSync(path.join(os.tmpdir(), 'child-cpu-'))
const reportFile = path.join(directory, 'report.json')
const stderrFile = path.join(directory, 'stderr')
// Standard output is inherited: the command's output goes to the runner's own pipes unchanged.
// Standard error goes to a file and is copied back below: `spawnSync`'s pipe stops at Node's 1 MiB
// buffer with ENOBUFS, while a test's log may be longer than that (a program's stderr is its log).
// File descriptor 3 is not inherited but pointed at /dev/null, so nothing the command starts can
// write into the report pipe or keep its read end open after this wrapper exits.
const stderrFd = fs.openSync(stderrFile, 'w')
let proc
try {
    proc = spawnSync(tool, ['--report', reportFile, '--', ...argv], {
        stdio: ['inherit', 'inherit', stderrFd, 'ignore'],
    })
} finally {
    fs.closeSync(stderrFd)
}
const reading = readToolReport(reportFile, tailOf(stderrFile))

writeReport({
    cpu_ms: reading.cpuMs,
    exit_code: typeof proc.status === 'number' ? proc.status : null,
    signal: proc.signal ?? null,
    error: proc.error ? proc.error.message : null,
    reading:
        reading.reading ||
        (proc.error ? `cannot start the reading tool ${tool}: ${proc.error.message}` : null),
    timed_out: reading.timedOut,
})
if (proc.error) {
    // The tool never existed: the runner's log keeps the reason, and the exit status below is this
    // wrapper's own (127: nothing ran).
    console.error(`child-cpu: cannot run ${tool}: ${proc.error.message}`)
} else if (fs.existsSync(stderrFile)) {
    forwardFile(stderrFile)
}
try {
    fs.rmSync(directory, { recursive: true, force: true })
} catch {
    /* the report is read and the log copied; a temporary directory left behind is not a reading */
}
if (proc.signal) {
    // Die of the same signal as the tool, which died of the same signal as the command: the runner's
    // record names the command's own end.
    try {
        process.kill(process.pid, proc.signal)
    } catch {
        /* fall through to the status below */
    }
}
process.exit(typeof proc.status === 'number' ? proc.status : 127)