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
 *
 * **The devices a reading's cases ran on are a fourth half.** A CUDA card is shared hardware: when
 * another process holds memory on it or is running kernels on it, a *timing* taken on it states what
 * the co-tenant did to the card as well as what the code did -- the same rule as a timing taken above
 * the host's core count. The caller says which cards its cases asked for (`device`), so this function
 * judges only the cards that were actually used; the figures come from `nvidia-smi`
 * (`readDeviceInputs`), which is the same source a person looking at the host reads. A card is busy
 * when a compute process other than this run's holds memory on it, or when its utilization is above a
 * floor (`DEVICE_UTIL_BUSY_PCT`); both figures travel in the sentence, because "busy" alone does not
 * say whether to wait for a co-tenant or to look elsewhere.
 *
 * This half is about time, not truth, and a caller that judges a *functional* result must not pass
 * `device` at all: whether an output is right does not change because somebody else is using the
 * card. The three CPU-side halves stay in force for every caller -- a host above its core count can
 * make a case time out, which is a fact about the run, not about the card.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

/// A card utilization at or above this percentage is a card somebody is running kernels on. Ten
/// percent and not zero because a card idles at one or two percent with the driver's own work, and a
/// threshold of zero would call every readable card busy.
export const DEVICE_UTIL_BUSY_PCT = 10

const numberOrNull = (value) => {
    if (value === null || value === undefined || typeof value === 'boolean') return null
    const number = typeof value === 'string' && value.trim() === '' ? NaN : Number(value)
    return Number.isFinite(number) ? number : null
}

const coresOf = (value) => {
    const number = numberOrNull(value)
    return number !== null && number >= 1 ? Math.floor(number) : null
}

/// The device half, normalised. `asked` is false for a caller that passed no device at all and for
/// one whose cards could not be read: neither is evidence that another process is using them.
const deviceFigureOf = (device) => {
    if (device === null || device === undefined) {
        return { asked: false, cards: [], busy: [], readError: '' }
    }
    const cards = Array.isArray(device.cards)
        ? device.cards.map((card) => ({
              ordinal: numberOrNull(card?.ordinal),
              utilPct: numberOrNull(card?.utilPct),
              memoryUsedMiB: numberOrNull(card?.memoryUsedMiB),
              memoryTotalMiB: numberOrNull(card?.memoryTotalMiB),
              foreign: Array.isArray(card?.foreign)
                  ? card.foreign.map((held) => ({ pid: numberOrNull(held?.pid), usedMiB: numberOrNull(held?.usedMiB) }))
                  : [],
          }))
        : []
    const busy = cards
        .filter((card) => card.foreign.length > 0 || (card.utilPct !== null && card.utilPct >= DEVICE_UTIL_BUSY_PCT))
        .map((card) => card.ordinal)
    return {
        asked: device.asked !== false && cards.length > 0,
        cards,
        busy,
        readError: typeof device.readError === 'string' ? device.readError : '',
    }
}

/// What the busy cards are, in the words a person reading the host would use: which process holds
/// how much of it, and how much of the card is in use. A card busy only because its utilization is
/// up has no process to name, and says its utilization instead of naming a pid it does not have.
const busyCardsSentence = (figure) =>
    figure.busy
        .map((ordinal) => {
            const card = figure.cards.find((candidate) => candidate.ordinal === ordinal)
            if (!card) return `card ${ordinal}`
            const held = card.foreign
                .map((other) => `pid ${other.pid ?? '?'} holding ${other.usedMiB ?? '?'} MiB`)
                .join(', ')
            const util = card.utilPct === null ? 'utilization unreadable' : `${card.utilPct}% utilization`
            const memory =
                card.memoryUsedMiB === null || card.memoryTotalMiB === null
                    ? ''
                    : `${card.memoryUsedMiB}/${card.memoryTotalMiB} MiB in use, `
            return `card ${ordinal} (${memory}${held ? `${held}, ` : ''}${util})`
        })
        .join('; ')

