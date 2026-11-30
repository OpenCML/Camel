// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The arithmetic of the performance ratio gate, apart from running anything.
//
// A performance case is judged by its time divided by the time of a fixed native anchor program
// (test/tools/perf-ratio/anchor.c) measured in the same window. The gate is how many times larger
// that ratio is than the ratio recorded in the baseline table. The anchor runs before the cases and
// again after them; when the two readings differ by more than `anchorDrift` the load changed during
// the window and the round is "incomparable": it is reported and never red.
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
 * Judges a round against the baseline table. `factor` is ratio / baseline: 1.0 is unchanged, 2.0 is
 * twice as slow relative to the anchor. A case with no baseline is never red.
 */
export function judge(ratios, table, drift) {
    const { ratio: limit, anchorDrift: driftLimit } = table.limits
    const incomparable = drift > driftLimit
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
    return { incomparable, drift, limit, driftLimit, verdicts, regressions: verdicts.filter((v) => v.verdict === 'REGRESSION') }
}

/** A table from a comparable round. */
export function tableFrom(ratios, { metric, anchorMs, host, limits }) {
    return {
        schema: SCHEMA,
        metric,
        limits,
        anchor: { ms: Math.round(anchorMs * 100) / 100, host },
        ratios: Object.fromEntries([...ratios].sort(([a], [b]) => a.localeCompare(b)).map(([name, ratio]) => [name, Math.round(ratio * 1000) / 1000])),
    }
}

/** The relative spread (max - min over the median) of a list: how unstable a reading is. */
export function spread(values) {
    return (Math.max(...values) - Math.min(...values)) / median(values)
}

export { median }
