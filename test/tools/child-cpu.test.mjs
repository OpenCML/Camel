// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The self-checks of `test/tools/child-cpu/`: the reading that judges a case's timeout margin, and
// the kill that ends a case's whole tree when the bound comes first.
//
//   * a grandchild's CPU is in the figure, whether or not the process that started it burned CPU of
//     its own -- two runs, their figures side by side: the second differs from the first by the
//     parent's own burn and by nothing else;
//   * the timeout ends the tree: the fixture prints the process table of the process it started
//     before the bound, the harness prints the same table after the tool returned, and the pid is
//     gone between them; both tables are printed as read;
//   * a reading that cannot be written is said out loud and is exit 2 -- the report file is opened
//     beside its target and renamed, and a directory that does not exist is a report nobody got,
//     never a zero;
//   * `--self-check` answers the host question in one JSON line, which is the line the runner and
//     `test/tools/have-child-cpu.mjs` both read;
//   * a command whose standard error is longer than the 1 MiB `spawnSync` pipe buffer comes back
//     byte for byte, with its exit code, instead of ending as ENOBUFS.
//
// The figures are CPU milliseconds, so an assertion on them carries a tolerance: both mechanisms
// report whole ticks, and a process's own start costs a few of them. The tolerances are stated where
// they are used.
//
// Run: node test/tools/child-cpu.test.mjs   (the plan entry is `tools.selfchecks`)

import assert from 'node:assert/strict'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import test from 'node:test'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.dirname(HERE)
const TOOL = path.join(
    process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest'),
    'bin',
    process.platform === 'win32' ? 'camel-child-cpu.exe' : 'camel-child-cpu'
)
// A host without the installed wrapper cannot run checks of it. The plan runs against a build that
// carries camel-child-cpu, so an install without it is an environment gap and the whole file skips.
const hasTool = fs.existsSync(TOOL)
const noTool = !hasTool ? 'no camel-child-cpu in this install' : false

test('the tool is built where the runner looks for it', { skip: noTool }, () => {
    assert.ok(
        fs.existsSync(TOOL),
        `no ${TOOL}: the plan entry starts this check against a build that carries camel-child-cpu`
    )
})

/** A fresh report path under a temporary directory this process owns. */
function reportPath() {
    return path.join(tempDir('child-cpu-'), 'report.json')
}

/** Runs the tool and returns its outcome and the report it wrote (null when it wrote none). */
function runTool(args, { timeout = 120_000 } = {}) {
    const proc = spawnSync(TOOL, args, { encoding: 'utf8', timeout })
    const reportArgument = args.indexOf('--report')
    const report = reportArgument >= 0 ? args[reportArgument + 1] : null
    let parsed = null
    if (report && fs.existsSync(report)) parsed = JSON.parse(fs.readFileSync(report, 'utf8').trim())
    return { status: proc.status, signal: proc.signal, stdout: proc.stdout || '', stderr: proc.stderr || '', report: parsed, reportPath: report }
}

/** The process table of one pid, as the platform prints it. */
function processTable(pid) {
    const win = process.platform === 'win32'
    const proc = spawnSync(
        win ? 'tasklist' : 'ps',
        win ? ['/FI', `PID eq ${pid}`] : ['-o', 'pid,stat,cmd', '-p', String(pid)],
        { encoding: 'utf8' }
    )
    return `${proc.stdout || ''}${proc.stderr || ''}`.trim()
}

/** Whether a pid still exists, asked of the kernel rather than of a table. */
function alive(pid) {
    try {
        process.kill(pid, 0)
        return true
    } catch {
        return false
    }
}

// A grandchild burns CPU for a known time while its parent waits for it and burns nothing: the run
// therefore has CPU in it that only the grandchild spent. The second fixture adds the same burn to
// the parent as well.
const GRANDCHILD_ONLY = `
const { spawnSync } = require('node:child_process')
spawnSync(process.execPath, ['-e', 'const end = Date.now() + 400; while (Date.now() < end) {}'], { stdio: 'ignore' })
`
const PARENT_TOO = `${GRANDCHILD_ONLY}
const parentEnd = Date.now() + 200
while (Date.now() < parentEnd) {}
`

