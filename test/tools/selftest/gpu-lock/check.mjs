// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Self-test of the machine-wide GPU case lock, across two runner processes. The first runner holds
// the lock while its case sleeps; the second must not start its case until the first has left, and
// its wait line must name the first runner's case and pid -- our own holder metadata, not a process
// table reading. Run directly, or by `test/tools/selftest/run.mjs`.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawn } from '../../../../scripts/lib/child-process.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '..', '..', '..', '..')
const runner = path.join(repoRoot, 'test', 'tools', 'run-tests.mjs')
const planA = path.join(here, 'lock-a.plan.toml')
const planB = path.join(here, 'lock-b.plan.toml')
const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-gpu-lock-selftest-'))
const events = path.join(scratch, 'events.txt')
const lockPath = path.join(scratch, 'camel-gpu-case.lock')
const releaseFile = path.join(scratch, 'release-a')
const waitNeedle = "waiting for the machine's GPU case lock:"
const cards =
    '0, GPU-lock-0, 1000, 24576, lock card 0\n' +
    '1, GPU-lock-1, 5000, 24576, lock card 1\n'
const problems = []

function runnerEnv(name) {
    const env = {
        ...process.env,
        CAMEL_TEST_GPU_LOCK_PATH: lockPath,
        CAMEL_TEST_GPU_CARDS: cards,
        CAMEL_SELFTEST_LOCK_EVENTS: events,
        CAMEL_SELFTEST_LOCK_NAME: name,
        CAMEL_SELFTEST_LOCK_HOLD_MS: '800'
    }
    // Only the first case waits for the checker's release; the second holds the lock for its own
    // short case once it has it.
    if (name === 'a') env.CAMEL_SELFTEST_LOCK_RELEASE_FILE = releaseFile
    return env
}

function startRunner(planPath, name) {
    const child = spawn(process.execPath, [runner, '--backends', 'all', '--jobs', '1', planPath], {
        cwd: repoRoot,
        env: runnerEnv(name),
        stdio: ['ignore', 'pipe', 'pipe']
    })
    const record = { child, name, pid: child.pid, output: '', closed: false, status: null, signal: null }
    record.done = new Promise((resolve) => {
        child.stdout.on('data', (data) => {
            record.output += data.toString()
        })
        child.stderr.on('data', (data) => {
            record.output += data.toString()
        })
        child.on('error', (error) => {
            record.output += `\nspawn error: ${error.message}\n`
            record.closed = true
            resolve(record)
        })
        child.on('close', (code, signal) => {
            record.closed = true
            record.status = code
            record.signal = signal
            resolve(record)
        })
    })
    return record
}

async function waitForStart(name, a, timeoutMs = 30000) {
    const started = Date.now()
    while (Date.now() - started < timeoutMs) {
        if (fs.existsSync(events)) {
            const lines = fs.readFileSync(events, 'utf8').split(/\r?\n/)
            if (lines.some((line) => line.startsWith(`start ${name} `))) return true
        }
        if (a.closed) return false
        await sleep(25)
    }
    return false
}

async function waitForOutput(record, needle, timeoutMs = 45000) {
    const started = Date.now()
    while (Date.now() - started < timeoutMs) {
        if (record.output.includes(needle)) return true
        if (record.closed) return false
        await sleep(50)
    }
    return record.output.includes(needle)
}

async function waitClosed(record, timeoutMs = 90000) {
    const timeout = new Promise((resolve) => setTimeout(() => resolve('timeout'), timeoutMs))
    return Promise.race([record.done.then(() => 'closed'), timeout])
}

function parseEvents() {
    const found = { start: {}, end: {} }
    if (!fs.existsSync(events)) return found
    for (const line of fs.readFileSync(events, 'utf8').split(/\r?\n/)) {
        const fields = line.trim().split(/\s+/)
        if (fields.length < 4) continue
        const [kind, name, at] = fields
        if (kind !== 'start' && kind !== 'end') continue
        found[kind][name] = Number(at)
    }
    return found
}

function lineCount(text, needle) {
    return text.split(needle).length - 1
}

try {
    const a = startRunner(planA, 'a')
    const aStarted = await waitForStart('a', a)
    if (!aStarted) {
        problems.push(`first runner did not reach its case (exit ${a.status}): ${stripAnsi(a.output)}`)
        throw new Error('first runner did not start')
    }
    const b = startRunner(planB, 'b')
    // Let the second runner reach the lock and say it is waiting before the first leaves; the
    // first case holds until this file exists. A second runner that never waits cannot make this
    // check pass: it runs once the hold ends, and the missing line is still reported below.
    await waitForOutput(b, waitNeedle)
    fs.writeFileSync(releaseFile, 'release\n')
    const aEnded = await waitClosed(a)
    const bEnded = await waitClosed(b)
    if (aEnded === 'timeout') a.child.kill()
    if (bEnded === 'timeout') b.child.kill()
    if (aEnded === 'timeout' || bEnded === 'timeout') {
        problems.push(`a runner did not finish: a=${aEnded} b=${bEnded}`)
    }

    const aOutput = stripAnsi(a.output)
    const bOutput = stripAnsi(b.output)
    if (a.status !== 0 || !/\[PASS\] holds\b/m.test(aOutput)) {
        problems.push(`first runner did not pass (exit ${a.status}, signal ${a.signal}): ${aOutput}`)
    }
    if (b.status !== 0 || !/\[PASS\] holds\b/m.test(bOutput)) {
        problems.push(`second runner did not pass (exit ${b.status}, signal ${b.signal}): ${bOutput}`)
    }

    const named = `${waitNeedle} selftest.gpu-lock.a/holds (runner pid ${a.pid})`
    if (lineCount(bOutput, waitNeedle) !== 1) {
        problems.push(`second runner printed ${lineCount(bOutput, waitNeedle)} wait line(s), wanted one: ${bOutput}`)
    } else if (!bOutput.includes(named)) {
        problems.push(`second runner's wait line does not name the first runner's case and pid (${named}): ${bOutput}`)
    }

    const marks = parseEvents()
    if (!marks.start.a || !marks.end.a || !marks.start.b || !marks.end.b) {
        problems.push(`the two cases did not both record start and end: ${JSON.stringify(marks)}`)
    } else {
        if (!(marks.start.a < marks.start.b)) {
            problems.push(`the second case started before the first: a=${marks.start.a} b=${marks.start.b}`)
        }
        if (marks.start.b < marks.end.a) {
            problems.push(
                `the cases overlapped: a end=${marks.end.a}, b start=${marks.start.b} (${marks.end.a - marks.start.b} ms of overlap)`
            )
        }
    }

    const holderPath = `${lockPath}.holder`
    if (fs.existsSync(holderPath)) {
        problems.push(`the holder file survived both runners: ${fs.readFileSync(holderPath, 'utf8')}`)
    }
} catch (error) {
    if (error && error.message !== 'first runner did not start') problems.push(`lock check threw: ${error.message}`)
} finally {
    try {
        // If the check threw before it released the first case, let it end before the scratch goes.
        if (fs.existsSync(scratch)) fs.writeFileSync(releaseFile, 'release\n')
    } catch {
        // The scratch may already be gone.
    }
    try {
        fs.rmSync(scratch, { recursive: true, force: true })
    } catch {
        // A temporary directory this test made; leaving it is better than masking the reading.
    }
}

if (problems.length > 0) {
    console.error(problems.join('\n'))
    process.exit(1)
}
console.log('gpu-lock: two runners did not overlap; the waiter named the holder case and pid')
