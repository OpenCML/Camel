// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Runs one command for a synchronous caller and ends its whole process tree when it stops making
 * progress.
 *
 * `spawnSync(..., { timeout })` ends only the process it started; the programs that process started go
 * on. A synchronous caller therefore runs its command through this file: it is a separate node process
 * that starts the command so that its tree can be named (`test/tools/kill-tree.mjs`), waits for it
 * asynchronously, and ends the tree when the limit passes.
 *
 * A limit on the total is the wrong instrument for a build on a shared host: every step rebuilt at a
 * width of one or two is slow, not hung, and a total bound ends a build that is still working. With
 * `--stall-ms` the command is watched for progress instead: the step number of a `[k/n]` line moving
 * means it is working, and the tree is ended only when that number has not changed for the given time.
 * There is no total limit in that mode.
 *
 * Usage: node run-limited.mjs --timeout-ms <n> --result <file> [--shell] [--cwd <dir>] -- <command line>
 *        node run-limited.mjs --stall-ms <n> --result <file> [--shell] [--cwd <dir>] -- <command line>
 *
 * The command's output goes to this process's own stdio. `<file>` receives
 * `{"code": <exit code or null>, "signal": <or null>, "timedOut": <bool>, "stalled": <bool>,
 * "seconds": <n>, "lastProgress": {"step", "atSeconds"} | null, "tokenTimedOut": false,
 * "tokenWaitSeconds": 0, "tokenObtained": false}`; the exit code of this process is the
 * command's, or 124 when a limit ended it. The token fields are read by `scripts/lib/job.mjs` and are
 * constant: a run holds a slot before it starts and never waits for a token, so exit 125 is gone with it.
 */

import { spawn, spawnSync } from './child-process.mjs'
import fs from 'node:fs'
import { DETACH_TREE, killProcessTree } from '../../test/tools/kill-tree.mjs'
import { splitCommand } from './job.mjs'

const argv = process.argv.slice(2)
const split = argv.indexOf('--')
const options = argv.slice(0, split)
const line = argv.slice(split + 1).join(' ')
const valueOf = (name) => options[options.indexOf(name) + 1]
const timeoutMs = options.includes('--timeout-ms') ? Number(valueOf('--timeout-ms')) : 0
const stallMs = options.includes('--stall-ms') ? Number(valueOf('--stall-ms')) : 0
const resultFile = valueOf('--result')
const shell = options.includes('--shell')
const cwd = options.includes('--cwd') ? valueOf('--cwd') : undefined
const started = Date.now()

function seconds() {
    return Math.round((Date.now() - started) / 100) / 10
}

function finish(result, code) {
    fs.writeFileSync(resultFile, JSON.stringify({ seconds: seconds(), ...result }))
    process.exit(code)
}

const watching = stallMs > 0
const child = shell
    ? spawn(line, {
          cwd,
          shell: true,
          detached: DETACH_TREE,
          stdio: watching ? ['ignore', 'pipe', 'pipe'] : 'inherit',
          windowsHide: true,
      })
    : (() => {
          const [program, ...args] = splitCommand(line)
          return spawn(program, args, {
              cwd,
              detached: DETACH_TREE,
              stdio: watching ? ['ignore', 'pipe', 'pipe'] : 'inherit',
              windowsHide: true,
          })
      })()

let ended = false
let lastProgress = null
let lastProgressAt = started
const STEP = /\[(\d+)\/(\d+)\]/g

// A run no longer queues for a token: it holds a slot before it starts, and every stage inside it runs
// at a fixed width, so nothing it prints means "waiting my turn". The result's token fields stay for
// the callers that read them (`scripts/lib/job.mjs`) and now say the one thing that is true: no wait,
// no token, no token timeout. `--token-wait-ms` is accepted and not read, so a caller that still
// passes it keeps working.
const tokenWaitSeconds = () => 0

function note(line) {
    for (const match of line.matchAll(STEP)) {
        const step = `[${match[1]}/${match[2]}]`
        if (lastProgress && lastProgress.step === step) continue
        lastProgress = { step, atSeconds: seconds() }
        lastProgressAt = Date.now()
    }
}

/**
 * The CPU seconds the tree has used, or null where the platform cannot say. The generator prints a
 * `[k/n]` line only when an edge finishes, so a build whose whole width is inside one long compile line
 * prints nothing for minutes while every core is busy; a growing CPU time is what says it is working,
 * and it is read from the same process group the tree runs in.
 */