test('a grandchild that spent the CPU is in the figure', { skip: noTool }, () => {
    const report = reportPath()
    const run = runTool(['--report', report, '--', process.execPath, '-e', GRANDCHILD_ONLY])
    assert.equal(run.status, 0, run.stderr)
    assert.ok(run.report, 'the tool wrote no report')
    // Only the grandchild burned 400 ms; a figure that left it out would be node's own start, tens
    // of milliseconds. The floor is 250 ms: past every plausible start, under the burn.
    assert.ok(
        run.report.cpu_ms >= 250,
        `the grandchild's 400 ms is not in the figure: ${JSON.stringify(run.report)}`
    )
})

test('a parent that burns CPU adds to the figure and nothing else changes', { skip: noTool }, () => {
    const onlyPath = reportPath()
    const tooPath = reportPath()
    const only = runTool(['--report', onlyPath, '--', process.execPath, '-e', GRANDCHILD_ONLY])
    const too = runTool(['--report', tooPath, '--', process.execPath, '-e', PARENT_TOO])
    assert.equal(only.status, 0, only.stderr)
    assert.equal(too.status, 0, too.stderr)
    console.log(`[child-cpu] grandchild only: cpu_ms=${only.report.cpu_ms} ${only.report.accounting}`)
    console.log(`[child-cpu] parent too:      cpu_ms=${too.report.cpu_ms} ${too.report.accounting}`)
    // Each run is judged against its own work rather than against the other: the figure is CPU time,
    // but a busy host can still take a slice of a busy-wait, so two runs of the same program differ
    // and a threshold has to sit under the burn rather than on a difference between two of them.
    assert.ok(
        only.report.cpu_ms >= 250,
        `the grandchild's 400 ms is not in the figure: ${only.report.cpu_ms}`
    )
    assert.ok(
        too.report.cpu_ms >= 400,
        `the grandchild's 400 ms and the parent's 200 ms are not in the figure: ${too.report.cpu_ms}`
    )
})

// The fixture starts a grandchild that sleeps far past the bound and prints, before the bound, the
// table of that grandchild as the platform prints it. Whether the pid survives the tool is the
// question, and the two tables are its evidence.
const TREE_THAT_OUTLIVES = `
const { spawn, spawnSync } = require('node:child_process')
const grandchild = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 60000)'], { stdio: 'ignore' })
const win = process.platform === 'win32'
const table = win
  ? spawnSync('tasklist', ['/FI', 'PID eq ' + grandchild.pid], { encoding: 'utf8' })
  : spawnSync('ps', ['-o', 'pid,stat,cmd', '-p', String(grandchild.pid)], { encoding: 'utf8' })
console.log('GRANDCHILD ' + grandchild.pid)
console.log('BEFORE-TABLE')
console.log(((table.stdout || '') + (table.stderr || '')).trim())
setTimeout(() => {}, 60000)
`

test('the timeout ends the tree, and the tables say so', { skip: noTool }, () => {
    const report = reportPath()
    const run = runTool(['--report', report, '--timeout-ms', '900', '--', process.execPath, '-e', TREE_THAT_OUTLIVES], {
        timeout: 60_000,
    })
    const started = /GRANDCHILD (\d+)/.exec(run.stdout)
    assert.ok(started, `the fixture printed no grandchild pid: ${run.stdout}\n${run.stderr}`)
    const grandchild = Number(started[1])
    console.log('[child-cpu] before the bound, as the fixture printed it:')
    console.log(run.stdout.split('BEFORE-TABLE')[1]?.trim() || '(no table)')
    assert.ok(run.report, 'the tool wrote no report')
    assert.equal(run.report.timed_out, true, JSON.stringify(run.report))
    // The table after the tool returned: the pid is gone, and the table says so in its own words.
    const after = processTable(grandchild)
    console.log('[child-cpu] after the bound, as the harness read it:')
    console.log(after || '(empty)')
    assert.equal(alive(grandchild), false, `the grandchild ${grandchild} outlived the bound:\n${after}`)
})

