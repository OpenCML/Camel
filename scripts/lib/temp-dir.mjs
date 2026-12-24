// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Temporary directories for tools and tests.
 *
 * A tool or test that needs a directory of its own calls `tempDir(prefix)` instead of
 * `fs.mkdtempSync`: the directory is registered with this process and removed when the process
 * exits, whether it exits through the last check, a thrown error or `process.exit(1)`. The
 * `exit` event covers every ordinary failure path; SIGINT and SIGTERM are cleaned too (when no
 * other handler owns the signal, the signal is re-raised so the exit status is unchanged).
 *
 * To keep the scene for inspection, pass `{ keep: true }` at the call or set the explicit
 * environment switch `CAMEL_KEEP_TMP=1` (also accepted: `true`, `yes`, `on`). Nothing is removed
 * then; the process still returns the directory path so the caller can print it.
 *
 * The parent is `CAMEL_TEST_TMPDIR` when the runner gave one, otherwise the OS temp directory; a
 * caller may pass `{ base }` to choose another. Only the directory this module created is removed,
 * never the parent or anything else in it.
 *
 * At creation a JSON record is written under `<base>/.camel-temp-registry/` with the directory,
 * creation time, creator, purpose and PID. It is what a later cleanup pass may read as evidence of
 * who made the directory and why; the pass deletes only directories with such a record (or another
 * fixed rule), never by guessing from a name. The record is removed with the directory; a kept
 * directory keeps its record with `keep: true` so the pass knows not to treat it as abandoned.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

const KEEP_ENV = 'CAMEL_KEEP_TMP'
export const registryDirName = '.camel-temp-registry'
const held = new Map()
let armed = false
const signalHandlers = new Map()

export function keepsTempDirs() {
    const value = String(process.env[KEEP_ENV] ?? '').trim().toLowerCase()
    return value === '1' || value === 'true' || value === 'yes' || value === 'on'
}

/** The directory holding the creation records for one parent directory. */
export function tempRegistryDir(base = process.env.CAMEL_TEST_TMPDIR ?? os.tmpdir()) {
    return path.join(base, registryDirName)
}

/** Remove every directory this process created and still holds. Returns how many were removed. */
export function cleanupTempDirs() {
    let removed = 0
    for (const [dir, recordPath] of held) {
        try {
            fs.rmSync(dir, { recursive: true, force: true, maxRetries: 3, retryDelay: 50 })
            removed++
            if (recordPath) {
                try {
                    fs.rmSync(recordPath, { force: true })
                } catch {
                    // A stale record is harmless: the pass checks that its directory still exists.
                }
            }
        } catch {
            // A directory that cannot be removed must not hide the result of the run.
        }
    }
    held.clear()
    return removed
}

function armCleanup() {
    if (armed) return
    armed = true
    process.once('exit', cleanupTempDirs)
    for (const signal of ['SIGINT', 'SIGTERM']) {
        const handler = () => {
            cleanupTempDirs()
            process.removeListener(signal, handler)
            if (process.listenerCount(signal) === 0) process.kill(process.pid, signal)
        }
        signalHandlers.set(signal, handler)
        process.once(signal, handler)
    }
}

function recordCreation(dir, prefix, base, keep, options) {
    const creator =
        options.creator ??
        process.env.CAMEL_TEMP_CREATOR ??
        process.env.DSH_AGENT_NAME ??
        process.env.DSH_SESSION_ID ??
        process.env.USERNAME ??
        process.env.USER ??
        'unknown'
    const purpose =
        options.purpose ?? (process.argv[1] ? path.relative(process.cwd(), process.argv[1]) : prefix)
    const record = {
        dir,
        prefix,
        creator,
        purpose,
        pid: process.pid,
        createdAt: new Date().toISOString(),
        keep,
    }
    const recordDir = path.join(base, registryDirName)
    fs.mkdirSync(recordDir, { recursive: true })
    const recordPath = path.join(recordDir, `${process.pid}-${process.hrtime.bigint().toString(36)}.json`)
    fs.writeFileSync(recordPath, `${JSON.stringify(record)}\n`)
    return recordPath
}

/**
 * Make a fresh directory named `prefix` plus six random characters, under `options.base`,
 * `CAMEL_TEST_TMPDIR` or the OS temp directory (in that order). Unless `options.keep` is true or
 * `CAMEL_KEEP_TMP` is set, the directory is removed automatically when this process exits.
 */
export function tempDir(prefix, options = {}) {
    const base = options.base ?? process.env.CAMEL_TEST_TMPDIR ?? os.tmpdir()
    fs.mkdirSync(base, { recursive: true })
    const dir = fs.mkdtempSync(path.join(base, prefix))
    const keep = options.keep === true || keepsTempDirs()
    let recordPath = ''
    try {
        recordPath = recordCreation(dir, prefix, base, keep, options)
    } catch {
        // The directory still works; without a record a later pass will only list it.
    }
    if (!keep) {
        held.set(dir, recordPath)
        armCleanup()
    }
    return dir
}
