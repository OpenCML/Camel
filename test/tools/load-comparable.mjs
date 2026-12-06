// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * One judgement about whether a reading was taken on a host that can be read against the numbers
 * recorded on another host: the 1-minute load average against the number of cores the host has.
 *
 * The question is not "was the host busy" -- on a shared build host it always is -- but "was it
 * carrying more work than it has cores to run it on". Past that line the scheduler is handing the
 * work out in slices, so a CPU time taken in the window says how the case was scheduled and not how
 * much work it did; a host below its core count, however loaded in absolute terms, still charges each
 * process its own work. The old rule here was an absolute figure (`load > 8`), which says "busy" on a
 * 32-core host that is idling and "quiet" on a 4-core host that is not -- one number for every host
 * is one answer for every host.
 *
 * **`comparable = load1 < nproc`**, plus the ratio gate's own stability half when the caller has
 * one: a window whose anchor moved past its drift limit cannot be read either, and this function is
 * where that is decided too (`reason: 'anchorDrift'`), so the gate, the runner and `perf-run.mjs`
 * ask one function and not one each. `availableCores` is the
 * width the invoice step handed this run: recorded beside the reading so a later reader
 * can see what the run was allowed to use, and it does not decide anything here -- a run given eight
 * cores of a thirty-two-core host is exactly the case where the host's own load decides whether its
 * CPU time is a reading.
 *
 * A missing reading is not a busy host. A host with no `/proc/loadavg`, or no core count, cannot be
 * called comparable or not: the caller gets `comparable: true` (the rule the numbers were read under
 * before this existed), a sentence that says which figure is missing, and records it. Counting an
 * unreadable host as "not comparable" would let a platform gap silently excuse every red it touches.
 *
 * This is the only place the judgement is made. The runner judges a case's timeout margin with it,
 * `scripts/release-gate.mjs` reads its verdict off the run's summary line, and `scripts/perf-run.mjs`
 * refuses to judge or record a ratio taken in a window it calls not comparable.
 */
import fs from 'node:fs'
import os from 'node:os'

const numberOrNull = (value) => {
    if (value === null || value === undefined || typeof value === 'boolean') return null
    const number = typeof value === 'string' && value.trim() === '' ? NaN : Number(value)
    return Number.isFinite(number) ? number : null
}

const coresOf = (value) => {
    const number = numberOrNull(value)
    return number !== null && number >= 1 ? Math.floor(number) : null
}

/**
 * The judgement. One function, every caller.
 *
 * `load1` is the host's 1-minute load average, `nproc` the number of cores it has,
 * `availableCores` the width this run was invoiced at, and `anchorDrift` the two figures of the
 * ratio gate's own stability check (`{ drift, limit }`: how far the anchor moved over the window,
 * and how far it may). Returns `{ comparable, load1, nproc, availableCores, drift, driftLimit,
 * reason, sentence }`.
 *
 * A window is comparable only if **all three** of its halves are: the host was not carrying more
 * work than it has cores, the reading was taken on the host the table was recorded on, and the
 * anchor did not move past its limit. `reason` names the half that decided a window is not
 * comparable -- `'load'`, `'host'` or `'anchorDrift'` -- and is `null` for a comparable one.
 * The order is fixed: **load, then host, then anchor**. Load first because it is the half a reader
 * can act on (rerun when the host is quiet), host second because a reading from another machine is
 * not "a little slower", it is a different measurement, and the anchor last because it is the
 * finest of the three. When several are bad the reason is the earlier one, and the sentence names
 * the others too.
 *
 * The anchor and host halves are optional: a caller with no anchor (the runner recording a plan
 * run's window) passes none, and a missing drift is not a moved one; a caller with no table (a plan
 * run, again) passes no host, and "not compared with a table" is not "recorded elsewhere".
 */
