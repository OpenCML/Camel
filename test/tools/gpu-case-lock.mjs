// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The machine-wide lock that lets only one of the runner's GPU cases run at a time.
 *
 * Several lanes and several runner processes share the build host, and each one may choose a card
 * and start a GPU case. Two cases with their own cards can still be one case too many for a host
 * whose memory figures are read before either of them has allocated; `nvidia-smi`'s remaining
 * memory is a reading, not a reservation. The lock is therefore held from before the precondition
 * probe and the card choice until the case's process and its verification are gone.
 *
 * `flock` is the lock on a host that has it: the kernel releases it when the holder dies, so a
 * runner killed by a signal cannot leave a lock that blocks the next lane. Where `flock` is not
 * available (a Windows host, or a POSIX one without util-linux), an exclusive lock file is its
 * stand-in; it names its holder and treats a holder whose pid is gone as stale, because there the
 * file would otherwise outlive the process.
 *
 * The holder file is written by us, not read from the machine's process table: a waiter can say
 * which case and runner pid hold the lock, and nothing about another account's processes ever
 * enters a plan log. A holder that is a runner from before this lock leaves no holder file; the
 * waiter then says that the holder is not named rather than inventing one.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn, spawnSync } from '../../scripts/lib/child-process.mjs'

/** A test hook for the runner's own self-test, so its lock is not the host's. */
export const GPU_CASE_LOCK_PATH_ENV = 'CAMEL_TEST_GPU_LOCK_PATH'

const LOCK_FILE_NAME = 'camel-gpu-case.lock'
const READY = 'READY\n'
const WAIT_TICK_MS = 100
const UNNAMED_HOLDER_NOTICE_MS = 750
const RELEASE_GRACE_MS = 5000
const FALLBACK_STALE_MS = 5000
const HELPER_HOLDER_ENV = 'CAMEL_GPU_CASE_LOCK_HOLDER'
const HELPER_HOLDER_PATH_ENV = 'CAMEL_GPU_CASE_LOCK_HOLDER_PATH'

/**
 * Where the lock lives. `/tmp` on a POSIX host is the machine's, not a user's private temporary
 * directory, which is what makes the lock hold between lanes that may have different `TMPDIR`s;
 * Windows has no machine-wide `/tmp`, and its per-user temporary directory is where everything
 * else the runner writes for itself lives.
 */
export function gpuCaseLockPath(env = process.env) {
    const asked = env[GPU_CASE_LOCK_PATH_ENV]
    if (typeof asked === 'string' && asked.length > 0) return asked
    return process.platform === 'win32'
        ? path.join(os.tmpdir(), LOCK_FILE_NAME)
        : path.join('/tmp', LOCK_FILE_NAME)
}

function holderPathOf(lockPath) {
    return `${lockPath}.holder`
}

function readHolder(holderPath) {
    try {
        const parsed = JSON.parse(fs.readFileSync(holderPath, 'utf8'))
        if (parsed && typeof parsed.case === 'string' && Number.isInteger(parsed.pid)) return parsed
    } catch {
        // A missing or half-written holder file is a holder this waiter cannot name.
    }
    return null
}

function processAlive(pid) {
    try {
        process.kill(pid, 0)
        return true
    } catch (error) {
        return error && error.code === 'EPERM'
    }
}

function removeQuietly(file) {
    try {
        fs.rmSync(file, { force: true })
    } catch {
        // A file that cannot be removed is the next waiter's problem, not a failed case.
    }
}

function sleep(ms) {
    return new Promise((resolve) => setTimeout(resolve, ms))
}

let flockKnown = null

/** Whether this host has the `flock` command; asked once per process. */
export function flockAvailable() {
    if (flockKnown !== null) return flockKnown
    const probe = spawnSync('flock', ['--version'], { stdio: 'ignore' })
    flockKnown = !probe.error && probe.status === 0
    return flockKnown
}

function holderRemovedAfter(holderPath, holder) {
    const current = readHolder(holderPath)
    if (current && current.pid === holder.pid && current.case === holder.case) {
        removeQuietly(holderPath)
    }
}