/**
 * The judgement. One function, every caller.
 *
 * `load1` is the host's 1-minute load average, `nproc` the number of cores it has,
 * `availableCores` the width this run was invoiced at, `anchorDrift` the two figures of the
 * ratio gate's own stability check (`{ drift, limit }`: how far the anchor moved over the window,
 * and how far it may), and `device` the cards the reading's cases ran on (`{ cards: [...] }`, see
 * `readDeviceInputs`). Returns `{ comparable, load1, nproc, availableCores, drift, driftLimit,
 * device, reason, sentence }`.
 *
 * A window is comparable only if **all four** of its halves are: the host was not carrying more
 * work than it has cores, the reading was taken on the host the table was recorded on, the anchor
 * did not move past its limit, and no other process was using the cards the cases ran on. `reason`
 * names the half that decided a window is not comparable -- `'load'`, `'host'`, `'anchorDrift'` or
 * `'device busy'` -- and is `null` for a comparable one. The order is fixed: **load, then host, then
 * anchor, then device**. Load first because it is the half a reader can act on (rerun when the host
 * is quiet), host second because a reading from another machine is not "a little slower", it is a
 * different measurement, the anchor third because it is the finest of the CPU-side three, and the
 * devices last because a card held by someone else is a fact about that card and not about the run's
 * window. When several are bad the reason is the earlier one, and the sentence names the others too.
 *
 * The anchor, host and device halves are optional: a caller with no anchor (the runner recording a
 * plan run's window) passes none, and a missing drift is not a moved one; a caller with no table (a
 * plan run, again) passes no host, and "not compared with a table" is not "recorded elsewhere"; a
 * caller that does not ask about cards passes no device, and "the cards were not read" is not "some
 * other process is using them" -- the same rule as a missing load figure, so a host this code cannot
 * read never silently excuses the reds it reports.
 */