export function loadClassOf({
    load1 = null,
    nproc = null,
    availableCores = null,
    anchorDrift = null,
    host = null,
} = {}) {
    const load = numberOrNull(load1)
    const cores = coresOf(nproc)
    const available = coresOf(availableCores)
    const drift = numberOrNull(anchorDrift?.drift)
    const driftLimit = numberOrNull(anchorDrift?.limit)
    const hostNow = typeof host?.now === 'string' && host.now.trim() !== '' ? host.now.trim() : null
    const hostTable = typeof host?.table === 'string' && host.table.trim() !== '' ? host.table.trim() : null
    const hostMismatch = hostNow !== null && hostTable !== null && hostNow !== hostTable
    const hostSentence = hostMismatch
        ? `the table records \`${hostTable}\` and this reading was taken on \`${hostNow}\``
        : ''
    const recorded = {
        load1: load,
        nproc: cores,
        availableCores: available,
        drift,
        driftLimit,
        host: { now: hostNow, table: hostTable },
    }
    const moved = drift !== null && driftLimit !== null && drift > driftLimit
    const movedSentence = moved
        ? `the anchor moved ${(drift * 100).toFixed(1)}% over the window (limit ${(driftLimit * 100).toFixed(0)}%)`
        : ''
    if (load === null || cores === null) {
        const missing = load === null ? '1-minute load average' : 'core count'
        if (hostMismatch) {
            return {
                comparable: false,
                ...recorded,
                reason: 'host',
                sentence:
                    `the host reports no ${missing}, and ${hostSentence}, so this window cannot be read` +
                    (moved ? `; and ${movedSentence}` : ''),
            }
        }
        if (moved) {
            return {
                comparable: false,
                ...recorded,
                reason: 'anchorDrift',
                sentence: `the host reports no ${missing}, and ${movedSentence}, so this window cannot be read`,
            }
        }
        return {
            comparable: true,
            ...recorded,
            reason: null,
            sentence: `the host reports no ${missing}, so this reading was not read against its load`,
        }
    }
    const allowed = available === null ? '' : `, ${available} available to this run`
    if (!(load < cores)) {
        return {
            comparable: false,
            ...recorded,
            reason: 'load',
            sentence:
                `load ${load.toFixed(2)} of ${cores} cores${allowed}: the host was carrying more work than it ` +
                `has cores, so a CPU time taken in this window states the scheduling the case got, not the work it did` +
                (moved ? `; and ${movedSentence}` : ''),
        }
    }
    if (hostMismatch) {
        return {
            comparable: false,
            ...recorded,
            reason: 'host',
            sentence:
                `load ${load.toFixed(2)} of ${cores} cores${allowed}, but ${hostSentence}, so the round cannot be read` +
                (moved ? `; and ${movedSentence}` : ''),
        }
    }
    if (moved) {
        return {
            comparable: false,
            ...recorded,
            reason: 'anchorDrift',
            sentence: `load ${load.toFixed(2)} of ${cores} cores${allowed}, but ${movedSentence}, so the round cannot be read`,
        }
    }
    return { comparable: true, ...recorded, reason: null, sentence: `load ${load.toFixed(2)} of ${cores} cores${allowed}` }
}

/**
 * The figures `loadClassOf` judges, read from the host now: `/proc/loadavg` for the load and the
 * platform for the core count, plus `CAMEL_AVAILABLE_CORES` where the invoice step exported the
 * width it handed this run.
 *
 * `CAMEL_RUNNER_LOAD_FOR_SELFTEST` and `CAMEL_RUNNER_NPROC_FOR_SELFTEST` pin the two host figures for
 * the runner's own self-test: a fixture that asserts the third state has to be runnable on a quiet
 * host and on a busy one, and the build host's own load is 22-31 most of the day (and its core count
 * is 32 on one machine and 8 on the dev box). They are not user options -- pinning the load anywhere
 * else would make a verdict a property of whoever set the variable rather than of the reading.
 */
export function readLoadInputs({ env = process.env } = {}) {
    const pinnedLoad = env.CAMEL_RUNNER_LOAD_FOR_SELFTEST
    let load1 = null
    if (pinnedLoad !== undefined) {
        if (pinnedLoad !== 'none') load1 = numberOrNull(pinnedLoad)
    } else {
        try {
            const fields = fs.readFileSync('/proc/loadavg', 'utf8').trim().split(/\s+/).slice(0, 1).map(Number)
            if (fields.length === 1 && Number.isFinite(fields[0])) load1 = fields[0]
        } catch {
            // No /proc/loadavg on this host: `loadClassOf` says the figure is missing rather than
            // reading `os.loadavg()`'s [0, 0, 0] on Windows as a host under no load.
        }
    }
    const pinnedNproc = env.CAMEL_RUNNER_NPROC_FOR_SELFTEST
    const nproc = numberOrNull(pinnedNproc) ?? os.availableParallelism?.() ?? os.cpus().length
    return { load1, nproc, availableCores: coresOf(env.CAMEL_AVAILABLE_CORES) }
}