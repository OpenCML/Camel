// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The arithmetic of the performance ratio gate (scripts/lib/perf-ratio.mjs): the ratio of a case to
// the anchor, the drift between the anchor's two readings, and the verdicts against a baseline table.
// It runs no program: the rows are made up, so what is checked is the rule and not a machine.

import {
    SCHEMA, anchorDrift, anchorOf, anchorReading, judge, median, ratiosOf, spread, tableFrom, timeOf, windowOf,
} from '../../scripts/lib/perf-ratio.mjs'

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) {
        failed += 1
        console.log(`FAIL ${name} ${detail}`)
    }
}
const near = (a, b) => Math.abs(a - b) < 1e-9

check('median of an even list is the mean of the middle two', median([4, 1, 3, 2]) === 2.5)
check('the anchor reading is a median, one slow run does not move it', anchorReading([300, 310, 9000, 305, 302]) === 305)
check('an anchor run with no time is no reading', anchorReading([300, 0, 310]) === null && anchorReading([]) === null)
check('drift is relative to the start reading', near(anchorDrift(300, 330), 0.1) && near(anchorDrift(300, 270), 0.1))
check('the anchor of a round is the mean of its two readings', anchorOf(300, 330) === 315)
check('the cpu metric reads cpu_ms and the wall metric reads child_ms', timeOf({ cpu_ms: 5, child_ms: 9 }, 'cpu') === 5 && timeOf({ cpu_ms: 5, child_ms: 9 }, 'wall') === 9)
check('a row with no reading under the metric has no time', timeOf({ cpu_ms: null, child_ms: 9 }, 'cpu') === null && timeOf({ cpu_ms: 0 }, 'cpu') === null)
check('spread is (max - min) over the median', near(spread([90, 100, 110]), 0.2))

const rows = [
    { plan: 'perf.a', test: 'one', status: 'pass', cpu_ms: 600, child_ms: 700 },
    { plan: 'perf.a', test: 'two', status: 'pass', cpu_ms: 1500, child_ms: 1600 },
    { plan: 'perf.a', test: 'red', status: 'fail', cpu_ms: 10, child_ms: 10 },
    { plan: 'perf.b', test: 'blind', status: 'pass', cpu_ms: null, child_ms: 10 },
    { plan: 'perf.b', test: 'new', status: 'pass', cpu_ms: 300, child_ms: 310 },
]
const { ratios, unread } = ratiosOf(rows, 300, 'cpu')
check('a ratio is the case time over the anchor', near(ratios.get('perf.a/one'), 2) && near(ratios.get('perf.a/two'), 5))
check('a failed case and a case with no reading have no ratio and are named', !ratios.has('perf.a/red') && !ratios.has('perf.b/blind') && unread.length === 2)

const table = { schema: SCHEMA, metric: 'cpu', limits: { ratio: 1.5, anchorDrift: 0.2 }, anchor: { ms: 300 }, ratios: { 'perf.a/one': 2, 'perf.a/two': 3, 'perf.a/gone': 4 } }
const by = (judged, name) => judged.verdicts.find((v) => v.name === name)
const quiet = windowOf({ load1: 3, nproc: 8 }, { drift: 0.05, limit: table.limits.anchorDrift })
let judged = judge(ratios, table, quiet)
check('a ratio within the limit of its baseline is ok', by(judged, 'perf.a/one').verdict === 'ok' && near(by(judged, 'perf.a/one').factor, 1))
check('a ratio more than the limit above its baseline is a regression', by(judged, 'perf.a/two').verdict === 'REGRESSION' && judged.regressions.length === 1)
check('a case with no baseline is never red and a baseline with no case is "not run"', by(judged, 'perf.b/new').verdict === 'no baseline' && by(judged, 'perf.a/gone').verdict === 'not run')
judged = judge(ratios, table, windowOf({ load1: 3, nproc: 8 }, { drift: 0.3, limit: table.limits.anchorDrift }))
check('a round whose anchor drifted past the limit judges nothing red', judged.incomparable && judged.regressions.length === 0 && by(judged, 'perf.a/two').verdict === 'incomparable')
check('and names the anchor as the reason, not the load', judged.reason === 'anchorDrift' && judged.drift > judged.driftLimit)
check('a quiet host with a moved anchor and a busy host with a steady one are both not comparable', windowOf({ load1: 40, nproc: 8 }, { drift: 0.01, limit: 0.2 }).reason === 'load' && windowOf({ load1: 3, nproc: 8 }, { drift: 0.01, limit: 0.2 }).reason === null)
check('the limit is a strict "more than"', judge(new Map([['perf.a/one', 3]]), table, quiet).regressions.length === 0 && judge(new Map([['perf.a/one', 3.01]]), table, quiet).regressions.length === 1)
check('a round read on another host is not comparable, and the host is the reason', (() => { const away = windowOf({ load1: 3, nproc: 8 }, { drift: 0.01, limit: 0.2, host: { now: 'workstation', table: 'tangshan88' } }); return away.comparable === false && away.reason === 'host' && judge(ratios, table, away).regressions.length === 0 })())

const written = tableFrom(ratios, { metric: 'cpu', anchorMs: 300, host: 'h', limits: table.limits })
check('a written table carries the schema, the metric, the limits and sorted ratios', written.schema === SCHEMA && written.metric === 'cpu' && Object.keys(written.ratios).join() === 'perf.a/one,perf.a/two,perf.b/new')
check('a written table records the machine, its core count, the load and the tree the ratios belong to', (() => {
    const header = tableFrom(ratios, { metric: 'cpu', anchorMs: 300, host: 'h', hostname: 'tangshan88', nproc: 32, limits: table.limits, load: { load1: 3 }, revision: 'abc' })
    return header.hostname === 'tangshan88' && header.nproc === 32 && header.load.load1 === 3 && header.revision === 'abc' && written.hostname === null
})())

console.log(`perf-ratio: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
