#!/usr/bin/env node
/**
 * A `camel` case that spends its bound computing: the runner records its CPU time, and the figure is
 * about the wall clock it ran.
 *
 * The bound ends this case, and `exit` does not run when a signal ends a process: a case like this one
 * has the figure the timeout verdict is judged on only because the runner asks it to end with SIGTERM
 * before it kills the tree, and the child's handler writes the line. Red when the row has no figure,
 * when the figure is not most of the wall clock the case used (a busy loop's CPU is its wall, less the
 * start and the kill), when something was printed before the bound (this program prints nothing, so a
 * non-zero count is output that came from somewhere else), or when the verdict reads as if nothing
 * had been measured.
 *
 * Run: node test/cases/repo/tools/cpu_report_timeout_busy.mjs
 */
import fs from 'node:fs'
import { runOrderlyReport, runTimedCase } from '../../../tools/camel-timeout-record.mjs'

const TIMEOUT_MS = 2000

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

const reading = runTimedCase({
    label: 'busy',
    timeoutMs: TIMEOUT_MS,
    // The loop delivers a stream and a stream runs on demand: asking for its last state is what makes
    // it compute, and with no end the bound comes first and nothing is printed.
    program: [
        'func main() sync {',
        '    let states = loop i = 0 while true do i + 1',
        '    println(states->last)',
        '}',
        '',
    ].join('\n'),
})
const row = reading.row
console.log(
    `busy: ${reading.wallMs} ms of run, row ${row ? `timed_out=${row.timed_out} cpu_ms=${row.cpu_ms} ` +
        `child_ms=${row.child_ms} stdout_bytes=${row.stdout_bytes} stderr_bytes=${row.stderr_bytes}` : 'missing'}`,
)

// Two counters, not one. A host whose load is more than its cores makes the verdict
// `notComparable` -- the kill states the scheduling the case got, not work past its bound -- and the
// runner records such a case as `notcomparable` and not in `timedOut`, which only takes the cases it
// failed. "One case the bound ended" is the two together, and either alone reads zero on a loaded
// host. A summary without the `notcomparable` counter is a reading this check cannot make, and it
// fails as one: the `|| 0` that would hide it is exactly how this assertion would become always true.
const boundKilled =
    reading.counts !== null && typeof reading.counts.notcomparable === 'number'
        ? reading.counts.timedOut + reading.counts.notcomparable
        : null
check(
    `the run counts one case the bound ended (timedOut ${reading.counts ? reading.counts.timedOut : 'no summary'}, ` +
        `notcomparable ${reading.counts ? reading.counts.notcomparable : 'no summary'})`,
    boundKilled === 1,
    reading.counts ? JSON.stringify(reading.counts) : 'no summary',
)
check('the run recorded a row for it', row !== null, reading.output.slice(-1500))
check('the row says the bound ended it', row && row.timed_out === true, JSON.stringify(row))
check('the row carries a CPU figure', row && typeof row.cpu_ms === 'number' && row.cpu_ms > 0, JSON.stringify(row && row.cpu_ms))
// The host's readability, as the runner recorded it for this run: `load.comparable` is
// `loadClassOf`'s answer -- the 1-minute load against the core count -- and it is the same judgement
// `timeoutKillVerdict` used when it wrote this case's row. The share of the wall clock below is a
// reading only on a host carrying less work than its cores: past that line the scheduler hands this
// case out in slices, so its CPU time states how it was scheduled and not how much work it did. The
// build host runs at more load than its cores most of the time, and the case says so and prints it
// rather than reading a number that host cannot support.
const summaryDoc =
    reading.summaryPath && fs.existsSync(reading.summaryPath)
        ? JSON.parse(fs.readFileSync(reading.summaryPath, 'utf8'))
        : null
const loadClass =
    summaryDoc && summaryDoc.load && typeof summaryDoc.load.comparable === 'boolean' ? summaryDoc.load : null
if (loadClass === null) {
    // Neither answer is in the record: this run cannot be read, and a check that fell back to the
    // ratio would be reading the one number the record just said it cannot support.
    check('the record says whether the host could be read', false, JSON.stringify(summaryDoc && summaryDoc.load))
} else if (loadClass.comparable) {
    // The label carries the reading, so the line is there whether this check passes or fails: the
    // figure, the bar, and the load the bar was allowed to be read under.
    const ratio = row && typeof row.child_ms === 'number' && row.child_ms > 0 ? row.cpu_ms / row.child_ms : null
    check(
        `measured: cpu_ms/child_ms = ${ratio === null ? 'n/a' : ratio.toFixed(2)} >= 0.75 ` +
            `(1m load ${loadClass.load1} on ${loadClass.nproc} cores)`,
        row && typeof row.cpu_ms === 'number' && typeof row.child_ms === 'number' && row.cpu_ms >= row.child_ms * 0.75,
        row ? `cpu_ms ${row.cpu_ms} against child_ms ${row.child_ms}` : 'no row',
    )
} else {
    // Not a skip: the share is not a reading on this host, and the line says so in its own label;
    // what is still asked is that the figure exists and that the verdict reads as this case.
    check(
        `not measured: the 0.75 share of the wall clock was not measured -- host load ` +
            `${loadClass.load1} against ${loadClass.nproc} cores`,
        row &&
            typeof row.cpu_ms === 'number' &&
            row.cpu_ms > 0 &&
            typeof row.timeout_progress === 'string' &&
            /no progress/.test(row.timeout_progress),
        row ? `cpu_ms ${row.cpu_ms}, progress ${String(row.timeout_progress)}` : 'no row',
    )
}
check(
    'the figure is not the absent-reading reason',
    row && row.cpu_reason === null,
    row ? String(row.cpu_reason) : 'no row',
)
check(
    'nothing was printed before the bound',
    row && row.stdout_bytes === 0 && row.stderr_bytes === 0,
    row ? `stdout_bytes ${row.stdout_bytes}, stderr_bytes ${row.stderr_bytes}` : 'no row',
)
check(
    'the verdict says it made no progress',
    row && typeof row.timeout_progress === 'string' && /no progress/.test(row.timeout_progress),
    row ? String(row.timeout_progress) : 'no row',
)

// The other path: an orderly end still writes its one line, and the handler installed above did not
// put a second one beside it.
const orderly = runOrderlyReport()
check('an orderly end still writes a report', orderly.lines.length === 1, `${orderly.lines.length} line(s)`)
let orderlyLine = null
try {
    orderlyLine = orderly.lines.length === 1 ? JSON.parse(orderly.lines[0]) : null
} catch (error) {
    orderlyLine = null
}
check(
    'the orderly line is the JSON line the runner reads',
    orderlyLine !== null && typeof orderlyLine.cpu_ms === 'number' && orderlyLine.signal === null,
    JSON.stringify(orderly.lines).slice(0, 300),
)
check('the run under the bound printed its version', /Camel v\d/.test(orderly.stdout), orderly.stdout.slice(0, 200))

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)