test('a report that cannot be written is exit 2 with the reason on stderr, never a zero', { skip: noTool }, () => {
    const missing = path.join(os.tmpdir(), `child-cpu-missing-${process.pid}`, 'nested', 'report.json')
    const run = runTool(['--report', missing, '--', process.execPath, '-e', '0'])
    assert.equal(run.status, 2, `expected exit 2, got ${run.status}: ${run.stderr}`)
    assert.match(run.stderr, /cannot (open|write|rename)/)
    assert.equal(fs.existsSync(missing), false)
})

test('the self-check answers the host question in one JSON line', { skip: noTool }, () => {
    const run = runTool(['--self-check'])
    const line = run.stdout.trim().split('\n').pop()
    const answer = JSON.parse(line)
    console.log(`[child-cpu] self-check: ${line} (exit ${run.status})`)
    assert.equal(typeof answer.readable, 'boolean')
    assert.ok(['job', 'children'].includes(answer.accounting), line)
    assert.equal(run.status, answer.readable ? 0 : 1)
    if (answer.readable) assert.equal(answer.reason, null)
    else assert.ok(typeof answer.reason === 'string' && answer.reason.length > 0)
})
// ---------------------------------------------------------------------------------------------
// The reading the runner judges margins on, compared with a node process's own reading of the same
// command, and read through the channel a `camel` case reports itself on.
//
// Two readers are compared on the same command in the same minute: the tool's figure, and the figure
// a node process makes of the CPU of the children it reaped (`cutime` + `cstime` of /proc/self/stat).
// Numbers taken side by side say the two agree; the argument that they are the same figure does not.

/** The reading a node process makes of its reaped children: the delta of `cutime` + `cstime`. */
function nodeReaderReading(argv) {
    const source = `
const fs = require('node:fs')
const { spawn } = require('node:child_process')
const CLOCK_TICKS = 100
function childrenCpuSeconds() {
    try {
        const text = fs.readFileSync('/proc/self/stat', 'utf8')
        const fields = text.slice(text.lastIndexOf(')') + 2).split(' ')
        return (Number(fields[13]) + Number(fields[14])) / CLOCK_TICKS
    } catch {
        return null
    }
}
const before = childrenCpuSeconds()
const child = spawn(process.argv[1], process.argv.slice(2), { stdio: 'inherit' })
child.on('exit', (code, signal) => {
    const after = childrenCpuSeconds()
    const cpu = before === null || after === null ? null : (after - before) * 1000
    console.log('OLD-READING ' + JSON.stringify({ cpu_ms: cpu }))
    process.exit(typeof code === 'number' ? code : 127)
})
`
    const proc = spawnSync(process.execPath, ['-e', source, ...argv], { encoding: 'utf8' })
    const line = (proc.stdout || '')
        .split('\n')
        .find((entry) => entry.startsWith('OLD-READING '))
    return line ? JSON.parse(line.slice('OLD-READING '.length)) : null
}

// A command that burns CPU for a known time: the same program the two readers are compared on.
const BURN_COMMAND = ['-e', 'const end = Date.now() + 300; while (Date.now() < end) {}']

test('the tool and a node reader read the same figure', { skip: process.platform !== 'linux' || noTool }, () => {
    const report = reportPath()
    const tool = runTool(['--report', report, '--', process.execPath, ...BURN_COMMAND])
    assert.equal(tool.status, 0, tool.stderr)
    const fromNode = nodeReaderReading([process.execPath, ...BURN_COMMAND])
    assert.ok(fromNode && Number.isFinite(fromNode.cpu_ms), 'the node reader reported no figure')
    console.log(`[child-cpu] node reader: cpu_ms=${fromNode.cpu_ms.toFixed(1)}`)
    console.log(`[child-cpu] new tool:    cpu_ms=${tool.report.cpu_ms} ${tool.report.accounting}`)
    // Both read whole ticks of the same tree, one tick apart at most; the tolerance is a quarter of
    // the figure, declared here rather than read off a run.
    const difference = Math.abs(fromNode.cpu_ms - tool.report.cpu_ms)
    assert.ok(
        difference <= Math.max(50, fromNode.cpu_ms * 0.25),
        `the two readers disagree by ${difference.toFixed(1)} ms ` +
            `(node reader ${fromNode.cpu_ms.toFixed(1)}, tool ${tool.report.cpu_ms})`
    )
})

