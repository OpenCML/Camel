#!/usr/bin/env node
/**
 * A `camel` case that prints one line and then waits: the runner records its CPU time, and the
 * figure is at most a quarter of the wall clock, beside a byte count that says it got as far as
 * printing.
 *
 * This is the other half of `cpu_report_timeout_busy`: the same bound ends both, and the record has
 * to tell them apart. A case waiting on the clock has no CPU to speak of, and the bytes on its pipes
 * say it was alive rather than stuck before its first statement -- "hung" and "still working" are
 * different readings of the same wall clock, and the verdict says which one it made from the count.
 * Red when the row has no figure, when the figure is more than a quarter of the wall clock (a wait
 * is not work), when nothing was printed (this program prints before it waits), or when the verdict
 * reads as if the case had made no progress.
 *
 * Run: node test/cases/repo/tools/cpu_report_timeout_sleep.mjs
 */
import { runOrderlyReport, runTimedCase } from '../../../tools/camel-timeout-record.mjs'

const TIMEOUT_MS = 2000
// Far past the bound: the case must still be waiting when it is ended, not about to finish.
const SLEEP_SECONDS = 12.0

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

const reading = runTimedCase({
    label: 'sleeping',
    timeoutMs: TIMEOUT_MS,
    program: [
        'import time',
        '',
        'func main() sync {',
        "    println('awake before the bound')",
        `    time::sleep(${SLEEP_SECONDS.toFixed(1)})`,
        '}',
        '',
    ].join('\n'),
})
const row = reading.row
console.log(
    `sleeping: ${reading.wallMs} ms of run, row ${row ? `timed_out=${row.timed_out} cpu_ms=${row.cpu_ms} ` +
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
// A waiting case has paid only the cost of starting the process; a busy one spends nearly all of
// its wall clock (`cpu_report_timeout_busy` uses three quarters as its bar). A quarter leaves room
// for a loaded host's startup cost while keeping the waiting reading on its own side of the gap.
check(
    'the figure says the case was waiting, not working',
    row && typeof row.cpu_ms === 'number' && typeof row.child_ms === 'number' && row.cpu_ms * 4 <= row.child_ms,
    row ? `cpu_ms ${row.cpu_ms} against child_ms ${row.child_ms}` : 'no row',
)
check(
    'the figure is not the absent-reading reason',
    row && row.cpu_reason === null,
    row ? String(row.cpu_reason) : 'no row',
)
check(
    'the line it printed is on the record',
    row && row.stdout_bytes > 0,
    row ? `stdout_bytes ${row.stdout_bytes}, stderr_bytes ${row.stderr_bytes}` : 'no row',
)
check(
    'the verdict says it was in flight',
    row && typeof row.timeout_progress === 'string' && /in flight/.test(row.timeout_progress),
    row ? String(row.timeout_progress) : 'no row',
)

// The orderly path writes one line as well, on this program's own reporting too.
const orderly = runOrderlyReport()
check('an orderly end still writes a report', orderly.lines.length === 1, `${orderly.lines.length} line(s)`)

console.log(failed ? 'FAIL' : 'PASS')
process.exit(failed ? 1 : 0)