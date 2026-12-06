// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The arithmetic of the performance ratio gate, apart from running anything.
//
// A performance case is judged by its time divided by the time of a fixed native anchor program
// (test/tools/perf-ratio/anchor.c) measured in the same window. The gate is how many times larger
// that ratio is than the ratio recorded in the baseline table. The anchor runs before the cases and
// again after them; when the two readings differ by more than `anchorDrift` the load changed during
// the window and the round is "incomparable": it is reported and never red. That half of the window
// is judged by `windowOf`, which asks `loadClassOf` -- the same function that judges the host's own
// load -- so a round has one verdict and one reason (`'load'` or `'anchorDrift'`) and not one per file.
//
// The baseline table (test/selection/perf-ratios.json) is
//
//   { "schema": "camel-perf-ratios/1",
//     "metric": "cpu" | "wall",           which time both sides are
//     "limits": { "ratio": 1.5, "anchorDrift": 0.2 },
//                                         ratio: a case is red when its ratio is more than this many
//                                         times its baseline; anchorDrift: the largest relative
//                                         difference between the two anchor readings of a round
//     "anchor": { "ms": 312, "host": "..." },   the anchor reading the table was recorded with
//     "ratios": { "<plan id>/<test name>": 3.41, ... } }

export const SCHEMA = 'camel-perf-ratios/1'

import { loadClassOf } from '../../test/tools/load-comparable.mjs'

const median = (values) => {
    const sorted = [...values].sort((a, b) => a - b)
    const mid = sorted.length >> 1
    return sorted.length % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2
}

/** The time a reading takes under a metric, or null when it carries none. */
export function timeOf(row, metric) {
    const value = metric === 'wall' ? row.child_ms : row.cpu_ms
    return typeof value === 'number' && Number.isFinite(value) && value > 0 ? value : null
}

/** One anchor reading from several runs of it: the median, which one slow run cannot move. */
export function anchorReading(times) {
    if (times.length === 0 || times.some((time) => !(time > 0))) return null
    return median(times)
}

/** How far the end reading is from the start reading, relative to the start. */
export function anchorDrift(start, end) {
    return Math.abs(end - start) / start
}

/** The anchor a round divides by: the mean of its two readings (they differ by less than the drift limit). */
export function anchorOf(start, end) {
    return (start + end) / 2
}

/**
 * The ratios of a round: `rows` are the runner's `test_timings` rows. A case that did not pass has
 * no ratio (a red case is a defect to fix, not a speed), and a case with no reading under the metric
 * is listed apart so the report says what it could not read.
 */
export function ratiosOf(rows, anchorMs, metric) {
    const ratios = new Map()
    const unread = []
    for (const row of rows) {
        const name = `${row.plan}/${row.test}`
        if (row.status !== 'pass') {
            unread.push({ name, why: `status ${row.status}` })
            continue
        }
        const time = timeOf(row, metric)
        if (time === null) {
            unread.push({ name, why: `no ${metric} reading` })
            continue
        }
        ratios.set(name, time / anchorMs)
    }
    return { ratios, unread }
}

/**
 * The window a round was measured in, as the one judgement every caller shares:
 * `loadClassOf` with the round's `{ drift, limit }` for the anchor half. A round whose host carried
 * more work than it has cores, a round whose anchor moved, and a round read on a machine other than
 * the table's are all "not comparable", and the reason says which (`'load'`, then `'host'`, then
 * `'anchorDrift'`).
 */
export function windowOf(loadBlock, { drift = null, limit = null, host = null } = {}) {
    const carried = loadBlock && typeof loadBlock === 'object' ? loadBlock : {}
    return loadClassOf({
        load1: carried.load1 ?? null,
        nproc: carried.nproc ?? null,
        availableCores: carried.availableCores ?? null,
        anchorDrift: drift === null || limit === null ? null : { drift, limit },
        host,
    })
}

/**
 * Judges a round against the baseline table. `factor` is ratio / baseline: 1.0 is unchanged, 2.0 is
 * twice as slow relative to the anchor. A case with no baseline is never red.
 *
 * `window` is `windowOf`'s verdict; a round it calls not comparable judges nothing red and says
 * which half of the window said so.
 */
export function judge(ratios, table, window) {
    const { ratio: limit } = table.limits
    const incomparable = Boolean(window && window.comparable === false)
    const verdicts = []
    for (const [name, ratio] of ratios) {
        const base = table.ratios[name]
        if (typeof base !== 'number') {
            verdicts.push({ name, ratio, base: null, factor: null, verdict: 'no baseline' })
            continue
        }
        const factor = ratio / base
        verdicts.push({ name, ratio, base, factor, verdict: incomparable ? 'incomparable' : factor > limit ? 'REGRESSION' : 'ok' })
    }
    for (const name of Object.keys(table.ratios)) {
        if (!ratios.has(name)) verdicts.push({ name, ratio: null, base: table.ratios[name], factor: null, verdict: 'not run' })
    }
    return {
        incomparable,
        reason: window?.reason ?? null,
        drift: window?.drift ?? null,
        driftLimit: window?.driftLimit ?? null,
        limit,
        verdicts,
        regressions: verdicts.filter((v) => v.verdict === 'REGRESSION'),
    }
}

/**
 * A table from a comparable round. The header records where the round ran and what it measured --
 * host, the load it was read at, and the tree the numbers belong to -- so the next round can say
 * whether it is being compared with numbers from the same kind of machine.
 */
export function tableFrom(ratios, {
    metric,
    anchorMs,
    host,
    hostname = null,
    nproc = null,
    limits,
    load = null,
    revision = null,
}) {
    return {
        schema: SCHEMA,
        metric,
        limits,
        anchor: { ms: Math.round(anchorMs * 100) / 100, host },
        hostname: hostname || null,
        nproc: nproc || null,
        load: load || null,
        revision: revision || null,
        ratios: Object.fromEntries([...ratios].sort(([a], [b]) => a.localeCompare(b)).map(([name, ratio]) => [name, Math.round(ratio * 1000) / 1000])),
    }
}

/** The relative spread (max - min over the median) of a list: how unstable a reading is. */
export function spread(values) {
    return (Math.max(...values) - Math.min(...values)) / median(values)
}

export { median }