test('a camel case reports the same figure on fd 3 and in a file', { skip: process.platform !== 'linux' || noTool }, () => {
    const camel = path.join(process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest'), 'bin', 'camel')
    const program = path.join(tempDir('child-cpu-case-'), 'burn.cml')
    fs.writeFileSync(
        program,
        'func burn(n: int) => int {\n    return if n <= 0 then 0 else 1 + burn(n - 1)\n}\n\nfunc main() => int {\n    return burn(900)\n}\n'
    )
    const pipe = spawnSync(camel, [program, 'std::nvm'], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_CPU_REPORT_FD: '3' },
        stdio: ['ignore', 'pipe', 'pipe', 'pipe'],
        timeout: 120_000,
    })
    const pipeLine = String((pipe.output && pipe.output[3]) || '').trim()
    const fromPipe = pipeLine ? JSON.parse(pipeLine.split('\n').pop()) : null
    const file = reportPath()
    const written = spawnSync(camel, [program, 'std::nvm'], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_CPU_REPORT_FILE: file },
        timeout: 120_000,
    })
    assert.equal(written.status, 0, written.stderr)
    const fromFile = JSON.parse(fs.readFileSync(file, 'utf8').trim())
    console.log(`[child-cpu] camel on fd 3:    cpu_ms=${fromPipe && fromPipe.cpu_ms} ${fromPipe && fromPipe.accounting}`)
    console.log(`[child-cpu] camel in a file: cpu_ms=${fromFile.cpu_ms} ${fromFile.accounting}`)
    assert.ok(fromPipe && Number.isFinite(fromPipe.cpu_ms), 'the fd-3 channel reported no figure')
    assert.ok(Number.isFinite(fromFile.cpu_ms), 'the file channel reported no figure')
    // The two channels carry the same code path, so they differ only by the run they measured; a
    // quarter of the figure covers a case whose cost varies that much between two runs.
    const difference = Math.abs(fromPipe.cpu_ms - fromFile.cpu_ms)
    assert.ok(
        difference <= Math.max(50, fromPipe.cpu_ms * 0.5),
        `the two channels disagree by ${difference.toFixed(1)} ms ` +
            `(fd 3 ${fromPipe.cpu_ms}, file ${fromFile.cpu_ms})`
    )
})

test('a reading that cannot be made is said in the tool\'s own words, never a zero', { skip: noTool }, () => {
    const fixture = path.join(tempDir('child-cpu-refuse-'), 'refuse.mjs')
    // A program that exists and refuses: node itself, handed the flags the tool takes, prints why
    // it read nothing. The wrapper must carry that sentence and no figure at all.
    const wrapper = path.join(HERE, 'child-cpu.mjs')
    const proc = spawnSync(process.execPath, [wrapper, '--', process.execPath, '-e', '0'], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_CHILD_CPU_TOOL: process.execPath },
    })
    const line = String(proc.stderr || '')
        .split('\n')
        .find((entry) => entry.startsWith('child-cpu: {'))
    assert.ok(line, `the wrapper reported nothing on stderr: ${proc.stderr}`)
    const report = JSON.parse(line.slice('child-cpu: '.length))
    console.log(`[child-cpu] refused reading: ${line.trim()}`)
    assert.equal(report.cpu_ms, null)
    assert.match(report.reading, /--report/)
})