/** Acquire under a `flock`-wrapped shell that writes the holder file and waits for stdin to close. */
function acquireWithFlock({ label, env, lockPath, holderPath, onWait, spawnImpl, timeoutMs }) {
    const holder = { case: label, pid: process.pid }
    const script = [
        'set -e',
        'printf "%s" "$' + HELPER_HOLDER_ENV + '" > "$' + HELPER_HOLDER_PATH_ENV + '.tmp"',
        'mv -f "$' + HELPER_HOLDER_PATH_ENV + '.tmp" "$' + HELPER_HOLDER_PATH_ENV + '"',
        "printf 'READY\\n'",
        'cat >/dev/null',
        'rm -f "$' + HELPER_HOLDER_PATH_ENV + '" "$' + HELPER_HOLDER_PATH_ENV + '.tmp"'
    ].join('; ')
    return new Promise((resolve, reject) => {
        let child
        try {
            child = spawnImpl('flock', ['-x', lockPath, 'sh', '-c', script], {
                stdio: ['pipe', 'pipe', 'pipe'],
                env: {
                    ...env,
                    [HELPER_HOLDER_ENV]: JSON.stringify(holder),
                    [HELPER_HOLDER_PATH_ENV]: holderPath
                }
            })
        } catch (error) {
            reject(error)
            return
        }
        let stdout = ''
        let stderr = ''
        let ready = false
        let settled = false
        let poll = null
        let deadline = null
        let waited = false
        let reported = false
        const report = (holder) => {
            if (reported) return
            reported = true
            waited = true
            onWait(holder)
        }
        // A holder that is already there when this waiter arrives is the one to print. Reading it
        // before the spawn keeps our own helper's holder file from being mistaken for a lock we are
        // waiting on; a holder that arrives between that read and our spawn is found by the poll
        // below, which also ignores our own helper's file until its READY says the lock is ours.
        const existing = readHolder(holderPath)
        if (existing) report(existing)
        const finish = (error) => {
            if (settled) return
            settled = true
            if (poll) clearInterval(poll)
            if (deadline) clearTimeout(deadline)
            if (error) reject(error)
        }
        const releaseOf = () => {
            let released = false
            return () =>
                new Promise((done) => {
                    if (released) {
                        done()
                        return
                    }
                    released = true
                    if (child.exitCode !== null || child.signalCode !== null) {
                        holderRemovedAfter(holderPath, holder)
                        done()
                        return
                    }
                    let finished = false
                    const complete = () => {
                        if (finished) return
                        finished = true
                        clearTimeout(grace)
                        holderRemovedAfter(holderPath, holder)
                        done()
                    }
                    const grace = setTimeout(() => {
                        try {
                            child.kill()
                        } catch {
                            // The helper already went away.
                        }
                        complete()
                    }, RELEASE_GRACE_MS)
                    if (typeof grace.unref === 'function') grace.unref()
                    child.once('exit', complete)
                    try {
                        child.stdin.end()
                    } catch {
                        complete()
                    }
                })
        }
        if (!existing) {
            const started = Date.now()
            poll = setInterval(() => {
                if (ready || settled) return
                const current = readHolder(holderPath)
                if (current && !(current.case === label && current.pid === process.pid)) {
                    report(current)
                    clearInterval(poll)
                } else if (!current && Date.now() - started >= UNNAMED_HOLDER_NOTICE_MS) {
                    report(null)
                    clearInterval(poll)
                }
            }, WAIT_TICK_MS)
            if (typeof poll.unref === 'function') poll.unref()
        }
        if (timeoutMs > 0) {
            deadline = setTimeout(() => {
                if (ready) return
                try {
                    child.kill()
                } catch {
                    // already gone
                }
                finish(new Error(`flock helper did not report ready within ${timeoutMs} ms`))
            }, timeoutMs)
            if (typeof deadline.unref === 'function') deadline.unref()
        }
        if (child.stdout) {
            child.stdout.on('data', (data) => {
                stdout += data.toString()
                if (!ready && stdout.includes(READY)) {
                    ready = true
                    if (poll) clearInterval(poll)
                    clearTimeout(deadline)
                    resolve({ backend: 'flock', waited, holder, release: releaseOf() })
                }
            })
        }
        if (child.stderr) {
            child.stderr.on('data', (data) => {
                stderr += data.toString()
            })
        }
        child.on('error', (error) => {
            finish(error)
        })
        child.on('close', (code) => {
            if (!ready) {
                finish(
                    new Error(
                        `flock helper exited ${code}` +
                            (stderr.trim() ? `: ${stderr.trim().split(/\r?\n/)[0]}` : '')
                    )
                )
            }
        })
    })
}

/** Acquire with an exclusive lock file, for hosts without `flock`. */
async function acquireWithFile({ label, lockPath, holderPath, onWait }) {
    const holder = { case: label, pid: process.pid }
    const started = Date.now()
    let waited = false
    for (;;) {
        try {
            const fd = fs.openSync(lockPath, 'wx')
            try {
                fs.writeFileSync(holderPath, JSON.stringify(holder))
            } finally {
                fs.closeSync(fd)
            }
            let released = false
            const release = async () => {
                if (released) return
                released = true
                // The holder goes first: a waiter that sees the lock file without a holder file is
                // waiting on an acquisition in progress, not on a holder it could name.
                holderRemovedAfter(holderPath, holder)
                removeQuietly(lockPath)
            }
            return { backend: 'file', waited, holder, release }
        } catch (error) {
            if (!error || error.code !== 'EEXIST') throw error
        }
        const current = readHolder(holderPath)
        if (current && current.pid !== process.pid && !processAlive(current.pid)) {
            removeQuietly(holderPath)
            removeQuietly(lockPath)
            continue
        }
        if (!current && !waited && Date.now() - started >= FALLBACK_STALE_MS) {
            // A lock file with no holder after the grace period is a holder that died between its
            // open and its write, or a version of the tool that did not name itself. Only the
            // latter leaves something a living process may still hold; take it out of the way.
            removeQuietly(lockPath)
            continue
        }
        if (!waited) {
            if (current) {
                waited = true
                onWait(current)
            } else if (Date.now() - started >= UNNAMED_HOLDER_NOTICE_MS) {
                waited = true
                onWait(null)
            }
        }
        await sleep(WAIT_TICK_MS)
    }
}

/**
 * Hold the machine's GPU case lock for one case. `label` is what a waiter prints: it is the case
 * this runner is about to run, not another tenant's process. `onWait` is called at most once, with
 * the holder `{ case, pid }` read from the holder file, or `null` when no holder can be named.
 * The returned `release` is idempotent and waits until the lock is actually gone.
 */
export async function acquireGpuCaseLock(options = {}) {
    const {
        label = `runner ${process.pid}`,
        env = process.env,
        lockPath = gpuCaseLockPath(env),
        onWait = () => {},
        spawnImpl = spawn,
        // Waiting for another case is the lock doing its job, so by default there is no deadline;
        // a test that wants to prove the waiter was still waiting gives a limit of its own.
        timeoutMs = 0,
        useFlock = flockAvailable()
    } = options
    fs.mkdirSync(path.dirname(lockPath), { recursive: true })
    const holderPath = holderPathOf(lockPath)
    if (useFlock) {
        return acquireWithFlock({ label, env, lockPath, holderPath, onWait, spawnImpl, timeoutMs })
    }
    return acquireWithFile({ label, lockPath, holderPath, onWait })
}