export function loadClassOf({
    load1 = null,
    nproc = null,
    availableCores = null,
    anchorDrift = null,
    host = null,
    device = null,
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
    const cards = deviceFigureOf(device)
    const recorded = {
        load1: load,
        nproc: cores,
        availableCores: available,
        drift,
        driftLimit,
        host: { now: hostNow, table: hostTable },
        device: cards,
    }
    const moved = drift !== null && driftLimit !== null && drift > driftLimit
    const deviceBusy = cards.asked && cards.busy.length > 0
    const deviceReason = deviceBusy ? 'device busy' : null
    const deviceSentence = deviceBusy
        ? `${busyCardsSentence(cards)}: another process was using the card(s) these cases ran on, so what the cases state is the co-tenant's work as well as their own`
        : ''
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
        if (deviceBusy) {
            return {
                comparable: false,
                ...recorded,
                reason: deviceReason,
                sentence: `the host reports no ${missing}, and ${deviceSentence}, so this window cannot be read`,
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
    if (deviceBusy) {
        return {
            comparable: false,
            ...recorded,
            reason: deviceReason,
            sentence: `load ${load.toFixed(2)} of ${cores} cores${allowed}, but ${deviceSentence}`,
        }
    }
    const cardsNote = cards.asked
        ? `, and card(s) ${cards.cards.map((card) => card.ordinal).join('/')} were held by no other process`
        : ''
    return {
        comparable: true,
        ...recorded,
        reason: null,
        sentence: `load ${load.toFixed(2)} of ${cores} cores${allowed}${cardsNote}`,
    }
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

/// The CSV `nvidia-smi` prints, read as rows of trimmed fields. A row whose field count is not the
/// one asked for is dropped here and the caller says the figures were not read: a misread column is
/// worse than a missing card, because it would be called idle.
const rowsOf = (text, fields) =>
    text
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter((line) => line !== '')
        .map((line) => line.split(',').map((field) => field.trim()))
        .filter((row) => row.length === fields)

/**
 * The cards a reading's cases ran on, read from the host now with `nvidia-smi` -- the same source a
 * person looking at the card reads, and the one figure a container or a co-tenant cannot fake.
 *
 * `ordinals` is the set of CUDA ordinals the cases asked for (the gpu plans' own `--devices` names,
 * resolved through `CUDA_VISIBLE_DEVICES` by the caller when it is set); only those cards are read,
 * because a card this run did not touch being busy says nothing about its reading. Each card carries
 * what it is being used for: the compute processes on it (`foreign`: pid and MiB held), the memory in
 * use, and the utilization percentage.
 *
 * Two ways this returns `asked: false` -- no `nvidia-smi`, or output that is not the shape above.
 * That is not "the cards are idle": it is "the cards were not read", and `loadClassOf` treats it like
 * a missing load figure, so a host this code cannot read never silently excuses a red. It is the same
 * rule the module opens with, applied to the other shared resource on the machine.
 */
export function readDeviceInputs({
    ordinals = [0],
    env = process.env,
    nvidiaSmi = env.CAMEL_NVIDIA_SMI || 'nvidia-smi',
    ownPids = [],
    // The two `nvidia-smi` calls, injectable so a test can state a host's answer without one. The
    // default is the real binary; nothing but this test passes anything else, and a caller that
    // wants a pinned answer edits this line, which is what a test-scoped seam should cost.
    run = (args) => spawnSync(nvidiaSmi, args, { encoding: 'utf8', timeout: 30000 }),
} = {}) {
    const wanted = [...new Set((Array.isArray(ordinals) ? ordinals : [ordinals]).map((value) => numberOrNull(value)).filter((value) => value !== null))]
    const gpuRun = run(['--query-gpu=index,uuid,memory.used,memory.total,utilization.gpu', '--format=csv,noheader,nounits'])
    if (gpuRun.error || gpuRun.status !== 0) {
        const why = gpuRun.error ? gpuRun.error.message : `${(gpuRun.stderr || gpuRun.stdout || '').trim().split(/\r?\n/)[0] || 'exit ' + gpuRun.status}`
        return { asked: false, ordinals: wanted, cards: [], readError: `${nvidiaSmi}: ${why}` }
    }
    const gpuRows = rowsOf(gpuRun.stdout || '', 5)
    if (gpuRows.length === 0) {
        return { asked: false, ordinals: wanted, cards: [], readError: `${nvidiaSmi}: no card rows in its own output` }
    }
    const byIndex = new Map()
    for (const [index, uuid, used, total, util] of gpuRows) {
        const ordinal = numberOrNull(index)
        if (ordinal !== null) {
            byIndex.set(ordinal, {
                ordinal,
                uuid,
                memoryUsedMiB: numberOrNull(used),
                memoryTotalMiB: numberOrNull(total),
                utilPct: numberOrNull(util),
            })
        }
    }
    const appsRun = run(['--query-compute-apps=gpu_uuid,pid,used_memory', '--format=csv,noheader,nounits'])
    // The compute-process list is a second question and its absence does not lose the first: a card
    // with no answer here still reports its memory and utilization, and the caller sees that no
    // process was named for it.
    const held = new Map()
    if (!appsRun.error && appsRun.status === 0) {
        const mine = new Set((Array.isArray(ownPids) ? ownPids : [ownPids]).map((value) => numberOrNull(value)).filter((value) => value !== null))
        for (const [uuid, pid, used] of rowsOf(appsRun.stdout || '', 3)) {
            const owningPid = numberOrNull(pid)
            if (owningPid !== null && mine.has(owningPid)) continue
            if (!held.has(uuid)) held.set(uuid, [])
            held.get(uuid).push({ pid: owningPid, usedMiB: numberOrNull(used) })
        }
    }
    const cards = wanted
        .map((ordinal) => byIndex.get(ordinal))
        .filter((card) => card !== undefined)
        .map((card) => ({
            ordinal: card.ordinal,
            memoryUsedMiB: card.memoryUsedMiB,
            memoryTotalMiB: card.memoryTotalMiB,
            utilPct: card.utilPct,
            foreign: held.get(card.uuid) ?? [],
        }))
    if (cards.length === 0) {
        return { asked: false, ordinals: wanted, cards: [], readError: `${nvidiaSmi}: ${ordinals.join(',')} named no card it reports` }
    }
    return { asked: true, ordinals: wanted, cards, readError: '' }
}

/**
 * The one line the gpu observation prints before it sweeps: the verdict `loadClassOf` gives the
 * window the sweep is about to run in, with the cards the sweep's cases name. The caller prints the
 * JSON as it comes -- a reader who wants the figures rather than the verdict finds them in it, and
 * the wrapper's local side does not re-derive a verdict of its own.
 *
 *   node test/tools/load-comparable.mjs --ordinals 0
 */
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    const at = process.argv.indexOf('--ordinals')
    const ordinals = at === -1 ? [0] : (process.argv[at + 1] || '0').split(',').map((value) => value.trim()).filter((value) => value !== '')
    const verdict = loadClassOf({ ...readLoadInputs(), device: readDeviceInputs({ ordinals }) })
    process.stdout.write(`${JSON.stringify(verdict)}\n`)
}