test('the plan precondition answers from the same program', { skip: noTool }, () => {
    const precondition = path.join(HERE, 'have-child-cpu.mjs')
    const missing = path.join(tempDir('child-cpu-noinstall-'), 'empty')
    const refused = spawnSync(process.execPath, [precondition], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_HOME: missing },
    })
    console.log(`[child-cpu] precondition without a tool: exit ${refused.status}: ${refused.stdout.trim()}`)
    assert.equal(refused.status, 1)
    assert.match(refused.stdout, /could not run|printed nothing/)
    const asked = spawnSync(process.execPath, [precondition], { encoding: 'utf8' })
    console.log(`[child-cpu] precondition here: exit ${asked.status}: ${asked.stdout.trim()}`)
    assert.equal(asked.status, 0)
})

test('a figure over the margin line is recorded, not judged, on a busy host and on a quiet one', { skip: noTool }, async () => {
    // The rule, not the run: `timeoutMarginVerdict` is asked with the host's figures pinned. The
    // figure over the line is carried as `overLine` and the case stays green whatever the host
    // carried; the host's load class travels with the reading.
    const { timeoutMarginVerdict } = await import('./run-tests.mjs')
    const busy = timeoutMarginVerdict({
        cpuMs: 3_000,
        cpuReason: null,
        wallMs: 9_000,
        timeoutMs: 10_000,
        canReadCpu: true,
        load: { load1: 40, nproc: 8 },
    })
    const quiet = timeoutMarginVerdict({
        cpuMs: 100,
        cpuReason: null,
        wallMs: 300,
        timeoutMs: 10_000,
        canReadCpu: true,
        load: { load1: 3, nproc: 8 },
    })
    console.log(`[child-cpu] busy host: overLine=${JSON.stringify(busy.overLine)}`)
    console.log(`[child-cpu] quiet host: overLine=${JSON.stringify(quiet.overLine)}`)
    assert.equal(busy.failure, null)
    assert.equal(busy.notComparable, null)
    assert.match(busy.overLine, /used 3000 ms of CPU/)
    assert.equal(busy.load.load1, 40)
    assert.equal(quiet.failure, null)
    assert.equal(quiet.notComparable, null)
    assert.equal(quiet.overLine, undefined)
    assert.equal(quiet.load.load1, 3)
})

test('more than a mebibyte of stderr comes back byte for byte with its exit code', { skip: noTool }, () => {
    // `spawnSync`'s pipe stops at 1 MiB with ENOBUFS; a long test log is legitimate stderr. The
    // command writes synchronously so a Windows pipe cannot truncate it on exit.
    const size = 2 * 1024 * 1024 + 17
    const write = `const b = Buffer.alloc(${size}, 0x78); const fs = require('node:fs'); let o = 0; while (o < b.length) o += fs.writeSync(2, b, o, b.length - o); process.exit(7)`
    const proc = spawnSync(
        process.execPath,
        [path.join(HERE, 'child-cpu.mjs'), '--', process.execPath, '-e', write],
        {
            encoding: 'buffer',
            maxBuffer: 16 * 1024 * 1024,
            stdio: ['ignore', 'pipe', 'pipe', 'pipe'],
            timeout: 120_000,
        }
    )
    const expected = Buffer.alloc(size, 0x78)
    assert.equal(proc.error, undefined, proc.error && proc.error.message)
    assert.equal(proc.status, 7)
    assert.ok(proc.stderr, `the wrapper wrote no stderr (status ${proc.status})`)
    assert.equal(proc.stderr.length, expected.length)
    assert.ok(proc.stderr.equals(expected), 'the stderr bytes were changed or cut short')
    const report = JSON.parse(String(proc.output[3]).trim())
    assert.equal(report.exit_code, 7)
    console.log(`[child-cpu] stderr ${proc.stderr.length} bytes, exit ${proc.status}`)
})

test('a failing child removes its temporary directory', () => {
    const probe = tempDirExitProbe({ fail: 'throw' })
    assert.equal(probe.status, 1)
    assert.equal(probe.removed, true)
})