function cpuProbe(pid, done) {
    if (process.platform === 'win32') {
        // The tree's processes and their kernel and user times, in 100 ns ticks, from the process table
        // itself: this platform can say what a whole tree has used, and nothing smaller will do.
        const script = [
            `$root = ${Number(pid)}`,
            '$all = @(Get-CimInstance Win32_Process | Select-Object ProcessId, ParentProcessId, KernelModeTime, UserModeTime)',
            '$set = New-Object System.Collections.Generic.HashSet[int]',
            '[void]$set.Add($root)',
            'do { $added = $false; foreach ($p in $all) { if ($set.Contains([int]$p.ParentProcessId) -and $set.Add([int]$p.ProcessId)) { $added = $true } } } while ($added)',
            '$ticks = [int64]0',
            'foreach ($p in $all) { if ($set.Contains([int]$p.ProcessId)) { $ticks += [int64]$p.KernelModeTime + [int64]$p.UserModeTime } }',
            '[math]::Round($ticks / 1e7, 2)',
        ].join('\n')
        const probe = spawn('powershell', ['-NoProfile', '-NonInteractive', '-Command', script], { windowsHide: true })
        collect(probe, done, (text) => {
            const value = Number(text.trim())
            return Number.isFinite(value) ? value : null
        })
        return
    }
    const probe = spawn('ps', ['-o', 'cputimes=', '-g', String(pid)])
    collect(probe, done, (text) =>
        text
            .split('\n')
            .map((one) => Number(one.trim()))
            .filter((one) => Number.isFinite(one))
            .reduce((sum, one) => sum + one, 0),
    )
}

// The probe's own output, handed to `done` once: a probe that cannot answer hands over null, which the
// watcher reads as "no CPU fact this time" rather than as "not working".
function collect(probe, done, parse) {
    let text = ''
    probe.stdout.setEncoding('utf8')
    probe.stdout.on('data', (chunk) => {
        text += chunk
    })
    probe.on('error', () => done(null))
    probe.on('close', (code) => done(code === 0 ? parse(text) : null))
}

if (watching) {
    // Line-buffered, so a step number split across two reads is still read whole.
    for (const stream of [child.stdout, child.stderr]) {
        let pending = ''
        stream.setEncoding('utf8')
        stream.on('data', (chunk) => {
            const out = stream === child.stdout ? process.stdout : process.stderr
            out.write(chunk)
            pending += chunk
            const lines = pending.split(/\r?\n/)
            pending = lines.pop() ?? ''
            for (const one of lines) note(one)
        })
    }
}

// The total limit is only asked for by callers that mean it; a watched run has none.
const timer =
    timeoutMs > 0
        ? setTimeout(() => {
              ended = true
              killProcessTree(child)
              finish({ code: null, signal: null, timedOut: true, stalled: false, lastProgress }, 124)
          }, timeoutMs)
        : null
let lastCpu = null
let cpuSampleInFlight = false
// Two facts say the build is working: a step finished, or the tree used more CPU than it had. Either one
// starts the wait again, so a build whose whole width is inside one long compile is not ended for
// printing nothing.
function sampleCpu() {
    if (cpuSampleInFlight) return
    cpuSampleInFlight = true
    cpuProbe(child.pid, (cpu) => {
        cpuSampleInFlight = false
        if (cpu === null || cpu === undefined) return
        // The first sample says what the tree has used, not that it is working: only a later sample that
        // is higher than it is evidence.
        if (lastCpu !== null && cpu > lastCpu) lastProgressAt = Date.now()
        lastCpu = cpu
    })
}
const watcher = watching
    ? setInterval(() => {
          sampleCpu()

          if (Date.now() - lastProgressAt < stallMs) return
          ended = true
          killProcessTree(child)
          finish({ code: null, signal: null, timedOut: true, stalled: true, tokenTimedOut: false, tokenWaitSeconds: 0, tokenObtained: false, lastProgress }, 124)
      }, Math.min(15000, Math.max(1000, Math.floor(stallMs / 4))))
    : null
child.on('error', () => {
    if (timer) clearTimeout(timer)
    if (watcher) clearInterval(watcher)
    finish({ code: null, signal: null, timedOut: false, stalled: false, lastProgress, error: true }, 127)
})
child.on('close', (code, signal) => {
    if (timer) clearTimeout(timer)
    if (watcher) clearInterval(watcher)
    if (!ended) {
        finish({ code, signal, timedOut: false, stalled: false, tokenTimedOut: false, tokenWaitSeconds: 0, tokenObtained: false, lastProgress }, code ?? 1)
    }
})