// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Self-test of the plan runner. It covers:
//
//   * the back-end matrix (`backends`, `backends_agree`, `known_fail`, the `[defaults]` table):
//     matrix.plan.toml, whose tests pass and fail on purpose;
//   * the plan schema: a misspelled key or a known key of the wrong type fails its own plan with
//     the file, the test and the key named, while a valid plan in the same directory still runs;
//     `expect_stdout_exact` (and its legacy name `expect_stdout`) compares the whole output;
//   * the `known_fail` gate: a marked case that names no owner, no reason, a placeholder reason, a
//     reason that names no wall or no sentence is refused where its plan is loaded, by name, and an
//     entry that carries all four loads, runs and reports `[XFAIL]` with its owner printed;
//   * the payload a `verify_script_path` receives: the resolved case path under `case_path` and
//      the other fields docs/test-plans.md documents;
//   * the per-test scratch directory: scratch.plan.toml is run twice, and a test must not see
//     another test's (or an earlier run's) files in its `${test_tmp}` directory; the scratch
//     directory must lie under this run's `tmp/test/run-<pid>`; a file another run keeps under
//     tmp/test survives, and the run root is removed on success and kept on failure;
//   * parallel execution, the serial mark and the tier filter: parallel.plan.toml must print the
//     same status lines in the same order with `--jobs 4` as with `--jobs 1`, and its tests must
//     overlap; the tests of serial.plan.toml marked `parallel = false` must overlap nothing;
//     tier.plan.toml must be selected test by test by `--tier fast|slow|all` when its DIRECTORY
//     is the target, and run in full when its FILE is the target;
//   * the risk-based fast sample of a `[[sweeps]]` entry: three copies for a plan tagged
//     collections, one for the rest, every copy under `--tier all`;
//   * the identity of a sweep copy: two source plans that both have a test named `shapes` keep
//      four distinct names, and one source test reused under two sweeps keeps two;
//   * the entries a sweep does not cover, counted: how many `negative` entries its source plans
//      declare, how many it copies, and how many it leaves out (the line below `[calibration]`);
//   * a benchmark whose timed pass fails: `--timeit` then reports the failed iteration with no
//      mean, and the runner reports that failure instead of throwing on the missing metric;
//   * a case whose own bound took it: the runner re-runs it once at the end, with twice the
//      bound, prints the case's one line with both attempts on it, counts it once in the total and
//      once in the re-run count, and keeps the first attempt's record under `rerun/first/`;
//   * the `--changed` mapping: the directory rule and the file rules together (the mirrored
//     plan plus the plans outside that tree that catch the same change), the plans that
//     follow `--tier`, the forbidden perf/GC-stress/progen boundary, the base branch and its
//     CAMEL_TEST_BASE override;
//   * every tracked file is selected by a rule or names an allowed rule-less class: a new kind
//     of file (a new extension under a new path) cannot be dropped from `--changed` silently
//     
//   * every plan file under test/plans/ is selected by at least one case path it names, and a
//      target may omit the `.plan.toml` suffix of a plan file;
//   * the mirror image: no fast case path selects a slow-cost plan in full unless that plan is
//     the only plan that runs the case, or the selection file records the shared case with a
//      reason.
import fs from 'fs'
import os from 'os'
import path from 'path'
import { execFileSync, spawnSync } from '../../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'url'
import { changedBase, plansForChanges, resolvedSelection } from '../../runner.mjs'
import { describeChangedBase, resolveChangedBase } from '../../../scripts/lib/changed-base.mjs'
import { measuredInstall, negativeSweepAccounting, negativeSweepLine, timeoutKillVerdict } from '../run-tests.mjs'
import { cudaVisibilityAudit } from '../check-cuda-visibility.mjs'
import { planKindProblems } from '../plan-kinds.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '..', '..', '..')
const runner = path.join(path.dirname(here), 'run-tests.mjs')
// What this host records about a death is the host's, and two checks below read a fixture that
// states one death in each of the two vocabularies: a POSIX host reports the signal and no exit
// status, Windows reports the exit status and no signal (signal.plan.toml, `abrt`/`abrt_as_exit`).
const IS_WINDOWS = process.platform === 'win32'
const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')
// The width every child run of this self-test is taken at. A runner that is not told takes
// `availableParallelism` -- 32 on the gate host -- and then its readings move with its neighbours:
// the sweep fixture's 13 cases came back all FAIL with `pass: 0` while the same
// fixture, run at 32 on a quieter host, was 13/13. All thirteen failing, none
// passing, is the shape of "squeezed out", not the shape of "one assertion chose wrongly"; and a
// judgement that moves with the load is neither a red nor a green.
// The checks below compare against fixed strings, so the width they are taken at has to be fixed
// too. Four is a width this fixture's work is small enough to fill and small enough not to swamp;
// one would make the wall time unacceptable, and it is not what the plan layer runs at either.
const SELFTEST_JOBS = '4'
// Printed at the end and read by nothing: how many child runs this file started, and what the
// whole thing cost in CPU and in wall time. The three numbers belong together because the bound
// this self-test runs under rose twice on readings that were never the same kind, and a host that
// reports its own cost is the only thing that stops the next raise from being a guess.
const cost = { children: 0, cpuStart: process.cpuUsage(), wallStart: process.hrtime.bigint() }
// What each child run was actually started with, counted at the spawn and never read back from
// `SELFTEST_JOBS`. The distinction is the whole point of the [calibration] line: the constant says
// what this file meant to pass, and a line that prints the constant is not a reading -- blanking the
// constant left the line saying `jobs=4` while every child took the runner's default width, so the
// one thing the line exists for (the width these readings were taken at) was the one thing it never
// measured. `inherited` is the state of a child started with no width of ours and therefore with the
// runner's own (`availableParallelism`); it is a different word on the line for exactly that reason.
const widthTally = { fixed: 0, named: 0, inherited: 0, cli: 0 }
const widthsPassed = new Set()
const problems = []
const scratchRoot = path.join(repoRoot, 'tmp', 'test')
// When the self-test runs under the runner, this is its own scratch directory; a direct run
// keeps the logs under tmp/ with its own pid in the name.
const probeLogDir = process.env.CAMEL_TEST_TMPDIR || path.join(repoRoot, 'tmp')
fs.mkdirSync(probeLogDir, { recursive: true })
// The child runs below exercise the machine-wide GPU case lock and the driver-OOM retry. Their
// lock and OOM state are this self-test's, not the host's: the lock path is unique to this process
// and under its scratch area, and the OOM state file lies outside any case's scratch so a retry can
// see that the first attempt happened.
const gpuLockPath = path.join(probeLogDir, `gpu-case-selftest-${process.pid}.lock`)
const gpuOomState = path.join(probeLogDir, `gpu-oom-selftest-${process.pid}.txt`)

function runRunner(args, extraEnv = {}) {
    cost.children += 1
    // A child run that names its own width (`--jobs 1` for the serial check, `--jobs 4` for the
    // parallel one) keeps it: the width is the subject of those checks. Every other child run is
    // taken at `SELFTEST_JOBS`, which is what makes its reading independent of the load it is
    // started under. The flag goes before the target, where the runner reads it.
    //
    // What this call appends is recorded here, where the decision is made, because the line that
    // reports it used to report the constant instead -- see `widthTally`. A blank `SELFTEST_JOBS`
    // appends nothing rather than an empty `--jobs`: that is a child with no width of ours, and it
    // is the state the control experiment puts this file in to show the line can tell the two apart.
    const namesItsOwnWidth = args.includes('--jobs')
    const width = namesItsOwnWidth || !SELFTEST_JOBS ? [] : ['--jobs', SELFTEST_JOBS]
    if (namesItsOwnWidth) {
        widthTally.named += 1
    } else if (width.length > 0) {
        widthTally.fixed += 1
        widthsPassed.add(SELFTEST_JOBS)
    } else {
        widthTally.inherited += 1
    }
    // The fixtures here are about the runner itself, and several of them are about one back end by name
    // (the `.jit` and `.prl` copies of the back end matrix), so a child run reads every back end unless it
    // says which it wants: the runner's own default is the one back end a run is usually about.
    const backends = args.some((arg) => arg === '--backends' || arg.startsWith('--backends=')) ? [] : ['--backends', 'all']
    const proc = spawnSync(process.execPath, [runner, ...width, ...backends, ...args], {
        encoding: 'utf8',
        cwd: repoRoot,
        env: { ...process.env, CAMEL_TEST_GPU_LOCK_PATH: gpuLockPath, ...extraEnv },
    })
    return { status: proc.status, output: stripAnsi(`${proc.stdout}${proc.stderr}`), pid: proc.pid }
}

// `test/runner.mjs` is the command `node scripts/test.js` runs: target resolution, `--changed`
// and `--list` live there, above the plan runner. A check of a target shorthand has to go
// through it, not through run-tests.mjs, or it would test a different parser.
function runTestCli(args, extraEnv = {}) {
    cost.children += 1
    // No width here, and none wanted: these calls only resolve a target (`--list`), so the width
    // they would run at is not part of what they check. They are counted in their own bucket so the
    // [calibration] line can account for every child it printed a total for.
    widthTally.cli += 1
    const proc = spawnSync(process.execPath, [path.join(repoRoot, 'test', 'runner.mjs'), ...args], {
        encoding: 'utf8',
        cwd: repoRoot,
        env: { ...process.env, ...extraEnv },
    })
    return { status: proc.status, output: stripAnsi(`${proc.stdout}${proc.stderr}`), pid: proc.pid }
}

function statusLines(output) {
    return [...output.matchAll(/^\[(PASS|FAIL|XFAIL|SKIP|NOTRUN)\] (\S+)/gm)].map((match) => `${match[1]} ${match[2]}`)
}

// This fixture's own status lines: the entries whose name carries `needle`, in the order the run
// printed them. A run of eight fixtures has eight fixtures' lines, and a claim about one of them has
// to be read off that one.
function statusLinesMatching(output, needle) {
    return statusLines(output).filter((line) => line.includes(needle))
}

function summaryLine(output) {
    return output.match(/^\[SUMMARY\].*$/m)?.[0] || 'none'
}

function readIntervals(file) {
    const intervals = new Map()
    for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
        const match = /^(\S+) (start|end) (\d+)$/.exec(line.trim())
        if (!match) continue
        const entry = intervals.get(match[1]) || {}
        entry[match[2]] = Number(match[3])
        intervals.set(match[1], entry)
    }
    return intervals
}

// The intervals the probe recorded under the names `pattern` matches, and nothing else: several
// fixtures of one run write to one log, and a count read off the whole log would be the count of the
// run rather than the count of the fixture. The names are the probe's (`p1`, `s1`), not the tests'
// (`parallel.p1`, `serial.first`): selftest_probe.mjs logs the name it was handed.
function intervalsNamed(file, pattern) {
    const kept = new Map()
    // A run that never started writes no log, and a missing log is a reading of zero intervals --
    // not a crash of this file, which has to reach its own `problems` list to say so.
    if (!fs.existsSync(file)) return kept
    for (const [name, entry] of readIntervals(file)) {
        if (pattern.test(name)) kept.set(name, entry)
    }
    return kept
}

// One plan's own lines. The runner prints `[PLAN] : <plan id>` when a plan's first entry starts and
// that plan's results in plan order under it, so the lines between two headers are one plan's: its
// status lines, its failure notes, its repair hints. This is what lets several fixtures share one
// run without the second one's reading being taken off the first one's lines -- an "unexpected
// test" or a "no runner error" is a claim about a plan, and it stays one.
function planSection(output, planId) {
    const marker = `[PLAN] : ${planId}`
    const start = output.indexOf(marker)
    if (start < 0) return ''
    const rest = output.slice(start + marker.length)
    const next = rest.indexOf('[PLAN] :')
    return next < 0 ? rest : rest.slice(0, next)
}

// --- is there an install to measure? -----------------------------------------------------------
// Every check below reads the output of a child run, and a child run does not start without an
// install: `preflightBuild` prints `[FAIL] no Release binary at <out/latest/bin/camel.exe>` and
// exits 2. Asked once per check, that single state came back as a page of reds in the shape
// "expected PASS, got undefined" and "unexpected summary (none)" -- none of them about the code,
// all of them about a binary that is not there, and two of them were tracked for a day as a defect
// that did not exist. So the question is asked once, here, before any check starts, and it is
// answered with ONE red that says what was not measured, why, and what to do about it.
//
// It is a red (`[FAIL]`, exit 1) and not a `[SKIP]`: `[SKIP]` is this project's word for a host
// state that makes a measurement a plan DID run impossible (no CUDA card, no driver), and it leaves
// the run green. Here nothing ran, because this tree was not built -- a skip would report "green,
// nothing to see", and a red does not have to mean "the code is wrong" as long as it says which of
// the two it is. The line below says "not measured", not "failed", for exactly that reason.
//
// This is also not a deletion of the checks: with an install present every one of them runs, and a
// run in which the install disappears halfway still reddens the check that lost its summary.
const install = measuredInstall()
if (!install.present) {
    console.error(
        `[FAIL] self-test: not measured -- no testable install: no ${install.label} binary at ` +
            `${install.exe}, and preflightBuild (test/tools/run-tests.mjs) refuses to start a run ` +
            `without one, so no child ran and none of this file's checks was evaluated.`
    )
    console.error(
        '    Not measured: the back-end matrix, the plan-schema refusals, the known_fail gate, ' +
            'expect_signal, the per-test scratch directory, parallel and serial execution, the tier ' +
            'filter, the sweep sample, --changed, a failing benchmark, the gate split, CUDA ' +
            'visibility, and the GPU card a test is given.'
    )
    console.error(`    Build it first: ${install.buildCommand}`)
    process.exit(1)
}

// --- the runs, grouped by what they claim -----------------------------------------------------
// A child run is not free: before it starts anything it asks the checkout what it is (`git status`
// twice, the watcher over every directory), reads the plans it selected, prunes `test/results` and
// writes its own record. On the gate host that fixed cost is 0.3 s of the 0.4 s an empty fixture
// costs, and it is the reason this file used to be the slowest single entry of the gate: 39 starts
// paid it 39 times. What a run can carry is decided by what it *reports*, and it reports one exit
// code plus one status line per entry, so the claims below group by the configuration a run is
// taken at -- its exit code, its width, its tier, its environment and its entry point -- and
// inside one configuration each claim is read off its own entries (its own plan, its own names, its
// own message) and never off a neighbour's.
//
// 39 subjects, 22 runs. The 17 starts that are gone were not 17 claims: a subject is not a
// configuration. Nine green fixtures were one run, four failing ones another, the three sweep
// samples were already in the same runs as the tier fixture that owns their layer, the two claims
// taken at `--jobs 1` were one run, and `tier.plan.toml` was started twice for the same reading
// (`--tier fast` and no `--tier` at all: the runner's default tier IS fast, so those two runs were
// one run twice -- the only genuine duplicate in the 39).
//
// What this costs is one line per fixture: an exact `[SUMMARY]` counts the run, not the fixture, so
// a per-fixture count is read as the count of that fixture's own entries and refusals. Nothing is
// asserted less: every name, message and count below is the one it was, and each is attributed to
// the plan it belongs to.

// --- the fixtures whose failure is the point: one run, four subjects ---------------------------
// The back-end matrix, the plan-schema refusals, the `known_fail` gate and the failing benchmark all
// expect exit 1, all run at the default width and tier, and none of them claims that nothing
// started -- so they are one run. Each is read off its own lines: the matrix's 36 named entries out
// of its own `[PLAN] : selftest.matrix` section (which is what keeps "no unexpected test" a claim
// about the matrix), the eight refusals by the plan file each message names, and the benchmark by
// the failure note of its one entry.
const failures = runRunner([
    path.join(here, 'matrix.plan.toml'),
    path.join(here, 'strict'),
    path.join(here, 'knownfail'),
    path.join(here, 'benchmark_failure.plan.toml'),
])
const output = failures.output
const matrixOutput = planSection(output, 'selftest.matrix')
const backends = ['nvm', 'fvm', 'jit', 'prl']
const expected = {
    plain: 'PASS',
    starts_with: 'PASS',
    starts_with_fails: 'XFAIL',
    exact: 'PASS',
    exact_fails: 'XFAIL',
    exact_legacy: 'PASS',
}
const expectAll = (name, status, exceptions = {}) => {
    for (const backend of backends) {
        expected[`${name}.${backend}`] = exceptions[backend] || status
    }
}
expectAll('agree', 'PASS')
// The six entries whose failure is the point are marked `known_fail` in the plan, so they report
// `[XFAIL]` and are counted as known failures. One entry is red on purpose and stays red:
// `known_but_passes` is the fixture for a mark that has healed, and marking it would be the same
// mistake the other way round. If one of the marked ones ever passes, the runner reports
// "marked known_fail on '<backend>' but passes: remove the mark" and this fixture turns red --
// which is what keeps "expected to fail" from becoming "never fails".
expectAll('stdout_differs', 'PASS', { jit: 'XFAIL' })
expectAll('stdout_differs_known', 'PASS', { jit: 'XFAIL' })
expectAll('known_but_passes', 'PASS', { prl: 'FAIL' })
expectAll('column_differs', 'PASS', { fvm: 'XFAIL' })
expectAll('exit_differs', 'PASS', { prl: 'XFAIL' })
expectAll('fields_not_listed', 'PASS')
expected['not_contains'] = 'PASS'
expected['not_contains_fails'] = 'XFAIL'

const actual = {}
for (const [, status, name] of matrixOutput.matchAll(/^\[(PASS|FAIL|XFAIL|SKIP|NOTRUN)\] (\S+)/gm)) {
    actual[name] = status
}
for (const [name, status] of Object.entries(expected)) {
    if (actual[name] !== status) problems.push(`${name}: expected ${status}, got ${actual[name]}`)
}
// The matrix's own entries are the 36 named above and no other: read out of this plan's section,
// so a neighbour's entry in the same run cannot make the matrix look larger than it is.
for (const name of Object.keys(actual)) {
    if (!(name in expected)) problems.push(`unexpected test ${name}`)
}
const mustContain = [
    'differs from stdout_differs.nvm: stdout_normalized',
    'differs from column_differs.nvm: diagnostics',
    'differs from exit_differs.nvm: exit_code',
    "marked known_fail on 'prl' but passes: remove the mark",
    "the fixture's jit prints 41",
    'stdout does not start with "2\\n"',
    "stdout contains '42'",
    'expect_stdout_exact differs: first difference at offset 2 (expected 4 chars, got 3 chars)',
    // One summary for the run, so the arithmetic is read once, over all four fixtures: 36 matrix
    // entries + 3 strict + 11 known_fail (six refused plans and five entries that load) + 1
    // benchmark = 51. One strict plan fewer than the line this replaces: the CPU-ceiling field
    // retired and the fixture that guarded it went with it, so two invalid plans remain where three
    // were, and this run's total and its failure count each fall by one. The pass and the
    // known-failure counts do not move, because a refused plan is neither.
    // The three entries this change adds are `anchor` (passes) and the two whose marks
    // have ended (`ends_arrived`, `waits_on`, both reported as failures), which is why the totals
    // are +3 entries, +1 pass, +2 fail over the previous line -- and why the known count did not
    // move: `waits_on`'s row leaves the roster when its reading is taken. `quoted_only` is the fifth
    // entry that loads, and it is a fifth known failure: its condition is quoted by its own failure
    // message and has not arrived, so the +1 entry is +0 fail and +1 known failure, which is the
    // arithmetic that says the mark was excused and not reported as ended.
    '[SUMMARY] total: 51, pass: 30, fail: 12, known failures: 9',
]
for (const text of mustContain) {
    if (!output.includes(text)) problems.push(`output lacks: ${text}`)
}
// Failures fail the run; a known failure alone would not.
if (failures.status !== 1) problems.push(`runner exit ${failures.status}, expected 1`)

// A failed run keeps its root and says where: the per-test directories are gone, but what a
// program wrote outside them (or a report left later) is evidence, not garbage. One run, one root.
const matrixRoot = path.join(scratchRoot, `run-${failures.pid}`)
if (!output.includes(`[INFO] test scratch kept: ${matrixRoot}`)) {
    problems.push('the failed run did not print the kept test root')
}
if (!fs.existsSync(matrixRoot)) problems.push(`the failed run removed its root: ${matrixRoot}`)
fs.rmSync(matrixRoot, { recursive: true, force: true })

// --- the plan schema: an unknown key or a bad type fails its own plan -------------------------
// Three plan files share one directory: a misspelled key, a known key of the wrong type, and a
// valid plan. The two invalid plans must fail with the file, the test and the key named; the valid
// one must still run, so the error fails the plan and not the run. The directory is one of the four
// targets of the `failures` run above. A fourth plan, a CPU budget with no liveness bound beside it,
// went with the field: nothing declares a ceiling any more, so nothing can be refused for declaring
// one without a bound.
const strict = failures
if (!strict.output.includes('[PASS] valid')) problems.push('strict: the valid plan did not run')
if (!strict.output.includes('[FAIL] <invalid plan>')) {
    problems.push('strict: an invalid plan was not reported as a failing plan')
}
for (const text of [
    "test/tools/selftest/strict/unknown_key.plan.toml: test 'unknown': unknown key "
        + "'expect_stdout_exactt'; did you mean 'expect_stdout_exact'?",
    "test/tools/selftest/strict/wrong_type.plan.toml: test 'wrong_type': "
        + 'expect_stdout_exact must be a string, got 42',
]) {
    if (!strict.output.includes(text)) problems.push(`strict: output lacks: ${text}`)
}

// --- the `known_fail` gate: a marked case carries an owner, a wall and a sentence --------------
// the rule: a case that cannot pass today stays in the plan with the
// mark, who is responsible for making it green, and why it cannot pass. Two of the three used to be
// prose inside `known_fail_note`, which nothing checked and a review had to remember to read; they
// are fields now, and a plan that omits either is refused where it is loaded. A fourth field, the
// sentence the case prints today, is refused the same way: without it the runner takes any failure
// as the expected one, and another defect can wear the mark's name. Ten plan files share one
// directory -- six ways to be refused (five incomplete, one whose `known_fail_ends_when` is a
// sentence instead of a reading) and four entries that load: the complete mark, the two shapes of an
// ending that has already arrived, and one whose ending is quoted by its own failure message and has
// NOT arrived. The six must fail with the file, the case and the missing (or unusable) field named;
// the complete one must load, run, and report `[XFAIL]` with its owner printed beside the mark; the
// two arrived ones must be reported as failures and told to delete the mark; the quoted one must stay
// `[XFAIL]`, because a condition matched against the runner's own sentence would always be true. A
// default owner or a default reason would make the six pass and this block red, which is the
// direction that matters.
const knownfail = failures
// The five readings, each a refusal that names its own missing thing. Kept as pairs so the verdict
// printed below is read off the output and not off this file's intentions.
const knownfailReadings = [
    [
        'missing-owner',
        "test/tools/selftest/knownfail/no_owner.plan.toml: test 'no_owner': known_fail needs "
            + 'known_fail_owner',
    ],
    [
        'missing-reason',
        "test/tools/selftest/knownfail/no_reason.plan.toml: test 'no_reason': known_fail needs "
            + 'known_fail_reason',
    ],
    [
        'placeholder-reason',
        "test/tools/selftest/knownfail/vague_reason.plan.toml: test 'vague_reason': "
            + 'known_fail_reason is "待修", which says nothing about the wall',
    ],
    [
        'reason-names-no-wall',
        "test/tools/selftest/knownfail/no_wall.plan.toml: test 'no_wall': known_fail_reason names "
            + 'no wall',
    ],
    [
        'missing-msg',
        "test/tools/selftest/knownfail/no_msg.plan.toml: test 'no_msg': known_fail needs "
            + 'known_fail_msg',
    ],
    [
        'prose-trigger',
        "test/tools/selftest/knownfail/prose_ends.plan.toml: test 'prose_ends': known_fail_ends_when "
            + 'must be exactly one of { prints = "..." } or { passes = "..." }',
    ],
]
const knownfailVerdict = knownfailReadings.map(([what, needle]) => {
    const seen = knownfail.output.includes(needle)
    if (!seen) problems.push(`known_fail gate: ${what} was not refused by name; output lacks: ${needle}`)
    return `${what}=${seen ? 'refused' : 'MISSING'}`
})
// The complete entry is the control: the same mark, refused only for want of a field, must load and
// run. Its status and its owner are two different readings -- one says the gate let it through, the
// other says the field reaches the person reading the gate.
if (!/^\[XFAIL\] complete\b/m.test(knownfail.output)) {
    problems.push(`known_fail gate: the complete entry did not report [XFAIL]:\n${knownfail.output}`)
}
// The owner is printed through `printDetailLines`, which splits `key: value` into two padded
// columns -- the line reads `[INFO] known_fail_owner   the runner self-test`, with no colon left.
// The assertion is on that printed form, because that is the form the reader of a gate sees.
if (!/\[INFO\] known_fail_owner\s+the runner self-test\b/.test(knownfail.output)) {
    problems.push('known_fail gate: the owner was not printed on the [XFAIL] line')
}
knownfailVerdict.push(`all-three=${/^\[XFAIL\] complete\b/m.test(knownfail.output) ? 'accepted' : 'MISSING'}`)
// What would end the red, printed beside the name of every known failure the run accepted. The
// complete fixture carries the other three fields and no `known_fail_ends_when`, so its row is the
// reading the roster exists to expose -- `(no end condition)` in red, which is a red nobody has said
// how to end. Two readings, both off the output: the row for this fixture, and the closing count
// agreeing with the rows above it. The count is the metric a mark cannot hide inside -- before this,
// a red with no stated end was one number among `known failures: N` and nothing said which -- so the
// assertion is its arithmetic and not a literal, since this run's other fixtures are marked too.
const rosterRows = [...knownfail.output.matchAll(/^\[KNOWN\] (\S+): (.*)$/gm)]
const rosterCount = knownfail.output.match(
    /^\[KNOWN\] (\d+) of (\d+) known failure\(s\) carry no known_fail_ends_when$/m
)
const rosterFixture = rosterRows.some(
    ([, name, ends]) => name === 'selftest.knownfail.complete/complete' && ends.trim() === '(no end condition)'
)
if (!rosterFixture) {
    problems.push(`known_fail gate: the roster did not name the missing end condition:\n${knownfail.output}`)
}
const rosterArithmetic = rosterCount !== null
    && Number(rosterCount[2]) === rosterRows.length
    && Number(rosterCount[1]) === rosterRows.filter(([, , ends]) => ends.trim() === '(no end condition)').length
if (!rosterArithmetic) {
    problems.push('known_fail gate: the roster count does not agree with the rows it prints')
}
knownfailVerdict.push(`roster=${rosterFixture && rosterArithmetic ? 'named' : 'MISSING'}`)
// The strict half: a mark whose ending has arrived is a failure, in both shapes. `ends_arrived`
// prints the line its `prints` condition names, so it is read where the mark fires and reported on
// its own `[FAIL]` line; `waits_on` waits on `anchor`, which passes, so its reading can only be taken
// once every case has settled and it is printed after the results. An excused red whose ending has
// arrived would be a green nobody ever has to read again -- the same debt the STALE snippet entries
// carried -- so both readings are asserted here, off the output.
const endsPrints = /^\[FAIL\] ends_arrived\b/m.test(knownfail.output)
    && knownfail.output.includes(
        'known failure has ended: this entry already prints "ARRIVED fixture=knownfail the numbers are 2, 4 and 6"'
            + ' -- delete the mark'
    )
if (!endsPrints) {
    problems.push(`known_fail gate: a satisfied \`prints\` condition was not reported as a failure:\n${knownfail.output}`)
}
const endsPasses = knownfail.output.includes(
    'known failure has ended: this entry waits on `anchor`, which passed -- delete the mark'
)
if (!endsPasses) {
    problems.push(`known_fail gate: a satisfied \`passes\` condition was not reported as a failure:\n${knownfail.output}`)
}
// The third reading of the same mechanism, and the one that says a condition cannot satisfy itself:
// `quoted_only` never prints the line its `prints` condition waits for, and its
// `expect_output_contains` names that same line -- so the runner's own message about the missing line
// contains it verbatim (`output does not contain 'ARRIVED fixture=knownfail quoted-only ...'`). A
// condition read against the runner's message would be satisfied by the sentence explaining that it
// is unmet, and a legitimate mark would be reported as ended; that is the shape the merge rehearsal
// measured as three reds (`modules.onnx/ort_loop_values_dynamic` and the two
// `stated_mean_axis_*` gradients). The entry stays `[XFAIL]`, the ending block is not printed for it,
// and its end condition still reaches the roster. Read off the output, and off this fixture's own
// line rather than the run's, so a neighbour that prints the same words cannot answer for it.
const quotedOnlyEnds = 'known failure has ended: this entry already prints '
    + '"ARRIVED fixture=knownfail quoted-only the numbers are 2, 4 and 6"'
const quotedOnlyStaysMarked = /^\[XFAIL\] quoted_only\b/m.test(knownfail.output)
const quotedOnlyNotEnded = !knownfail.output.includes(quotedOnlyEnds)
const quotedOnlyRostered = rosterRows.some(
    ([, name, ends]) => name === 'selftest.knownfail.quoted_only/quoted_only'
        && ends.trim() === 'prints "ARRIVED fixture=knownfail quoted-only the numbers are 2, 4 and 6"'
)
if (!quotedOnlyStaysMarked || !quotedOnlyNotEnded) {
    problems.push(
        'known_fail gate: a `prints` condition was satisfied by the failure message that quotes it, '
            + 'so a legitimate mark was reported as ended:\n' + knownfail.output
    )
}
if (!quotedOnlyRostered) {
    problems.push(`known_fail gate: the roster did not name the quoted-only end condition:\n${knownfail.output}`)
}
knownfailVerdict.push(
    `strict-xfail=${endsPrints && endsPasses ? 'prints+passes' : 'MISSING'}`,
    `quoted-only=${quotedOnlyStaysMarked && quotedOnlyNotEnded && quotedOnlyRostered ? 'marked' : 'MISSING'}`
)
console.log(`[known_fail gate] ${knownfailVerdict.join('; ')}`)
// The two directories' refusals are counted where their plans are read, which is the one thing the
// single summary cannot say: it counts the run. Each refusal names its own plan file, so the count
// per directory is read from those lines and not from a total. Two in `strict/`, five here, and
// the fifth of the signal fixture's plans is refused for want of a signal in its own run.
const refusedIn = (dir) =>
    (failures.output.match(new RegExp(`\\[INFO\\] runner error: test/tools/selftest/${dir}/`, 'g')) || []).length
if (refusedIn('strict') !== 2) {
    problems.push(`strict: ${refusedIn('strict')} plan(s) refused, expected 2`)
}
if (refusedIn('knownfail') !== 6) {
    problems.push(`known_fail gate: ${refusedIn('knownfail')} plan(s) refused, expected 6`)
}

// --- expect_signal: a run that is meant to die of a named signal -------------------------------
// "This process dies of SIGABRT" had no way to be written: `expect_exit` compares an exit code a
// killed process does not have, and `known_fail` says the run is wrong today -- it turns the entry
// red the day the process stops dying, which is the opposite of what such an entry means. The
// fixture dies three ways, and only the first is green: of the signal the entry names, of a signal
// it does not name, and not at all. The last two are the discrimination, and the fifth entry writes
// no signal at all, which must be refused where the plan is read.
//
// The green entry is stated twice by the fixture, because what a host records about a death is the
// host's: POSIX ends the child with `signal = 'SIGABRT'` and no exit code, and Windows has no signal
// to report at all -- the same abort ends it with exit status 134. Each host reads the entry it can
// record and skips the other one BY NAME, with the host's answer printed as the reason, so the two
// hosts read the same five entries and the same summary; and the abort itself is measured on both,
// in the shape that host has for it. Skipping is not how this fixture turns green: an entry that
// vanished would be a lost measurement, and this check fails if either the pass or the skip is missing.
const signalDir = path.join(here, 'signal')
const signal = runRunner([signalDir])
if (signal.status !== 1) problems.push(`expect_signal: runner exit ${signal.status}, expected 1`)
if (!signal.output.includes('[SUMMARY] total: 5, pass: 1, fail: 3, skip: 1')) {
    problems.push(`expect_signal: unexpected summary (${summaryLine(signal.output)})`)
}
// The abort in this host's vocabulary, and the skip that says which vocabulary this run could not
// read. Both are asserted: a run in which neither entry passed is not the reading this fixture
// describes, and a run in which neither entry was reported as skipped has lost one silently.
const abrtRead = IS_WINDOWS ? 'abrt_as_exit' : 'abrt'
const abrtSkipped = IS_WINDOWS ? 'abrt' : 'abrt_as_exit'
if (!new RegExp(`^\\[PASS\\] ${abrtRead}\\b`, 'm').test(signal.output)) {
    problems.push(
        `expect_signal: the abort was not read as ${abrtRead} on this host:\n${signal.output}`
    )
}
if (!new RegExp(`^\\[SKIP\\] ${abrtSkipped}\\b`, 'm').test(signal.output)) {
    problems.push(
        `expect_signal: ${abrtSkipped} was neither run nor skipped by name on this host:\n${signal.output}`
    )
}
if (!signal.output.includes(IS_WINDOWS ? 'no signal deaths to report' : 'reports deaths by signal')) {
    problems.push(
        `expect_signal: the skip reason did not name this host's reading:\n${signal.output}`
    )
}
// The other direction, in the same words: a death by a signal the entry did not name is reported as
// the death that happened, and each host names that death its own way.
const wrongDeath = IS_WINDOWS
    ? 'expected signal SEGV, got exit 134'
    : 'expected signal SEGV, got signal SIGABRT'
if (!signal.output.includes(wrongDeath)) {
    problems.push(`expect_signal: a death by another signal was not reported that way:\n${signal.output}`)
}
if (!signal.output.includes('expected signal 15, got exit 0')) {
    problems.push(`expect_signal: a run that ended normally was not reported as not having died:\n${signal.output}`)
}
if (!signal.output.includes('expect_signal must name a signal')) {
    problems.push(`expect_signal: a plan that named no signal was not refused:\n${signal.output}`)
}
fs.rmSync(path.join(scratchRoot, `run-${signal.pid}`), { recursive: true, force: true })

//  --- the fixtures that are green on purpose: one run, eight subjects --------------------------
// Eight fixtures expect exit 0 at the default width and tier, and each of them claims something
// about its own entries: the payload a `verify_script_path` receives, a scratch directory per test,
// the order and the overlap of a parallel run, a serial mark overlapping nothing, the identity of a
// sweep copy, the CUDA visibility of a Python child, and a plan file named as a target running in
// full. They are one run because a run reports one exit code and one status line per entry -- the
// exit is read once, here, and every claim below is read off the entries that make it
// (`parallel.*`, `serial.*`, `poison:...`, `tier.*`), out of that plan's own lines, or out of its
// own intervals in the probe log.
//
// `tier.plan.toml` is that eighth subject, and it is where the file lost two starts rather than
// one: it used to be started twice, once with no `--tier` and once with `--tier fast`, and the
// runner's default tier IS fast (`test/tools/run-tests.mjs`, `tier: 'fast'`) -- so those two runs
// took the same reading of the same configuration, which is the one genuine duplicate among the 39.
// The explicit tiers this fixture is about are read further down, each in its own run.
const markerFile = path.join(scratchRoot, `marker-from-another-run-${process.pid}.txt`)
const intervalLog = path.join(probeLogDir, `selftest-intervals-${process.pid}.log`)
// One probe log per self-test process, appended to by every fixture that runs `selftest_probe.mjs`,
// so each reading below is filtered to the names it is about (`intervalsNamed`).
fs.rmSync(intervalLog, { force: true })
// A file another run keeps, under tmp/test and outside every `run-<pid>` root: this run must
// neither read it nor remove it, and neither must the second run of the scratch fixture below.
fs.mkdirSync(scratchRoot, { recursive: true })
fs.writeFileSync(markerFile, 'a file another run keeps')
const green = runRunner(
    [
        path.join(here, 'verify_payload.plan.toml'),
        path.join(here, 'scratch.plan.toml'),
        path.join(here, 'parallel.plan.toml'),
        path.join(here, 'serial.plan.toml'),
        path.join(here, 'sweep_names', 'collision.plan.toml'),
        path.join(here, 'sweep_names', 'reuse.plan.toml'),
        path.join(here, 'cuda-visibility', 'visibility.plan.toml'),
        path.join(here, 'tier', 'tier.plan.toml'),
    ],
    { SELFTEST_PROBE_LOG: intervalLog, SELFTEST_MARKER: markerFile }
)
if (green.status !== 0) problems.push(`green fixtures: runner exit ${green.status}, expected 0`)
// One summary for eight fixtures: 1 payload + 3 scratch + 6 parallel + 3 serial + 4 collision +
// 4 reuse + 5 visibility + 2 tier (the fast layer of a five-entry plan) = 28 entries, every one of them passing. Every one of those
// entries is named below, so a lost or doubled entry moves this line and its own fixture's reading.
if (!green.output.includes('[SUMMARY] total: 28, pass: 28, fail: 0')) {
    problems.push(`green fixtures: unexpected summary (${summaryLine(green.output)})`)
}
// A named plan file is read at the layer like any directory: at the default layer only its fast
// entries ran, and the run says how many of the plan's entries that was.
if (!green.output.includes('named plan target(s) read at --tier fast')) {
    problems.push(`green fixtures: the run did not say the named plan files were read at the layer (${summaryLine(green.output)})`)
}

//  --- the verify payload ----------------------------------------------------------------
// The fixture's script asserts that `case_path` is the resolved case path and that the other
// documented fields are present. Before the fix `case_path` was undefined here, so this plan
// failed with `undefined !== <path>`.
if (!green.output.includes('[PASS] payload.case_path')) {
    problems.push(`verify payload: case_path was not delivered:\n${green.output}`)
}

// --- the per-test scratch directory -----------------------------------------------------------
// A model written by one test must not be visible to another; a second run must inherit nothing
// from the first; and the scratch directory must be under this run's own tmp/test/run-<pid>.
const scratchPlan = path.join(here, 'scratch.plan.toml')
// The second run is the one claim of this fixture that cannot share a run: "a second run inherits
// nothing from the first" needs a first run, and the first one is inside `green` above. What it
// asserts is the same three entries plus the two facts about the root and the marker, read again --
// so a runner that reused one fixed scratch directory would fail here and only here.
fs.writeFileSync(markerFile, 'a file another run keeps')
const scratchAgain = runRunner([scratchPlan], { SELFTEST_MARKER: markerFile })
for (const [where, run] of [
    ['scratch run 1', green],
    ['scratch run 2', scratchAgain],
]) {
    if (run.status !== 0) problems.push(`${where}: runner exit ${run.status}, expected 0`)
    for (const name of ['scratch.write', 'scratch.absent', 'scratch.other_run_untouched']) {
        if (!run.output.includes(`[PASS] ${name}`)) problems.push(`${where}: ${name} did not pass`)
    }
    // The test checked, from inside, that its scratch directory is under a `run-*` root of
    // tmp/test (scratch.other_run_untouched). Here the run's own root, named for its process,
    // must be gone after a successful run.
    const runRoot = path.join(scratchRoot, `run-${run.pid}`)
    if (fs.existsSync(runRoot)) problems.push(`${where}: the successful run kept its root ${runRoot}`)
    if (!fs.existsSync(markerFile)) problems.push(`${where}: removed a file another run keeps`)
}
if (!scratchAgain.output.includes('[SUMMARY] total: 3, pass: 3, fail: 0')) {
    problems.push(`scratch run 2: unexpected summary (${summaryLine(scratchAgain.output)})`)
}
fs.rmSync(markerFile, { force: true })

// --- parallel execution: same output, overlapping tests --------------------------------------
const parallelPlan = path.join(here, 'parallel.plan.toml')
const parallel = green
const parallelIntervals = intervalsNamed(intervalLog, /^p[1-6]$/)
if (parallelIntervals.size !== 6) {
    problems.push(`parallel run: ${parallelIntervals.size} of 6 tests recorded an interval`)
}
const parallelEntries = [...parallelIntervals.entries()]
let overlapped = false
for (let i = 0; i < parallelEntries.length; i++) {
    for (let j = i + 1; j < parallelEntries.length; j++) {
        const [, a] = parallelEntries[i]
        const [, b] = parallelEntries[j]
        if (a.start < b.end && b.start < a.end) overlapped = true
    }
}
if (!overlapped) problems.push('parallel run: no two tests overlapped, so nothing ran in parallel')

// The same plan serially, in the run taken at `--jobs 1` below: the status lines, in order, must be
// identical to the parallel run's. Declared here so the two readings of the same plan are compared
// where the plan is, not where the run is.
const parallelOrder = statusLinesMatching(parallel.output, 'parallel.')
const expectedOrder = ['p1', 'p2', 'p3', 'p4', 'p5', 'p6']
    .map((name) => `PASS parallel.${name}`)
    .join('\n')
if (parallelOrder.join('\n') !== expectedOrder) {
    problems.push(`parallel run printed tests out of plan order: ${parallelOrder.join(', ')}`)
}

// --- a serial-marked test overlaps nothing ----------------------------------------------------
const serialPlan = path.join(here, 'serial.plan.toml')
const serial = green
const serialIntervals = intervalsNamed(intervalLog, /^s[1-3]$/)
if (serialIntervals.size !== 3) {
    problems.push(`serial-marked run: ${serialIntervals.size} of 3 tests recorded an interval`)
}
const serialEntries = [...serialIntervals.entries()]
for (let i = 0; i < serialEntries.length; i++) {
    for (let j = i + 1; j < serialEntries.length; j++) {
        const [nameA, a] = serialEntries[i]
        const [nameB, b] = serialEntries[j]
        if (a.start < b.end && b.start < a.end) {
            problems.push(`serial-marked run: ${nameA} and ${nameB} overlapped`)
        }
    }
}
// Its three entries, by name: the ordinary test, then the serial-marked pair, which runs after it.
const serialLines = statusLinesMatching(serial.output, 'serial.')
if (serialLines.join(', ') !== 'PASS serial.parallel_neighbour, PASS serial.first, PASS serial.second') {
    problems.push(`serial-marked run ran: ${serialLines.join(', ')}`)
}

// --- the tier filter, whether the target is a directory or a plan file -------------------------
// With the DIRECTORY as the target the layer selects test by test, and with the FILE as the target
// too: naming a plan does not widen the layer, `--tier all` does.
//
// A layer is a run's own property: one run is one `--tier`, so the four layers are four runs and
// they cannot be fewer. What they carry is not only this fixture: the sweep fixture below samples
// its copies per layer, so its entries ride in the same run as the tier fixture's -- same tier,
// same width, and their names are their own (`poison:...` against `tier.*`). That is three starts
// less, and no reading of either fixture moves.
const tierDir = path.join(here, 'tier')
const tierPlan = path.join(tierDir, 'tier.plan.toml')
const sweepDir = path.join(here, 'sweep')
const tierFast = runRunner(['--tier', 'fast', tierDir, sweepDir])
const tierSlow = runRunner(['--tier', 'slow', tierDir])
const tierMilestone = runRunner(['--tier', 'milestone', tierDir, sweepDir])
const tierAll = runRunner(['--tier', 'all', tierDir, sweepDir])
// The tier fixture's own entries, by name: the sweep's entries in the same run do not start with
// `tier.`, so a fixture that widened or narrowed moves this reading and nothing else.
const tierLinesFast = statusLines(tierFast.output).filter((line) => line.includes('tier.'))
const tierLinesMilestone = statusLines(tierMilestone.output).filter((line) => line.includes('tier.'))
const tierLinesAll = statusLines(tierAll.output).filter((line) => line.includes('tier.'))
if (!tierFast.output.includes('[SUMMARY] total: 15, pass: 15, fail: 0')) {
    problems.push(`--tier fast (directory): unexpected summary (${summaryLine(tierFast.output)})`)
}
if (tierLinesFast.join(', ') !== 'PASS tier.fast, PASS tier.default') {
    problems.push(`--tier fast (directory) ran: ${tierLinesFast.join(', ')}`)
}
if (!tierSlow.output.includes('[SUMMARY] total: 1, pass: 1, fail: 0')) {
    problems.push(`--tier slow (directory): unexpected summary (${summaryLine(tierSlow.output)})`)
}
if (statusLines(tierSlow.output).join(', ') !== 'PASS tier.slow') {
    problems.push(`--tier slow (directory) ran: ${statusLines(tierSlow.output).join(', ')}`)
}
// The milestone layer is its own name, not a synonym for slow: the fast and the slow runs above
// must not have selected it.
if (!tierMilestone.output.includes('[SUMMARY] total: 6, pass: 6, fail: 0')) {
    problems.push(`--tier milestone (directory): unexpected summary (${summaryLine(tierMilestone.output)})`)
}
if (tierLinesMilestone.join(', ') !== 'PASS tier.milestone') {
    problems.push(`--tier milestone (directory) ran: ${tierLinesMilestone.join(', ')}`)
}
if (!tierAll.output.includes('[SUMMARY] total: 22, pass: 22, fail: 0')) {
    problems.push(`--tier all (directory): unexpected summary (${summaryLine(tierAll.output)})`)
}
// There is no debug layer: an entry that needs a Debug build says `build = ["debug"]` and is skipped
// with that reason on another build, and asking for the layer by name is refused before anything
// starts. This one writes no run directory at all, which is why it is not a subject of any other run
// here.
const debugTier = runRunner(['--tier', 'debug', tierDir])
if (debugTier.status === 0 || !debugTier.output.includes('--tier must be one of')) {
    problems.push(`--tier debug: expected the name to be refused, got exit ${debugTier.status}: ${debugTier.output.slice(0, 200)}`)
}
// A named plan file is read at the layer like a directory. The layers below are named explicitly,
// and each starts only the entry of its own layer; `--tier all` starts every entry.
for (const [label, run, only] of [
    ['--tier slow', runRunner(['--tier', 'slow', tierPlan]), 'PASS tier.slow'],
    ['--tier milestone', runRunner(['--tier', 'milestone', tierPlan]), 'PASS tier.milestone'],
]) {
    if (!run.output.includes('[SUMMARY] total: 1, pass: 1, fail: 0')) {
        problems.push(`named plan (${label}): unexpected summary (${summaryLine(run.output)})`)
    }
    const ran = statusLines(run.output)
    if (ran.join(', ') !== only) {
        problems.push(`named plan (${label}) ran: ${ran.join(', ')}`)
    }
    if (!run.output.includes('named plan target(s) read at --tier')) {
        problems.push(`named plan (${label}): the run did not say the named plan was read at the layer`)
    }
}
const tierNamedAll = runRunner(['--tier', 'all', tierPlan])
if (!tierNamedAll.output.includes('[SUMMARY] total: 4, pass: 4, fail: 0')) {
    problems.push(`named plan (--tier all): unexpected summary (${summaryLine(tierNamedAll.output)})`)
}

// --- the risk-based fast sample of a sweep -----------------------------------------------------
// sweep/ holds two source plans (five tests tagged collections, four scalar tests) and the plan
// that sweeps them. In the fast layer the risky plan keeps three copies and the plain one one;
// `--tier all` keeps every copy. The source plans themselves always run.
//
// The three layers are the three runs above that already name a `--tier`, so the sweep's entries
// are read out of those runs: `poison:` is its own name space, and the counts below are that
// fixture's own entries, not the run's. The sweep is a copy of the layer, so it needs no start of
// its own.
if (tierFast.status !== 0) problems.push(`sweep fast: runner exit ${tierFast.status}, expected 0`)
const fastPoison = statusLines(tierFast.output).filter((line) => line.startsWith('PASS poison:'))
const riskyPoison = fastPoison.filter((line) => line.includes('poison:selftest.sweep.risky:'))
const plainPoison = fastPoison.filter((line) => line.includes('poison:selftest.sweep.plain:'))
if (fastPoison.length !== 4 || riskyPoison.length !== 3 || plainPoison.length !== 1) {
    problems.push(
        `sweep fast sampled ${fastPoison.length} copies (risky ${riskyPoison.length}, plain ${plainPoison.length}), expected 3 + 1`
    )
}
if (tierAll.status !== 0) problems.push(`sweep all: runner exit ${tierAll.status}, expected 0`)
if (statusLines(tierAll.output).filter((line) => line.includes('poison:')).length !== 9) {
    problems.push('sweep --tier all did not keep every copy')
}
// The copies the sample did not take are the milestone layer, by name: `--tier milestone` selects
// exactly those five (risky 2, plain 3) and none of the four the fast layer sampled.
if (tierMilestone.status !== 0) problems.push(`sweep milestone: runner exit ${tierMilestone.status}, expected 0`)
const milestonePoison = statusLines(tierMilestone.output).filter((line) => line.includes('poison:'))
const milestoneRisky = milestonePoison.filter((line) => line.includes('poison:selftest.sweep.risky:'))
const milestonePlain = milestonePoison.filter((line) => line.includes('poison:selftest.sweep.plain:'))
if (milestonePoison.length !== 5 || milestoneRisky.length !== 2 || milestonePlain.length !== 3) {
    problems.push(
        `sweep --tier milestone ran ${milestonePoison.length} copies (risky ${milestoneRisky.length}, ` +
            `plain ${milestonePlain.length}), expected the 5 unsampled ones (2 + 3)`
    )
}

//  --- a sweep copy's identity carries its source plan ------------------------------------
// Two source plans both have a test named `shapes`. A copy is named
// `<sweep>:<source plan id>:<source test>`; the source plan is what keeps the two apart. Before
// it was part of the name both plans' copies were called `poison:shapes.*`, and a back end waited
// for, and compared against, whichever `poison:shapes.nvm` ran last: the run reported a false
// failure (`differs from poison:shapes.nvm` or `reference back end did not run`) although every
// test had run. The fixture's two `shapes` print different words, so a reference that resolved
// to the other plan fails on `stdout_normalized` instead of passing by accident.
const collisionPlan = path.join(here, 'sweep_names', 'collision.plan.toml')
const collision = green
const collisionExpected = [
    'PASS poison:selftest.sweep.collision.alpha:shapes.nvm',
    'PASS poison:selftest.sweep.collision.alpha:shapes.fvm',
    'PASS poison:selftest.sweep.collision.beta:shapes.nvm',
    'PASS poison:selftest.sweep.collision.beta:shapes.fvm',
]
// Filtered to this fixture's copies: in a run of eight fixtures a reading of "everything the run
// printed" would be the run's, and the claim here is that THIS fixture's four copies are named
// after their source plan and that no copy is named after the bare source test.
const collisionLines = statusLinesMatching(collision.output, 'selftest.sweep.collision')
if (collisionLines.join('\n') !== collisionExpected.join('\n')) {
    problems.push(`sweep collision ran: ${collisionLines.join(', ')}`)
}
if (collision.output.includes('poison:shapes.')) {
    problems.push('sweep collision: a copy is still named after the source test alone')
}

// The other direction: one source test legitimately reused under two sweeps is two identities,
// and each copy's back ends compare against their own sweep's base. The fixture prints the
// sweep's environment variable, so the two sweeps' outputs differ and a copy that resolved its
// reference against the other sweep would fail.
const reusePlan = path.join(here, 'sweep_names', 'reuse.plan.toml')
const reuse = green
const reuseExpected = [
    'PASS poison:selftest.sweep.reuse.source:shapes.nvm',
    'PASS poison:selftest.sweep.reuse.source:shapes.fvm',
    'PASS poison_again:selftest.sweep.reuse.source:shapes.nvm',
    'PASS poison_again:selftest.sweep.reuse.source:shapes.fvm',
]
const reuseLines = statusLinesMatching(reuse.output, 'selftest.sweep.reuse')
if (reuseLines.join('\n') !== reuseExpected.join('\n')) {
    problems.push(`sweep reuse ran: ${reuseLines.join(', ')}`)
}

// --- where a red of a sweep copy says it lives -------------------------------------------------
// A copy belongs to the plan that runs it -- its log directory, its record, the cost it is charged
// to -- and its name carries the source plan's id. The file the case is written in appears on
// neither the verdict line nor the `[PLAN]` header above it, so a reader holding
// `poison:selftest.sweep_source.source:boom` opens the sweeper and finds no such test. The runner
// prints `[INFO] source plan: <path>` on the line under the verdict for that, and the pair below
// pins both directions: a copy's red carries the line and names the plan that wrote the case, and a
// sweeper whose *own* file is broken names itself and carries no such line. Only one of the two may
// move: an attribution that sent every red to a source plan would name a plan that wrote nothing.
const copySweep = path.join(here, 'sweep_source', 'copy.plan.toml')
const copySourceRel = path.relative(repoRoot, path.join(here, 'sweep_source', 'source', 'boom.plan.toml'))
    .split(path.sep).join('/')
const copyRun = runRunner([copySweep])
// The indented lines directly under one verdict line, and nothing else: a detail of the case above
// is the only thing that speaks for it, and the next verdict's details are not this one's.
const detailsUnder = (output, prefix) => {
    const lines = output.split(/\r?\n/)
    const at = lines.findIndex((line) => line.startsWith(prefix))
    if (at < 0) return null
    const details = []
    for (const line of lines.slice(at + 1)) {
        if (!/^\s+\[/.test(line)) break
        details.push(line.trim())
    }
    return details
}
const copyVerdict = detailsUnder(copyRun.output, '[FAIL] poison:selftest.sweep_source.source:boom')
const copyNames = copyVerdict !== null && copyVerdict.some(
    (line) => line.startsWith('[INFO] source plan') && line.includes(copySourceRel),
)
if (!copyNames) {
    problems.push(
        `sweep source: the copy's red does not name the plan file that wrote the case ` +
            `(run exit ${copyRun.status}; expected "[INFO] source plan  ${copySourceRel}" under ` +
            `[FAIL] poison:selftest.sweep_source.source:boom, got ${copyVerdict === null ? 'no such verdict' : JSON.stringify(copyVerdict)})`
    )
}

const brokenSweep = path.join(here, 'sweep_source', 'broken.plan.toml')
const brokenRel = path.relative(repoRoot, brokenSweep).split(path.sep).join('/')
const brokenRun = runRunner([brokenSweep])
const brokenNames = brokenRun.output.includes('runner error:') && brokenRun.output.includes(brokenRel)
const brokenCopied = /^\s+\[INFO\] source plan/m.test(brokenRun.output)
if (!brokenNames || brokenCopied) {
    problems.push(
        `sweep source control: a sweeper whose own file is broken must name that file and no copied ` +
            `one (run exit ${brokenRun.status}; names itself: ${brokenNames}; printed a source plan ` +
            `line: ${brokenCopied})`
    )
}

// --- the --changed mapping ---------------------------------------------------------------------
const hasPlan = (selection, name) => selection !== null && selection.names.includes(name)
const hasTarget = (selection, relative) =>
    selection !== null && selection.targets.some((target) => path.resolve(target) === path.join(repoRoot, relative))
const scheduler = plansForChanges(['src/stdlib/std/fvm/fastvm.cpp'])
if (!hasPlan(scheduler, 'smoke') || !hasPlan(scheduler, 'feat/linear')) {
    problems.push(`--changed: src/stdlib/std/fvm/ selected ${scheduler ? scheduler.names.join(', ') : 'nothing'}`)
}
const docs = plansForChanges(['docs/test-plans.md'])
if (!hasPlan(docs, 'repo/docs_links.plan.toml')) {
    problems.push(`--changed: docs/ selected ${docs ? docs.names.join(', ') : 'nothing'}`)
}
// The selection records are read by the tools that answer which plan reads a moved file, so a branch
// that only edits one of them (the moved-entry car does exactly that) must still read a plan: without
// a rule the change reached nothing and `--changed` refused the empty selection instead of reading it.
const selectionRecords = plansForChanges(['test/selection/moved-entries.json'])
if (!hasPlan(selectionRecords, 'repo/tools/selfchecks.plan.toml') || !hasPlan(selectionRecords, 'smoke')) {
    problems.push(
        `--changed: test/selection/ selected ${selectionRecords ? selectionRecords.names.join(', ') : 'nothing'}`
    )
}
// A directory rule names the plan that mirrors the path, and the file rule adds the plans
// outside that tree that the same change can break: tensor keeps its own plans and adds
// the autodiff plan, whose slow PyTorch comparisons stay out of --tier fast.
const tensor = plansForChanges(['src/stdlib/tensor/ops/binary_ops.cpp'])
if (!hasTarget(tensor, 'test/plans/feat/modules/tensor')) {
    problems.push(
        `--changed: src/stdlib/ selected ${tensor ? tensor.targets.join(', ') || tensor.names.join(', ') : 'nothing'}`
    )
}
if (!hasPlan(tensor, 'feat/modules/index_semantics.plan.toml')) {
    problems.push('--changed: src/stdlib/ did not add the operator/index semantics plans')
}
if (!hasPlan(tensor, 'feat/modules/autodiff.plan.toml')) {
    problems.push('--changed: the autodiff plan is not among the selected plans')
}
const nn = plansForChanges(['src/stdlib/nn/layers.cpp'])
if (!hasTarget(nn, 'test/plans/feat/modules/nn.plan.toml')) {
    problems.push(`--changed: src/stdlib/ did not select its plan file`)
}
// The plans no directory rule can reach: a tiles change selects the CPU plan and the GPU plans.
const tiles = plansForChanges(['src/stdlib/tiles/src/region_extract.cpp'])
for (const plan of [
    'feat/modules/tiles.plan.toml',
    'gpu/tiles.plan.toml',
    'gpu/tiles_rows.plan.toml',
    'gpu/tiles_transfer.plan.toml',
]) {
    if (!hasPlan(tiles, plan)) problems.push(`--changed: src/stdlib/ did not select ${plan}`)
}
const onnx = plansForChanges(['src/stdlib/onnx/exporter.cpp'])
if (!hasPlan(onnx, 'feat/modules/onnx.plan.toml') || !hasPlan(onnx, 'feat/trans')) {
    problems.push('--changed: src/stdlib/ did not select its plans')
}
const autodiff = plansForChanges(['src/stdlib/autodiff/pullback.cpp'])
if (!hasPlan(autodiff, 'feat/modules/autodiff.plan.toml')) {
    problems.push('--changed: src/stdlib/ did not select its plan')
}
// The optimizer, and the rule library it runs, select the opt plans (a directory, so the slow
// progen plan is filtered by --tier fast).
for (const file of ['src/stdlib/std/cxx/opt/generic/algebra.cpp', 'src/stdlib/rules.cml']) {
    const selection = plansForChanges([file])
    if (!hasPlan(selection, 'feat/opt') || !hasPlan(selection, 'feat/modules/rules.plan.toml')) {
        problems.push(
            `--changed: ${file} selected ${selection ? selection.names.join(', ') : 'nothing'}`
        )
    }
}
// A test case takes the directory rule too, down to the deepest plan that mirrors its
// directory: test/cases/compile/enum/ selects feat/compile/enum.plan.toml, not all of
// feat/compile; test/cases/modules/tensor/ selects the tensor plan directory.
for (const [file, expectedTarget] of [
    ['test/cases/compile/enum/shapes.cml', 'test/plans/feat/compile/enum.plan.toml'],
    ['test/cases/modules/tensor/bounds.cml', 'test/plans/feat/modules/tensor'],
]) {
    const selection = plansForChanges([file])
    if (!hasTarget(selection, expectedTarget)) {
        problems.push(`--changed: ${file} did not select ${expectedTarget}`)
    }
}
// test/cases/linear/loops/ mirrors loops.plan.toml; hof_declared, loops_in_arms and loop_collect
// read cases there too, so a rule beside the mirror names them and this reading keeps it true.
const loopCase = plansForChanges(['test/cases/linear/loops/onnx_exported.cml'])
if (!hasPlan(loopCase, 'feat/linear/loops.plan.toml')) {
    problems.push(
        `--changed: test/cases/linear/loops/ selected ${loopCase ? loopCase.names.join(', ') : 'nothing'}`
    )
}
// A tiles case reaches the GPU plan that reads it and none of the other eight: the nine GPU plans are
// added by ownership (`ownCases`), so the case edit selects the plan whose `case` names it and leaves
// the rest out. Naming them by directory would have dragged all nine into every tiles edit, which is
// the noise the entry exists to avoid -- and before the entry, no case path selected any of them.
const tilesCasePlans = [
    ['c2_training.py', 'gpu/c2.plan.toml'],
    ['gelu_operators.py', 'gpu/gelu.plan.toml'],
    ['layer_norm_operators.py', 'gpu/layer_norm.plan.toml'],
    ['softmax_operators.py', 'gpu/softmax.plan.toml'],
    ['mapped_shape_provenance.cml', 'gpu/tiles_shapes.plan.toml'],
    ['transformer_training_step.py', 'gpu/transformer.plan.toml'],
    ['shape_index_sqrt.cml', 'gpu/transformer.plan.toml'],
    ['reshape_shape_metadata.cml', 'gpu/transformer.plan.toml'],
    ['shape_metadata_list.cml', 'gpu/transformer.plan.toml'],
    ['nested_closure_placement.cml', 'gpu/transformer.plan.toml'],
    ['ordinary_block_observation.cml', 'gpu/block_residency.plan.toml'],
    ['ordinary_adam_loop.cml', 'gpu/block_residency.plan.toml'],
    ['adam_state_fork.cml', 'gpu/block_residency.plan.toml'],
    ['range_plan_axes.cml', 'gpu/range_metadata.plan.toml'],
    ['range_plan_payload.cml', 'gpu/range_metadata.plan.toml'],
    ['range_shape_guard.cml', 'gpu/range_metadata.plan.toml'],
    ['range_value_guard.cml', 'gpu/range_metadata.plan.toml'],
    ['host_scalar_conversion.cml', 'gpu/host_scalar_conversion.plan.toml'],
]
for (const [caseName, ownPlan] of tilesCasePlans) {
    const selection = plansForChanges([`test/cases/modules/tiles/${caseName}`])
    if (!hasPlan(selection, ownPlan)) {
        problems.push(`--changed: test/cases/modules/tiles/${caseName} did not select ${ownPlan}`)
    }
    const dragged = tilesCasePlans
        .map(([, plan]) => plan)
        .filter((plan) => plan !== ownPlan && hasPlan(selection, plan))
    if (dragged.length > 0) {
        problems.push(
            `--changed: test/cases/modules/tiles/${caseName} also selected ${dragged.join(', ')}`
        )
    }
}
const planFile = 'test/plans/smoke/core.plan.toml'
const ownPlan = plansForChanges([planFile])
if (!hasTarget(ownPlan, planFile)) {
    problems.push(`--changed: ${planFile} did not select itself`)
}
if (plansForChanges(['no/such/directory/file.txt']) !== null) {
    problems.push('--changed: an unmatched path selected plans instead of falling back')
}
// The forbidden layers stay unselectable: perf and the GC-stress plans. A change there falls back
// to the fast layer rather than running a plan the project keeps for a quiet machine. The progen
// plan is here for a different reason: editing the plan file itself must fall back too, and only
// the rule for its own harness may name it (checked below).
for (const file of [
    'benchmarks/run.py',
    'test/plans/perf/fib.plan.toml',
    'test/plans/stress/gpu/tiles_regions.plan.toml',
    'test/plans/stress/mm/gc.plan.toml',
    'test/plans/feat/opt/progen.plan.toml',
]) {
    if (plansForChanges([file]) !== null) {
        problems.push(
            `--changed: ${file} selected a plan; perf/GC-stress must be unselectable and a progen plan edit must fall back`
        )
    }
}
// The one door into the random-program plan, and the reason it is a door and not a hole: the
// harness that writes the programs is the one change that selects the plan. It is read at the
// layer asked for like every plan: the batch is a milestone entry, so a fast reading starts the
// plan's fast entries only and `--tier milestone` the batch.
const progenHarness = plansForChanges(['test/tools/progen/generate.py'])
const PROGEN_PLAN = 'feat/opt/progen.plan.toml'
if (!hasPlan(progenHarness, PROGEN_PLAN)) {
    problems.push(
        `--changed: test/tools/progen/ selected ${progenHarness ? progenHarness.names.join(', ') : 'nothing'}, not the progen plan`
    )
}
// The lock: a progen case and the plan file itself still select nothing of the kind, so the door
// above is the harness and not the corpus.
const progenCase = plansForChanges(['test/cases/opt/progen/findings/inline_fvm_arm_effect_lost.cml'])
if (hasPlan(progenCase, PROGEN_PLAN)) {
    problems.push('--changed: a progen case selected the progen plan; only test/tools/progen/ may')
}
const HARNESS_DOOR = 'test/tools/progen/'
const namesOnlyTheHarnessDoor = (rule) =>
    Array.isArray(rule.paths) &&
    rule.paths.length > 0 &&
    rule.paths.every((p) => typeof p === 'string' && (p === HARNESS_DOOR || p.startsWith(HARNESS_DOOR)))
const selectionDoc = JSON.parse(fs.readFileSync(path.join(repoRoot, 'test', 'plan-selection.json'), 'utf8'))
const forbiddenPlan = (name) =>
    name === 'perf' ||
    name.startsWith('perf/') ||
    name.startsWith('stress/') ||
    name === 'feat/mm/gc' ||
    name.startsWith('feat/mm/gc.') ||
    name.startsWith('feat/mm/gc_') ||
    name === 'feat/opt/progen' ||
    name.startsWith('feat/opt/progen.') ||
    name.includes('tiles_regions')
for (const rule of selectionDoc.rules || []) {
    for (const entry of rule.plans || []) {
        const name = typeof entry === 'string' ? entry : entry.plan
        const base = path.join(repoRoot, 'test', 'plans', ...String(name).split('/'))
        if (!fs.existsSync(base) && !fs.existsSync(`${base}.plan.toml`)) {
            problems.push(`plan-selection.json: '${name}' is not a plan in test/plans`)
        }
        if (forbiddenPlan(name) && !(name.startsWith('feat/opt/progen') && namesOnlyTheHarnessDoor(rule))) {
            problems.push(`plan-selection.json: '${name}' is a plan an ordinary change must not run`)
        }
    }
}
//  --- a rule-less file class cannot appear silently -------------------------------------
// `--changed` applies the rules per file. A file no rule matches is dropped from the union, and
// when another file in the same change does match, there is no fallback to notice it: the class
// runs nothing. That is how stdlib/signatures, the doc guards, the golden files and the debugger
// harness were being missed. This check walks every tracked file and fails on one that neither a
// directory rule nor a file rule selects, unless it names a class the project deliberately does
// not select. The allowlist is for the forbidden layers (perf, GC stress, PyTorch) and for the
// progen plan file, which is reachable only from its own harness, plus files no plan can read.
// (Vendored code, packaging, CI configuration.)
const RULELESS_ALLOWED = [
    {
        match: /^packaging\//,
        why: 'the Python packaging sources; no test plan reads them',
    },
    {
        match: /^internal\//,
        why: 'the repository keeps its own records here -- work items, reports, reviews, archives and the measurements they cite -- and no test plan reads them; the tools under internal/tools are named by their own rules',
    },
    {
        match: /^docsgen\//,
        why: 'the generated documents and the tables they read; a script produces them and no test plan reads them',
    },
    {
        match: /^benchmarks\//,
        why: 'timing is the manual perf layer: the benchmark drivers and their PyTorch baselines select nothing, and a change there must not select a perf plan; what the programs compute is read by feat/benchmarks/smoke.plan.toml, which benchmarks/rq1, rq2, rq3 and parallel select, so those are not what this entry is for',
    },
    {
        match: /^showcase\//,
        why: 'the showcase programs are the manual perf layer',
    },
    {
        match: /^promo\//,
        why: 'the promo film, the logo and the motion-graphics sources are the manual marketing material; no test plan reads them',
    },

    {
        match: /^third_party\//,
        why: 'vendored third-party code; no plan owns it',
    },
    {
        match: /^(\.github|\.vscode|\.husky)\//,
        why: 'CI and editor configuration; no test plan reads it',
    },
    {
        match: /^(LICENSE|ABOUT|ZEN|CHANGELOG\.md|changes\.log|conanfile\.txt|package-lock\.json|export_matrix\.(csv|md))$/,
        why: 'repository metadata and generated release artifacts; no plan reads them',
    },
    {
        match: /^\.(clang-format|clang-format-version|gitattributes|gitignore|prettierrc)$/,
        why: 'repository-wide formatting/ignore configuration; no plan reads it',
    },
    {
        match: /^CMakePresets\.json$/,
        why: 'the CMake preset file at the root: build configuration every build reads and no test plan does, so it is named here rather than read into a plan (3d3e075a00)',
    },
    {
        match: /^test\/\.gitignore$|^test\/README\.md$|^test\/plans\/\.gitkeep$/,
        why: 'test scaffolding and its own documentation; no plan reads them',
    },
    {
        match: /^test\/selection\//,
        why: 'records of the selection itself (the map of moved plan entries, the ratio and load tables); no plan reads them',
    },
    {
        match: /^test\/cases\/opt\/progen\/(README\.md|findings\.json)$/,
        why: 'the progen corpus documentation and its findings index are read by the manual progen tool; the finding and judgement programs next to them are named by rules',
    },
    {
        match: /^test\/plans\/perf\//,
        why: 'the perf plans are deliberately not selectable',
    },
    {
        match: /^test\/plans\/stress\//,
        why: 'the stress plans are read only when someone names one, and a change never selects them',
    },
    {
        match: /^test\/plans\/feat\/opt\/progen\.plan\.toml$/,
        why: 'a progen plan edit falls back to the fast layer: the plan is named only by the rule for test/tools/progen/, not by its own file or by a case',
    },
    {
        match: /^test\/fixtures\//,
        why: 'the source fixtures of the node-kind census and its prefilter, read by two node test files that no plan entry runs -- scripts/check-node-kind-switch.test.mjs and test/tools/node-kind-switch.test.mjs -- so a change here selects nothing, and a rule naming the plans those two files do select would claim a reading no plan takes: test/fixtures/census-half-document.js, test/fixtures/census-six-switches.cpp, test/fixtures/census-unreadable-unit.cpp, test/fixtures/node-kind-prefilter/alias-unit.cpp, test/fixtures/node-kind-prefilter/include/alias.h, test/fixtures/node-kind-prefilter/include/kinds.h, test/fixtures/node-kind-prefilter/quiet-unit.cpp',
    },
]
// The index plus the files git would add: a class added but not committed yet must be caught
// too (the red proof adds one, and the remote host receives it as an untracked file). Ignored
// paths stay out, so build output and tmp/ do not trip the check.
const trackedFiles = execFileSync('git', ['ls-files', '-z', '--cached', '--others', '--exclude-standard'], {
    cwd: repoRoot,
    encoding: 'utf8',
})
    .split('\0')
    .filter(Boolean)
const uncoveredFiles = trackedFiles.filter(
    (file) => plansForChanges([file]) === null && !RULELESS_ALLOWED.some((entry) => entry.match.test(file))
)
if (uncoveredFiles.length > 0) {
    const classes = new Map()
    for (const file of uncoveredFiles) {
        const segments = file.split('/')
        const top = segments.length > 1 ? `${segments[0]}/` : '(root) '
        const extension = path.extname(file) || '(none)'
        const key = `${top}*${extension}`
        if (!classes.has(key)) classes.set(key, [])
        classes.get(key).push(file)
    }
    const named = [...classes.entries()]
        .map(([key, files]) => `${key} (${files[0]}${files.length > 1 ? ` and ${files.length - 1} more` : ''})`)
        .join('; ')
    problems.push(
        `plan-selection: ${uncoveredFiles.length} tracked file(s) match no rule and are not an allowed rule-less class: ${named}`
    )
}
for (const entry of RULELESS_ALLOWED) {
    if (!trackedFiles.some((file) => entry.match.test(file))) {
        problems.push(`plan-selection: allowlist entry matches no tracked file (${entry.why})`)
    }
}

//  --- every plan file of the branch is reachable from a case path ------------------------
// `--changed` selects plans through files, never through a plan's existence. A plan that no case
// path selects is a plan the change that breaks its cases never runs, and the per-file check
// cannot see it: the case files themselves are covered, they just select another plan. Both sides
// are derived from the tree (no count is written down): the plan files under test/plans/, the
// `case` entries each one names (resolved the way the runner resolves them), and the selection
// `plansForChanges` returns for every case path and its directory. A plan is selected when the
// selection resolves to its file, or to a directory that contains it.
//
// The verdict is about the **branch**, so the population is the plan files git has in its index
// A plan file that is only in the working tree -- an agent's scratch plan, written to try a
// case out and deleted again -- is not one of the branch's plans, and the live tree is shared with
// whoever is working in it: two gates of another task went red on this check, naming an untracked
// draft that had nothing to do with the branch under test, and passed again once the draft was
// removed. Such a file is named as a note instead, so the hole is still visible to the agent that
// wrote it, and the same file committed makes this check red for real -- which is the gate that
// matters, because nothing reaches develop uncommitted. The walk itself stays over the directory
// (a plan file's absence from git is a fact about git, not about the runner), and keeps its
// own untracked files on purpose: a new class that is not committed yet must still be caught.
const SELFTEST_PLANS_ROOT = path.join(repoRoot, 'test', 'plans')
function walkPlanFiles(dir, out = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walkPlanFiles(full, out)
        else if (entry.name.endsWith('.plan.toml')) out.push(full)
    }
    return out
}
const relFromRepo = (candidate) => path.relative(repoRoot, candidate).split(path.sep).join('/')
const trackedPlanFiles = new Set(
    execFileSync('git', ['ls-files', '-z', '--cached', '--', 'test/plans'], { cwd: repoRoot, encoding: 'utf8' })
        .split('\0')
        .filter(Boolean)
)
// The split is only meaningful while git's index actually holds plan files: an index that listed
// none would turn every plan below into an untracked note and this check would never fire again --
// a guard that cannot fail is not a guard.
if (trackedPlanFiles.size === 0) {
    problems.push(
        'plan-selection: git lists no plan file in its index under test/plans, so the reachability check below examined nothing'
    )
}
function planCasePaths(planFile) {
    const text = fs.readFileSync(planFile, 'utf8')
    const cases = []
    for (const match of text.matchAll(/^[ \t]*case[ \t]*=[ \t]*"([^"]*)"/gm)) {
        // `${case}` and the other variables are the runner's, not a path in this tree.
        if (match[1].includes('${')) continue
        cases.push(path.resolve(path.dirname(planFile), match[1].replace(/\\/g, '/')))
    }
    return cases
}
function selectionSelects(selection, planFile) {
    if (!selection) return false
    for (const target of resolvedSelection(selection)) {
        const stat = fs.statSync(target, { throwIfNoEntry: false })
        if (!stat) continue
        if (stat.isFile()) {
            if (path.resolve(target) === planFile) return true
            continue
        }
        const inside = path.relative(target, planFile)
        if (inside && !inside.startsWith('..') && !path.isAbsolute(inside)) return true
    }
    return false
}
const selectionByPath = new Map()
function selectionForPath(candidate) {
    if (!selectionByPath.has(candidate)) selectionByPath.set(candidate, plansForChanges([candidate]))
    return selectionByPath.get(candidate)
}
// The plans an ordinary change must not run are not holes when no case path selects them: the
// policy names them on purpose. The exemptions are derived from the selection file and the plan
// text, so a new plan of one of these classes is covered without a list of plans here.
const selfRuleForHoles = (selectionDoc.rules || []).find((rule) => rule.self === true)
const selfExcepted = ((selfRuleForHoles && selfRuleForHoles.except) || [])
    .map((entry) => String(entry).replace(/\\/g, '/'))
function planExemption(planFile, planText) {
    const rel = relFromRepo(planFile)
    if (rel.startsWith('test/plans/perf/')) {
        return 'the perf layer is manual: a change there must not select a perf plan'
    }
    if (selfExcepted.some((entry) => rel === entry || rel.startsWith(entry))) {
        return 'the test/plans self rule deliberately excludes it (GC stress, progen)'
    }
    if (planCasePaths(planFile).length === 0 && /^\[\[sweeps\]\]/m.test(planText)) {
        return 'it has no cases of its own: it sweeps the cases of other plans, and only its plan file selects it'
    }
    return null
}
const allPlanFiles = walkPlanFiles(SELFTEST_PLANS_ROOT)
const unreachablePlans = []
const scratchPlans = []
for (const planFile of allPlanFiles) {
    const planText = fs.readFileSync(planFile, 'utf8')
    if (planExemption(planFile, planText)) continue
    const casePaths = planCasePaths(planFile)
    const candidates = []
    for (const casePath of casePaths) {
        candidates.push(relFromRepo(casePath))
        candidates.push(`${relFromRepo(path.dirname(casePath))}/`)
    }
    const entry = candidates.length === 0
        ? `${relFromRepo(planFile)} (names no case)`
        : candidates.some((candidate) => selectionSelects(selectionForPath(candidate), planFile))
            ? null
            : `${relFromRepo(planFile)} (its cases are under ${relFromRepo(path.dirname(casePaths[0]))}/)`
    if (entry === null) continue
    if (trackedPlanFiles.has(relFromRepo(planFile))) unreachablePlans.push(entry)
    else scratchPlans.push(entry)
}
if (unreachablePlans.length > 0) {
    problems.push(
        `plan-selection: ${unreachablePlans.length} plan file(s) no case path selects, so --changed can never run them: `
        + `${unreachablePlans.join('; ')}. Add a rule that names the plan for the directory its cases live in.`
    )
} else if (scratchPlans.length > 0) {
    // Not a problem: these files are in the working tree and not in git's index, so they are not
    // the branch's plans (see the block's comment). A scratch plan that no case path selects is
    // worth saying out loud to whoever left it there, and it is not worth a red run for everyone
    // else in the tree.
    console.log(
        `note: ${scratchPlans.length} untracked plan file(s) under test/plans/ no case path selects, so --changed `
        + `would never run them if they were committed: ${scratchPlans.join('; ')}. They are not in git's index, `
        + `so they are not the branch's plans and this check does not fail on them.`
    )
}

//  --- plans are filed by kind: regress/ mirrors feat/, ids carry the kind and are unique ------
problems.push(...planKindProblems(repoRoot).map((problem) => `plan-kinds: ${problem}`))

//  --- a plan target may omit its `.plan.toml` suffix ------------------------------------
// `node scripts/test.js test/plans/feat/exemplars` used to resolve to a directory that does not
// exist and exit ENOENT, although the plan file next to it does; two agents lost time on it in
// one day. A target that is neither a directory nor a file resolves to `<target>.plan.toml`, and
// a bare plan id keeps working. `--list` prints the resolved target without running the plan.
for (const target of ['test/plans/feat/exemplars', 'feat.exemplars']) {
    const listed = runTestCli([target, '--list'])
    if (listed.status !== 0 || !listed.output.includes('exemplars.plan.toml')) {
        problems.push(
            `target shorthand: '${target} --list' did not resolve to exemplars.plan.toml: ${listed.output.trim()}`
        )
    }
}
// The suffix-less target must also run: it is the plan file, read at the default layer, so the tier
// fixture's two fast entries (fast, default) run.
const shorthand = runTestCli([path.join(here, 'tier', 'tier')])
if (shorthand.status !== 0 || !shorthand.output.includes('[SUMMARY] total: 2, pass: 2, fail: 0')) {
    problems.push(`target shorthand: a plan target without its suffix did not run at the layer (${summaryLine(shorthand.output)})`)
}

//  --- a target that names a directory holding no plan refuses ------------------------------
// `test/plans/repo/docs_links` is the plan's fixture directory; the plan file is the sibling
// `docs_links.plan.toml`, so the suffix-less shorthand above does not apply (the directory
// exists). Naming it used to reach no plan, start nothing and explain that with the layer
// sentence -- "none of their entries is in this layer", which is an answer about plans that were
// reached. It now refuses, names the plan beside it, and prints no [SUMMARY] at all: a run that
// started nothing must not look finished.
const barren = runTestCli(['test/plans/repo/docs_links'])
if (barren.status !== 2) problems.push(`target that names no plan: exit ${barren.status}, expected 2`)
if (!/holds no \*\.plan\.toml/.test(barren.output) || !/docs_links\.plan\.toml/.test(barren.output)) {
    problems.push(`target that names no plan: the refusal did not name the plan file beside it: ${barren.output.trim()}`)
}
if (/\[SUMMARY\]/.test(barren.output)) problems.push('target that names no plan: a [SUMMARY] was printed for a run that started nothing')
// `--list` is the other entry point onto the same target and used to answer it differently: it
// printed the directory and exited 0, so "what would this run?" was answered with a path no plan
// is behind. Same exit code, same sentence -- the sentence is asserted equal, so a rewording in
// one of the two places cannot leave them describing the same mistake in two ways.
const barrenList = runTestCli(['test/plans/repo/docs_links', '--list'])
if (barrenList.status !== 2) problems.push(`--list on a target that names no plan: exit ${barrenList.status}, expected 2`)
const sentenceOf = (output) => (output.match(/^\[PLAN ERROR\].*$/m) || [''])[0].trim()
if (!sentenceOf(barrenList.output)) {
    problems.push(`--list on a target that names no plan: no [PLAN ERROR] line: ${barrenList.output.trim()}`)
} else if (sentenceOf(barrenList.output) !== sentenceOf(barren.output)) {
    problems.push(`--list and the run disagree about the same target: ${sentenceOf(barrenList.output)} vs ${sentenceOf(barren.output)}`)
}

// The base of --changed: CAMEL_TEST_BASE when set, else the merge base of HEAD and origin/integration,
// else origin/develop -- read in throwaway repositories, so the answer does not depend on this one.
const savedBase = process.env.CAMEL_TEST_BASE
delete process.env.CAMEL_TEST_BASE
process.env.CAMEL_TEST_BASE = 'origin/release'
if (changedBase() !== 'origin/release') {
    problems.push(`--changed: CAMEL_TEST_BASE did not override the base (${changedBase()})`)
}
if (savedBase === undefined) delete process.env.CAMEL_TEST_BASE
else process.env.CAMEL_TEST_BASE = savedBase
{
    const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'changed-base-'))
    const git = (...args) => execFileSync('git', ['-C', sandbox, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' }).trim()
    git('init', '--quiet', '-b', 'main')
    git('commit', '--quiet', '--allow-empty', '-m', 'shared')
    const shared = git('rev-parse', 'HEAD')
    git('update-ref', 'refs/remotes/origin/integration', shared)
    git('commit', '--quiet', '--allow-empty', '-m', 'develop trails')
    git('update-ref', 'refs/remotes/origin/develop', 'HEAD')
    git('commit', '--quiet', '--allow-empty', '-m', 'branch work')
    const none = {}
    const fromIntegration = resolveChangedBase({ cwd: sandbox, env: none })
    if (fromIntegration.ref !== shared || fromIntegration.hash !== shared) {
        problems.push(`--changed: the default base is ${fromIntegration.ref}, expected the merge base with origin/integration ${shared}`)
    }
    if (!describeChangedBase(fromIntegration).includes(shared)) problems.push('--changed: the first line does not name the base commit')
    const explicit = resolveChangedBase({ cwd: sandbox, env: { CAMEL_TEST_BASE: 'origin/develop' } })
    if (explicit.ref !== 'origin/develop' || explicit.how !== 'CAMEL_TEST_BASE') {
        problems.push(`--changed: CAMEL_TEST_BASE did not win over origin/integration (${explicit.ref})`)
    }
    git('update-ref', '-d', 'refs/remotes/origin/integration')
    const fallback = resolveChangedBase({ cwd: sandbox, env: none })
    if (fallback.ref !== 'origin/develop') problems.push(`--changed: without origin/integration the base is ${fallback.ref}, expected origin/develop`)
    fs.rmSync(sandbox, { recursive: true, force: true })
}

// A base that resolves to nothing selects nothing: the run exits non-zero before any plan starts, and
// names how to fix it, instead of becoming the whole layer.
{
    const unresolved = runTestCli(['--changed'], { CAMEL_TEST_BASE: 'origin/no-such-base' })
    if (unresolved.status === 0 || unresolved.status === null) {
        problems.push(`--changed with a base that does not resolve: exit ${unresolved.status}, expected non-zero`)
    }
    if (!/does not resolve to a commit/.test(unresolved.output)) {
        problems.push('--changed with a base that does not resolve: the refusal does not say the base does not resolve')
    }
    if (/\[tier\]|\[SUMMARY\]|plan file\(s\), .* started/.test(unresolved.output)) {
        problems.push('--changed with a base that does not resolve: a layer started')
    }
}

//  --- a measured empty selection starts nothing, and says the count --------------------------
// `--changed` with nothing to narrow by used to hand an empty target list to `run-tests.mjs`, whose
// `loadPlans` reads "no target" as the whole plan tree: the run was the whole fast layer. So 0
// changed files started 336 plan files and printed a `[SUMMARY]` with no failure -- the same three
// numbers a correct selection of one plan prints, and the same exit code. The fallback is gone
// (nothing is selected, so nothing starts), and the count is a line of its own: "changed: 0
// target(s)" is the only thing that tells a zero from a layer in a log, and a selection that really
// did select plans must not print it, or the line would mean nothing.
const changedScratch = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-changed-'))
const fallbackLine = (output) =>
    (output.match(/^\[WARN\] --changed:.*falling back to the whole fast layer \(\d+ plan file\(s\).*$/m) || [
        '',
    ])[0]
const emptyChangedList = path.join(changedScratch, 'empty.txt')
fs.writeFileSync(emptyChangedList, '')
const emptySelection = runTestCli(['--changed', '--changed-files', emptyChangedList, '--list'])
if (emptySelection.status !== 0) {
    problems.push(`--changed on an empty list: exit ${emptySelection.status}, expected 0`)
}
if (!/^\[INFO\] changed: 0 target\(s\)/m.test(emptySelection.output)) {
    problems.push(
        `--changed on an empty list did not print 'changed: 0 target(s)': ${emptySelection.output.trim()}`
    )
}
if (fallbackLine(emptySelection.output)) {
    problems.push(
        `--changed on an empty list still widens to the layer: ${emptySelection.output.trim()}`
    )
}
if (/\(the whole fast layer: smoke \+ feat\)/.test(emptySelection.output)) {
    problems.push(
        `--changed on an empty list says the layer is what it runs: ${emptySelection.output.trim()}`
    )
}
// The run path, not only the listing: a zero has to reach the runner as a zero, or the widest
// reading of `--changed` is the one nobody checked.
//
// The code a zero-row run exits with is 2, not 0 and not 1. 0 is what a green run prints, and a
// zero-row `[SUMMARY]` is the same three numbers a green one prints, so 0 would make "nothing ran"
// indistinguishable from "nothing failed" -- the whole reason this file exists. 1 would blame a
// test that never started. 2 is the code this tree already gives "not measured" (a missing install,
// an unreadable selection). Pinned here because it is one character of behaviour that no reading
// above can see: measured before this was written, `--selection-empty` exited 0.
const emptyRun = runRunner(['--selection-empty'])
if (emptyRun.status !== 2) {
    problems.push(`--selection-empty: exit ${emptyRun.status}, expected 2 (nothing started = not measured)`)
}
if (!/nothing was started, so nothing was measured: exit 2/.test(emptyRun.output)) {
    problems.push(`--selection-empty did not say why its exit code is 2: ${summaryLine(emptyRun.output)}`)
}
if (!/discovered plans: 0/.test(emptyRun.output)) {
    problems.push(`--selection-empty widened to the plan tree: ${summaryLine(emptyRun.output)}`)
}
if (!/\[SUMMARY\].*total: 0, pass: 0, fail: 0/.test(emptyRun.output)) {
    problems.push(`--selection-empty: ${summaryLine(emptyRun.output)}`)
}
const matchedChangedList = path.join(changedScratch, 'matched.txt')
fs.writeFileSync(matchedChangedList, 'test/cases/compile/enum/shapes.cml\n')
const matchedSelection = runTestCli(['--changed', '--changed-files', matchedChangedList, '--list'])
// Two plans. The quantity is not incidental: a rule-matching
// file selects the plan that mirrors its directory AND the plans the rule adds beside it, and since
// the `test/cases/` rule carries `"also": ["feat/parse/frontend.plan.toml"]` (test/plan-selection.json;
// the reason is in that rule's own comment: the frontend plan hashes every `.cml` of the repository,
// so a case that lands without its record is a file that changed with nothing reading it). `select 1
// plan(s)` is the count of a tree without `also`. A count alone is a thin reading, so both plan files
// are asserted by name beside it: a rule that dropped `also` reads 1 and goes red here. The paths
// are compared after a backslash is read as a slash: the runner prints the resolved targets as
// `path.resolve` writes them, so on Windows they arrive with backslashes.
const matchedText = matchedSelection.output.replace(/\\/g, '/')
if (!/select 2 plan\(s\)/.test(matchedText)) {
    problems.push(
        `--changed on a rule-matching file did not select the plan it mirrors and the plan the rule `
        + `adds beside it: ${matchedSelection.output.trim()}`
    )
}
for (const plan of ['test/plans/feat/compile/enum.plan.toml', 'test/plans/feat/parse/frontend.plan.toml']) {
    if (!matchedText.includes(plan)) {
        problems.push(
            `--changed on a rule-matching file did not name ${plan}: ${matchedSelection.output.trim()}`
        )
    }
}
if (/^\[INFO\] changed: 0 target\(s\)/m.test(matchedSelection.output)) {
    problems.push(
        `--changed printed the zero-target line for a selection that selected plans: ${matchedSelection.output.trim()}`
    )
}
if (fallbackLine(matchedSelection.output)) {
    problems.push(
        `--changed printed the fallback sentence for a selection that selected plans: ${matchedSelection.output.trim()}`
    )
}
fs.rmSync(changedScratch, { recursive: true, force: true })

// --- a benchmark whose timed pass fails --------------------------------------------------------
// gives the `--timeit` failure payload no `mean_ms`; before the runner learnt to read it, the
// payload crashed the runner while it formatted the metric. The test must fail, with the
// diagnostic, and the summary must still be printed.
const benchPlan = path.join(here, 'benchmark_failure.plan.toml')
const bench = failures
// This plan's own lines. The four fixtures of the run refuse eight plans between them, and those
// refusals are printed as runner errors too -- so "the runner did not crash on the payload" is a
// claim about this plan's section, and stays one.
const benchSection = planSection(bench.output, 'selftest.benchmark_failure')
if (/runner error/.test(benchSection)) problems.push('benchmark failure: a runner error was reported')
if (!/\[FAIL\] failing_pass/.test(benchSection)) {
    problems.push(`benchmark failure: the test was not reported as failing:\n${benchSection}`)
}
if (!/the timed pass failed/.test(benchSection)) {
    problems.push('benchmark failure: the payload failure reason is missing')
}
if (!/RuntimeDiag::DivisionByZero/.test(benchSection)) {
    problems.push('benchmark failure: the diagnostic of the failed iteration is missing')
}

// --- the claims taken at a width of their own: two runs -----------------------------------------
// Three fixtures need `--jobs 1`. The serial comparison of the parallel fixture needs it as its
// subject: the same plan at one job must print the same lines in the same order. The card a GPU
// test is given needs it because each of its two readings is one test. The gate split is not about
// the width at all -- it pins the build clock the remote helper exports and the arithmetic that
// adds it to the test's own -- but it needs a run that starts a test, and one run is as good as
// another for it. So the three share two runs, split by the environment each was going to set
// anyway: the one with a build clock and an idle host, and the one with neither.
//
// The gate's wall time is build + test, and the next person has to be able to see a regression in
// it. Without the variable the runner built nothing in this invocation, and says so (0.0), which is
// also the -NoBuild path's value.
const devicePlan = path.join(here, 'free-device', 'device.plan.toml')
const idleListing = [
    '0, GPU-00000000-0000-0000-0000-000000000001, 24000, 24576, NVIDIA GeForce RTX 3090',
    '1, GPU-00000000-0000-0000-0000-000000000002, 3000, 24576, NVIDIA GeForce RTX 3090',
    '2, GPU-00000000-0000-0000-0000-000000000003, 22000, 24576, NVIDIA GeForce RTX 3090',
    '3, GPU-00000000-0000-0000-0000-000000000004, 23000, 24576, NVIDIA GeForce RTX 3090',
].join('\n')
// Cards 1 and 2 both have room while another tenant is using them; card 1 has the most left.
const busyListing = [
    '0, GPU-00000000-0000-0000-0000-000000000001, 24000, 24576, NVIDIA GeForce RTX 3090',
    '1, GPU-00000000-0000-0000-0000-000000000002, 23000, 24576, NVIDIA GeForce RTX 3090',
    '2, GPU-00000000-0000-0000-0000-000000000003, 22529, 24576, NVIDIA GeForce RTX 3090',
].join('\n')
const serialSamePlan = runRunner([parallelPlan, devicePlan, '--jobs', '1'], {
    CAMEL_GATE_BUILD_SECONDS: '12.5',
    CAMEL_TEST_GPU_CARDS: idleListing,
})
const splitNoBuild = runRunner([tierPlan, devicePlan, '--jobs', '1'], {
    CAMEL_GATE_BUILD_SECONDS: '',
    CAMEL_TEST_GPU_CARDS: busyListing,
})
// The same plan as the parallel run above, one job at a time: the lines, in order, must be the
// parallel run's. Filtered to `parallel.`, because the run also starts the card fixture.
if (serialSamePlan.status !== 0) problems.push(`serial run of parallel.plan: exit ${serialSamePlan.status}`)
// Six of the parallel fixture and two of the card fixture, all of them run: the same arithmetic the
// two separate runs used to print as `6` and `2`, over the union of what this run selected.
if (!/\[SUMMARY\] total: 8, pass: 8, fail: 0\b/.test(serialSamePlan.output)) {
    problems.push(`run at --jobs 1: unexpected summary (${summaryLine(serialSamePlan.output)})`)
}
if (/\[SKIP\]/.test(serialSamePlan.output)) {
    problems.push(`run at --jobs 1: a skip on an idle host, where both card entries must run:\n${serialSamePlan.output}`)
}
const serialOrder = statusLinesMatching(serialSamePlan.output, 'parallel.')
if (parallelOrder.join('\n') !== serialOrder.join('\n')) {
    problems.push(
        `parallel output order differs from serial:\n  parallel: ${parallelOrder.join(', ')}\n  serial:   ${serialOrder.join(', ')}`
    )
}
const splitMatch = serialSamePlan.output.match(/^\[SPLIT\] build ([\d.]+) s, test ([\d.]+) s, total ([\d.]+) s$/m)
if (!splitMatch) {
    problems.push(`gate split: the runner printed no [SPLIT] line:\n${serialSamePlan.output}`)
} else {
    const [build, test, total] = splitMatch.slice(1).map(Number)
    if (build !== 12.5) problems.push(`gate split: build ${build}, expected 12.5 (CAMEL_GATE_BUILD_SECONDS)`)
    if (Math.abs(total - (build + test)) > 0.05) {
        problems.push(`gate split: total ${total} is not build ${build} + test ${test}`)
    }
}
if (!/^\[SPLIT\] build 0\.0 s, test [\d.]+ s, total [\d.]+ s$/m.test(splitNoBuild.output)) {
    problems.push(`gate split: a run that built nothing did not print build 0.0 s:\n${splitNoBuild.output}`)
}

// --- CUDA visibility ---------------------------------------------------------------------------
// A CPU-only Python program that imports a CUDA-aware library reaches a card without naming one
// (`torch.optim.Adam(...).step()` retains every card's primary context), so it dies with
// `CUDA_ERROR_UNKNOWN` while another tenant holds a card: the same test is green or red by what
// the rest of the host is running. The runner therefore hides the machine's devices from every
// Python child that did not declare `cuda_devices = true` (docs/test-plans.md, "CUDA visibility").
//
// `cuda-visibility/visibility.plan.toml` pins what that means, test by test: the untouched node
// reference, the hidden Python default, the `skip_unless` precondition that gets the same value
// (a skip there would lose a test silently), the declared opt-in that must see exactly what the
// node child saw, and a test whose own `envs` win. `cuda-visibility/unpinned/` is the plan the
// guard must refuse, and the guard must pass on this tree with a pinned population: a guard that
// examined nothing would otherwise pass by finding nothing.
const visibilityPlan = path.join(here, 'cuda-visibility', 'visibility.plan.toml')
const visibility = green
for (const name of ['reference.node', 'hidden.python', 'hidden.precondition', 'declared.python', 'pinned.python']) {
    if (!new RegExp(`^\\[PASS\\] ${name.replace('.', '\\.')}\\b`, 'm').test(visibility.output)) {
        problems.push(`cuda visibility: '${name}' did not pass (${summaryLine(visibility.output)})`)
    }
}
// Its five entries are the run's five `reference|hidden|declared|pinned` entries, and none of them
// may be skipped: a skip would lose the reading the plan was written for. Read by name, because a
// `[SKIP]` anywhere in a run of eight fixtures is some other fixture's business.
const visibilityLines = statusLines(visibility.output).filter((line) =>
    /^(PASS|FAIL|XFAIL|SKIP) (reference|hidden|declared|pinned)\./.test(line)
)
if (visibilityLines.length !== 5 || visibilityLines.some((line) => !line.startsWith('PASS'))) {
    problems.push(
        `cuda visibility: the hidden default, its precondition, the opt-in and a test's own value ` +
            `were not all exercised: ${visibilityLines.join(', ')}`
    )
}
const treeAudit = cudaVisibilityAudit(repoRoot)
for (const problem of treeAudit.problems) problems.push(`cuda visibility: ${problem}`)
const unpinnedAudit = cudaVisibilityAudit(path.join(here, 'cuda-visibility', 'unpinned'), false)
const unpinnedProblems = unpinnedAudit.problems.join('\n')
for (const [name, reason] of [
    ['unpinned.harness', 'reaches Python outside'],
    ['unpinned.names_a_card', 'sets CUDA_VISIBLE_DEVICES=0'],
]) {
    if (!unpinnedProblems.includes(name) || !unpinnedProblems.includes(reason)) {
        problems.push(
            `cuda visibility: the guard did not refuse '${name}' for '${reason}':\n` +
                `${unpinnedProblems || '<it found no problem at all>'}`
        )
    }
}
if (unpinnedAudit.problems.length !== 2) {
    problems.push(
        `cuda visibility: the deliberately unpinned fixture has ${unpinnedAudit.problems.length} ` +
            `problem(s), expected 2, so the guard is refusing something else as well or missing one:\n${unpinnedProblems}`
    )
}

// --- the card a GPU test is given ---------------------------------------------------------------
// A GPU test that names no card used to get device 0, and on a host others share that card is
// often full: the run then died with "CUDA device 0 has no free memory for a context", which read
// as a defect in the code under test. `cuda_free_device = true` makes the choice the runner's
// (docs/test-plans.md, "A card that is not device 0"): the card with the most remaining memory
// among those with at least 2 GiB free. Another tenant may be using a card and it is still chosen
// when it has the most room; the reason carries memory figures and no process details.
//
// The busy answer must be a SKIP that names every card, never a pass and never a fail: a skip is
// what this host state is, and a red would be blamed on the code.
//
// The two listings were spent on the two runs above, one each: the idle listing on the run taken at
// `--jobs 1` with a build clock, the busy one on the run with neither. Their entries are their own
// names (`free_card`, `names_its_own_card`), so a summary of the run cannot stand in for them and
// is not asked to.
const idle = serialSamePlan
if (!/^\[PASS\] free_card\b/m.test(idle.output)) {
    problems.push(
        `free device: the test was not given the card with the most remaining memory of the ` +
            `listing, so its exact stdout assertion failed:\n${idle.output}`
    )
}
if (!/^\[PASS\] names_its_own_card\b/m.test(idle.output)) {
    problems.push('free device: a test that named its own card was not run on an idle host')
}

const busy = splitNoBuild
// The other run's own arithmetic: two entries of the tier fixture and two of the card fixture, one
// of the two skipped. A host with no card with enough free memory must not fail the run, and the
// skip must be exactly one -- which is what `skip: 1` counts, and what the two named reads below
// pin to the right entry.
if (busy.status !== 0) {
    problems.push(`free device: a host with no card with enough room failed the run (exit ${busy.status})`)
}
if (!/\[SUMMARY\] total: 4, pass: 3, fail: 0, skip: 1\b/.test(busy.output)) {
    problems.push(`free device: unexpected summary (${summaryLine(busy.output)})`)
}
if (!/^\[SKIP\] free_card\b/m.test(busy.output) || /^\[FAIL\] free_card\b/m.test(busy.output)) {
    problems.push(`free device: no card with enough room did not skip the test by name:\n${busy.output}`)
}
for (const text of [
    'no CUDA device has at least 2048 MiB free',
    'card 0 24000/24576 MiB (576 MiB free)',
    'card 1 23000/24576 MiB (1576 MiB free)',
    'card 2 22529/24576 MiB (2047 MiB free)',
]) {
    if (!busy.output.includes(text)) problems.push(`free device: the skip reason lacks: ${text}`)
}
// The reason names memory figures and no process details: a plan log is copied around, and who
// else is using a card is not this runner's to publish. The old fixture also fed fake process
// listings, which the new choice must not ask for at all.
for (const text of [
    'Occupying processes',
    'tenant',
    'train_ce.py',
    'pid 4242',
    'pid 5150',
    '/home/tenant',
]) {
    if (busy.output.includes(text)) problems.push(`free device: the skip reason still carries: ${text}`)
}
if (serialSamePlan.output.includes('Occupying processes')) {
    problems.push('free device: an idle host asked for occupying processes')
}
cost.children += 1
const selection = spawnSync(process.execPath, [path.join(here, 'free-device', 'selection.mjs')], {
    encoding: 'utf8',
    cwd: repoRoot,
})
if (selection.status !== 0 || !/free-device selection self-test: \d+ passed, 0 failed/.test(selection.stdout)) {
    problems.push(`free device: the selection self-test failed:\n${selection.stdout}\n${selection.stderr}`)
}
// A test that writes the variable itself is neither given a card nor skipped for want of one: the
// skip is the selection's, and it does not reach past a test that made its own decision.
if (!/^\[PASS\] names_its_own_card\b/m.test(busy.output)) {
    problems.push('free device: a test that named its own card was skipped or failed')
}
// The counts the run's own summary carried: two entries on the idle host, both run; two on the busy
// one, one run and one skipped. Read as the two names' lines rather than as a total, because both
// runs now carry other fixtures too -- and a `[SKIP]` that reached any other entry of either run
// was never one of these two fixtures' claims and would have made this line red in the old shape.
if (statusLines(busy.output).filter((line) => line.startsWith('SKIP ') && !line.startsWith('SKIP free_card')).length > 0) {
    problems.push(`free device: a skip reached an entry of another fixture:\n${busy.output}`)
}

// --- a case its own bound took gets one more attempt -------------------------------------------
// Two fixture plans, each its own run, because the claims are about one run's line order and one
// run's summary. The first is green: `timeout.normal` is printed where it ran, and
// `timeout.then_passes` runs past its 2000 ms bound while the doubled bound lets the second attempt
// finish (3000 ms). The second plan holds the one case that runs past both bounds -- a red by
// design, kept in a plan of its own so that the red belongs to a run this file starts and judges,
// never to a run a layer reads as its own.
//
// What the green one proves is not "the case is green": it is that the runner ran the case again,
// judged it by its own assertions, and said on the line that the green came second.
const rerunRun = runRunner([path.join(here, 'timeout', 'rerun.plan.toml')])
const rerunLines = statusLines(rerunRun.output)
const rerunOrder = ['PASS timeout.normal', 'PASS timeout.then_passes', 'PASS timeout.compared', 'PASS timeout.compared_timed_out']
if (rerunLines.join(' | ') !== rerunOrder.join(' | ')) {
    problems.push(`re-run: the verdicts or their order moved (${rerunLines.join(', ') || 'none'})`)
}
// The counts: a case is counted once (`total` 4), and a second attempt is its own count
// (`re-run` 3, `re-run passed` 3: the two timed-out cases and the one compared with the first), never a second case and never a second pass.
if (!rerunRun.output.includes('[SUMMARY] total: 4, pass: 4, fail: 0, re-run: 3, re-run passed: 3')) {
    problems.push(`re-run: unexpected summary (${summaryLine(rerunRun.output)})`)
}
if (rerunRun.status !== 0) {
    problems.push(`re-run: a run whose re-run passed did not exit green (exit ${rerunRun.status})`)
}
// The line, as text: it says the green was not green first time, and gives the second attempt's
// duration and the load it was taken under -- the duration is that attempt's own wall, and the load
// is what lets a reader tell "it fitted" from "the host was quiet by luck".
const passedRerun = rerunRun.output.split('\n').find((line) => line.startsWith('[PASS] timeout.then_passes'))
if (!/^\[PASS\] timeout\.then_passes .*timed out on the first pass, passed in \d+\.\d+ s on re-run \(load /.test(passedRerun || '')) {
    problems.push(`re-run: the pass line does not say how it passed (${passedRerun || 'missing'})`)
}
// `[SUMMARY]` closes the case lines: nothing that counts as a verdict may come after it, or a
// reader counting case lines would read one case as two.
const summaryAt = rerunRun.output.indexOf('[SUMMARY]')
if (summaryAt < 0) problems.push('re-run: no [SUMMARY] in the run')
else if (/^\[(PASS|FAIL|XFAIL|SKIP)\] /m.test(rerunRun.output.slice(summaryAt))) {
    problems.push('re-run: a case line follows [SUMMARY]')
}
// The run that ends red: same mechanism, both attempts past the bound. It is asserted here rather
// than left as a red for a layer to find -- `fail: 1` with `re-run passed: 0`, and one line that
// says both attempts timed out instead of one that reports a green nobody earned.
const twiceRun = runRunner([path.join(here, 'timeout', 'rerun_twice.plan.toml')])
const twiceLines = statusLines(twiceRun.output)
if (twiceLines.join(' | ') !== 'FAIL timeout.twice | FAIL timeout.compared_twice') {
    problems.push(`re-run: the twice case's verdict moved (${twiceLines.join(', ') || 'none'})`)
}
if (
    !twiceRun.output.includes(
        '[SUMMARY] total: 2, pass: 0, fail: 2, timed out: 1 (of 1 first-pass timeouts), re-run: 2, re-run passed: 0'
    )
) {
    problems.push(`re-run: unexpected summary for the twice case (${summaryLine(twiceRun.output)})`)
}
if (twiceRun.status !== 1) {
    problems.push(`re-run: a case that timed out at both bounds did not fail the run (exit ${twiceRun.status})`)
}
const failedRerun = twiceRun.output.split('\n').find((line) => line.startsWith('[FAIL] timeout.twice'))
if (!/timed out on the first pass and again on re-run \(load /.test(failedRerun || '')) {
    problems.push(`re-run: the failed line does not say both attempts timed out (${failedRerun || 'missing'})`)
}
// The record keeps both attempts: the first attempt's `meta.json` under `rerun/first/` is the
// timeout, the second attempt's under `rerun/second/` names the attempt it follows and the load,
// and the second bound is exactly twice the first. Read from the files, not from the console.
const resultsRoot = process.env.CAMEL_TEST_RESULTS_ROOT
    ? path.resolve(process.env.CAMEL_TEST_RESULTS_ROOT)
    : path.join(repoRoot, 'test', 'results')
const logRoot = path.join(resultsRoot, 'log')
const runDirOf = (pid) => {
    if (!fs.existsSync(logRoot)) return undefined
    return fs.readdirSync(logRoot).filter((name) => name.endsWith(`_${pid}`)).sort().pop()
}
const rerunRunName = runDirOf(rerunRun.pid)
const twiceRunName = runDirOf(twiceRun.pid)
if (!rerunRunName || !twiceRunName) {
    problems.push(`re-run: no log directory for one of the runs (${logRoot})`)
} else {
    const metaOf = (runName, ...relative) =>
        JSON.parse(fs.readFileSync(path.join(logRoot, runName, ...relative, 'meta.json'), 'utf8'))
    const summaryOf = (runName) =>
        JSON.parse(fs.readFileSync(path.join(logRoot, runName, 'summary.json'), 'utf8')).summary
    try {
        const firstMeta = metaOf(rerunRunName, 'rerun', 'first', 'fail', 'selftest.timeout', 'timeout.then_passes')
        const secondMeta = metaOf(rerunRunName, 'rerun', 'second', 'pass', 'selftest.timeout', 'timeout.then_passes')
        if (firstMeta.status !== 'fail' || firstMeta.timed_out !== true) {
            problems.push('re-run: the first attempt of a re-run case is not recorded as a timeout')
        }
        if (secondMeta.status !== 'pass' || !secondMeta.rerun || secondMeta.rerun.first_pass?.timed_out !== true) {
            problems.push('re-run: the second attempt does not record the attempt it follows')
        }
        if (secondMeta.timeout_ms !== 2 * firstMeta.timeout_ms) {
            problems.push(
                `re-run: the second bound is ${secondMeta.timeout_ms} ms against the first's ${firstMeta.timeout_ms} ms`
            )
        }
        // A case that was not deferred leaves no `rerun/` entry: the log tree a reader knows is
        // unchanged for every case the run did not re-run.
        const ordinaryLog = path.join(logRoot, rerunRunName, 'rerun', 'first', 'pass', 'selftest.timeout', 'timeout.normal')
        if (fs.existsSync(ordinaryLog)) {
            problems.push('re-run: a case that did not time out was written under rerun/')
        }
        const twiceMeta = metaOf(twiceRunName, 'rerun', 'second', 'fail', 'selftest.timeout_twice', 'timeout.twice')
        if (twiceMeta.status !== 'fail' || twiceMeta.timed_out !== true) {
            problems.push('re-run: a case that timed out at both bounds is not recorded as one')
        }
        const rerunSummary = summaryOf(rerunRunName)
        if (rerunSummary.rerun !== 2 || rerunSummary.rerunPassed !== 2) {
            problems.push(
                `re-run: summary.json records ${rerunSummary.rerun} re-run(s), ${rerunSummary.rerunPassed} passed`
            )
        }
        const twiceSummary = summaryOf(twiceRunName)
        if (twiceSummary.rerun !== 2 || twiceSummary.rerunPassed !== 0) {
            problems.push(
                `re-run: the twice run's summary.json records ${twiceSummary.rerun} re-run(s), ${twiceSummary.rerunPassed} passed`
            )
        }
    } catch (error) {
        problems.push(`re-run: the run's records could not be read (${error.message})`)
    }
}

// The other half of a death by a signal: the summary says how many there were, and a toll is not a
// list. A reader that has to act on one of these cases by name -- the promotion re-runs them one at
// a time, so the load that killed them is not there -- needs the row to say which signal took which
// case, not to count the summary and go looking. The fixture dies two ways: one entry the signal
// ended and the run counted, one it ended and the run did not count because the entry passed.
const signalRunName = runDirOf(signal.pid)
if (!signalRunName) {
    problems.push(`signal row: no log directory for the signal run (${logRoot})`)
} else {
    try {
        const record = JSON.parse(fs.readFileSync(path.join(logRoot, signalRunName, 'summary.json'), 'utf8'))
        const timings = Array.isArray(record.test_timings) ? record.test_timings : []
        const rowOf = (name) => timings.find((row) => row.plan === 'selftest.signal' && row.test === name)
        // Two ledgers, one run: the count in the summary and the rows that name a signal are the
        // same reading or they are two records of two different runs. Only a failing row is counted
        // (`abrt` died of the same signal and is green), which is the rule the summary states.
        const diedRed = timings.filter((row) => row.status === 'fail' && row.signal).length
        if (diedRed !== (record.summary.crashed || 0)) {
            problems.push(
                `signal row: ${diedRed} failing row(s) name a signal, the summary counts ${record.summary.crashed || 0}`
            )
        }
        // Where this host reports a death at all, the name it reports is the one the row must carry
        // -- the entry the signal ended, green or red, and nothing guessed from the summary.
        if (!IS_WINDOWS) {
            for (const name of ['abrt', 'wrong_signal']) {
                const row = rowOf(name)
                if (!row || row.signal !== 'SIGABRT') {
                    problems.push(
                        `signal row: ${name}'s row says signal ${JSON.stringify(row ? row.signal : null)}, expected SIGABRT`
                    )
                }
            }
        }
    } catch (error) {
        problems.push(`signal row: the run's record could not be read (${error.message})`)
    }
}

// --- the summary's fields are the rows' own count ------------------------------------------------
// `[SUMMARY]` prints one number per verdict, and `test_timings[]` holds one row per case with the
// same verdict on it: two readings of one run, so each field must equal the number of rows that say
// it and the fields must add up to the rows. They did not. A case whose own output names a library
// that does not compile is re-filed from `fail` to `notrun` after its row was written, and a marked
// case whose `passes` ending has arrived is re-filed from `xfail` to `fail` the same way: the summary
// moved, the row did not, and a 4,136-case run read `fail: 88` with 89 rows saying `fail` while
// `total` still added up. The fixture has both re-filings plus an ordinary red, a
// timeout and a precondition's skip, and the transcript is read the same way -- it is the copy a
// person reads, and it must agree with the record a machine reads.
const tallyRun = runRunner([path.join(here, 'tally', 'tally.plan.toml')], {
    CAMEL_RUNNER_LIBRARY_REDS_FOR_SELFTEST: 'opt',
})
const tallyRunName = runDirOf(tallyRun.pid)
if (!tallyRunName) {
    problems.push(`tally: no log directory for the tally run (${logRoot})`)
} else {
    try {
        const record = JSON.parse(fs.readFileSync(path.join(logRoot, tallyRunName, 'summary.json'), 'utf8'))
        const timings = Array.isArray(record.test_timings) ? record.test_timings : []
        const summary = record.summary || {}
        const fields = ['pass', 'fail', 'skip', 'xfail', 'capped', 'notcomparable', 'notrun']
        for (const field of fields) {
            const rows = timings.filter((row) => row.status === field).length
            const said = summary[field] || 0
            if (rows !== said) {
                problems.push(`tally: ${rows} row(s) in test_timings say '${field}', the summary counts ${said}`)
            }
        }
        const rowsTotal = timings.length
        const fieldsTotal = fields.reduce((sum, field) => sum + (summary[field] || 0), 0)
        if (rowsTotal !== fieldsTotal) {
            problems.push(
                `tally: test_timings holds ${rowsTotal} row(s), the summary's fields add to ${fieldsTotal}`
            )
        }
        // The same verdicts as the line printed them. `[NOTRUN]` and `[XFAIL]`/`[FAIL]` are where the
        // two re-filings show on a person's copy: the `notrun` case's line is printed after the
        // re-filing (it is printed where the case is filed), while the mark whose ending arrived
        // printed `[XFAIL]` when it settled and is told about on a `[KNOWN]` line after the run --
        // the transcript is a record of lines already written, and the runner does not edit it.
        const tags = {
            PASS: 'pass',
            FAIL: 'fail',
            SKIP: 'skip',
            XFAIL: 'xfail',
            CAPPED: 'capped',
            NOTCOMPARABLE: 'notcomparable',
            NOTRUN: 'notrun',
        }
        const converted = 'tally.known_ended'
        for (const [tag, field] of Object.entries(tags)) {
            const printed = (tallyRun.output.match(new RegExp(`^\\[${tag}\\] `, 'gm')) || []).length
            let expected = summary[field] || 0
            // The mark whose ending arrived printed `[XFAIL]` when it settled and is counted as a
            // `fail` now, so the transcript says one `xfail` too many and one `fail` too few -- the
            // runner does not edit a line it has already written. Both halves are spelled out here
            // rather than dropped, so the exception is asserted instead of skipped.
            if (field === 'xfail') expected += 1
            if (field === 'fail') expected -= 1
            if (printed !== expected) {
                problems.push(
                    `tally: ${printed} [${tag}] line(s) in the transcript, expected ${expected}`
                )
            }
        }
        // The one announcement that is not a case line: the mark whose ending arrived is told about
        // there -- by the condition it waits on, not by its name -- and its row says `fail`, the
        // ledger the run is audited by.
        const announced = tallyRun.output
            .split('\n')
            .filter((line) => line.startsWith('[KNOWN] '))
            .some((line) => line.includes(`known failure has ended: this entry waits on \`${'tally.pass'}\``))
        if (!announced) {
            problems.push(
                `tally: no [KNOWN] line says the mark whose ending arrived on tally.pass has ended (${summaryLine(tallyRun.output)})`
            )
        }
        const convertedRow = timings.find((row) => row.test === converted)
        if (!convertedRow || convertedRow.status !== 'fail' || convertedRow.red !== true) {
            problems.push(
                `tally: ${converted}'s row says ${convertedRow ? `${convertedRow.status} (red ${convertedRow.red})` : 'no row'}, expected fail and red`
            )
        }
        // A refusal names a library, and only a library the preflight read as red files the case under
        // `not run`: `opt` is named red for this run, so its case is `notrun` and not red, while the
        // case naming its own library (`fold_constants`) is a failure that stays red with its reason.
        const refused = timings.find((row) => row.test === 'tally.notrun')
        if (!refused || refused.status !== 'notrun' || refused.red !== false || refused.red_reason !== null) {
            problems.push(
                `tally: tally.notrun's row says ${refused ? `${refused.status} (red ${refused.red}, reason ${refused.red_reason})` : 'no row'}, expected notrun, not red, no reason`
            )
        }
        const own = timings.find((row) => row.test === 'tally.own_library')
        if (!own || own.status !== 'fail' || own.red !== true || typeof own.red_reason !== 'string') {
            problems.push(
                `tally: tally.own_library's row says ${own ? `${own.status} (red ${own.red}, reason ${own.red_reason})` : 'no row'}, expected fail, red, with a reason`
            )
        }
        if (timings.some((row) => row.status === 'notrun' && row.red !== false)) {
            problems.push('tally: a `notrun` row is red')
        }
        if ((summary.notrun || 0) !== 1) {
            problems.push(`tally: the summary counts ${summary.notrun || 0} not run, expected 1 (tally.notrun)`)
        }
    } catch (error) {
        problems.push(`tally: the run's records could not be read (${error.message})`)
    }
}

// The same refusal with no library read as red: the case is a failure, counted under `fail`, and the
// run exits non-zero on it. Nothing else in the run is red, so the exit code is the case's own.
const ownLibraryRun = runRunner([path.join(here, 'tally', 'own_library.plan.toml')])
const ownLibraryName = runDirOf(ownLibraryRun.pid)
if (ownLibraryRun.status === 0) {
    problems.push('tally: a case naming a library the preflight did not read as red exited 0')
}
if (!ownLibraryName) {
    problems.push(`tally: no log directory for the own-library run (${logRoot})`)
} else {
    try {
        const record = JSON.parse(fs.readFileSync(path.join(logRoot, ownLibraryName, 'summary.json'), 'utf8'))
        const summary = record.summary || {}
        if ((summary.fail || 0) !== 1 || (summary.notrun || 0) !== 0) {
            problems.push(
                `tally: the own-library run counts fail ${summary.fail || 0} and not run ${summary.notrun || 0}, expected 1 and 0`
            )
        }
    } catch (error) {
        problems.push(`tally: the own-library run's record could not be read (${error.message})`)
    }
}

// A reading, printed and used by nothing: how many child runs it took, what width this file put
// them at, and what the run cost in wall time on this host. `timeout_ms` is untouched -- that is
// what makes this line safe to add, and why it is a reading rather than a decision.
//
// Printed before the verdict, and on a failing run too. The run that most needs to know the width
// its numbers were taken at is the one that went red, and a check that only speaks when it is green
// is the shape this project keeps calling a fake reading: on the day the sweep fixture came back
// `pass: 0` the line was never printed, because the file exits with `problems` first.
//
// The CPU figure this line used to print is gone, and it is not coming back as `process.cpuUsage()`:
// that call charges this process only, and nearly all of the work here is in children, so it read
// close to 0 -- a number of the wrong kind, printed beside one of the right kind. The reading that
// decides is the runner's: every test, this file included, runs under `test/tools/child-cpu.mjs`,
// which reaps exactly one command and reports the CPU the kernel charged it and every process it
// waited for, this file's children and their children among them. See the measurements in
// test/plans/feat/consistency/runner.plan.toml.
//
// Reading the children from here instead would mean running each one through child-cpu.mjs, and that
// wrapper is a Node process of its own: ~40 ms of CPU apiece over the 22 child runs below, added to
// the very figure it measures -- seconds against a bound (13.0 s of work plus a 0.5 s band) that this
// file's own runs are judged by. A measurement that moves the thing it measures is worse than the
// number it replaces, so the reading stays where the runner makes it.
const spentWall = Number(process.hrtime.bigint() - cost.wallStart) / 1e9
// --- the margin: a reading, never a verdict ------------------------------------------------------
// A case's own CPU time against its `timeout_ms` is recorded and not judged (`timeoutMarginVerdict`
// in run-tests.mjs): this layer decides whether a program answered right, and a time bound is a
// performance reading, measured on the performance line. The fixture is a bound with no room -- eight
// workers of CPU work against a 1600 ms timeout -- so its own CPU time crosses the quarter-of-timeout
// line on any host that can read the figure. What is pinned here is what happens to a case that
// crosses it: it is green, its record still carries the reading, and the run's own output names it in
// the roster. The host figures are pinned for the reason the kill rule's are: the build host's own
// load (22-31) would otherwise decide what this check asserts on the day it runs.
const tightBound = runRunner([path.join(here, 'margin', 'tight.plan.toml'), '--jobs', '1'], {
    CAMEL_RUNNER_LOAD_FOR_SELFTEST: '3',
    CAMEL_RUNNER_NPROC_FOR_SELFTEST: '8',
})
// The claims below all rest on one premise: this host can read a process tree's CPU time. On a host
// with no `/proc/self/stat` the rule skips the reading by name (NO_CPU_TIME_SKIP) and there is
// nothing to record, so the claims are not judged rather than passed -- a host state said once, by
// name, and the run stays green. The two strings are the runner's own (NO_CPU_TIME_SKIP and the
// `[CPU]` reading's absent sentence), not a loose match on "CPU": a wider pattern would silence
// these checks on some later day when the runner printed something else with that word in it.
let unreadable = null
const noCpuReading = /this host reports no CPU time|this platform reports no per-process CPU time/.test(
    tightBound.output
)
if (noCpuReading) {
    console.log(
        '[SKIP] self-test: three claims about the timeout-margin reading are not judged on this host -- ' +
            'that a bound with no room (eight workers of CPU work against 1600 ms) is green and not red; ' +
            'that its record still carries cpu_ms, cpu_limit_ms and cpu_margin_x; and that the run ' +
            'names it in the over-the-line roster with the two figures. This platform reports no ' +
            'per-process CPU time (there is no /proc/self/stat), so the rule skips every reading here ' +
            'by name: nothing about these three claims was verified by this run.'
    )
} else {
    if (tightBound.status !== 0 || !/\[PASS\] tight_bound/m.test(tightBound.output)) {
        problems.push(`a bound with no room is a reading and not a red, not exit ${tightBound.status}: ${tightBound.output}`)
    }
    const marginRow = rowOfRun(tightBound, 'selftest.load_class.tight', 'tight_bound')
    if (marginRow.problem) {
        problems.push(`the margin reading's row: ${marginRow.problem}`)
    } else {
        const row = marginRow.row
        if (!(row.cpu_ms > 0) || !(row.cpu_limit_ms > 0) || typeof row.cpu_margin_x !== 'number') {
            problems.push(
                `the reading is not in the row any more: cpu_ms=${row.cpu_ms} cpu_limit_ms=${row.cpu_limit_ms} ` +
                    `cpu_margin_x=${row.cpu_margin_x}`
            )
        }
        if (row.status !== 'pass' || row.red !== false || row.red_reason !== null) {
            problems.push(`a case over the line is not a green row: ${JSON.stringify([row.status, row.red, row.red_reason])}`)
        }
    }
    if (
        !/over the margin line: selftest\.load_class\.tight\/tight_bound -- used \d+ ms of CPU against a 1600 ms timeout/.test(
            tightBound.output
        )
    ) {
        problems.push(`the roster does not name the case and its two figures: ${tightBound.output}`)
    }
    // The host's load is not what decides this any more: the same fixture under a load past the core
    // count is green for the same reason, and is not the third state.
    unreadable = runRunner([path.join(here, 'margin', 'tight.plan.toml'), '--jobs', '1'], {
        CAMEL_RUNNER_LOAD_FOR_SELFTEST: '40',
        CAMEL_RUNNER_NPROC_FOR_SELFTEST: '8',
    })
    if (unreadable.status !== 0 || !/\[PASS\] tight_bound/m.test(unreadable.output)) {
        problems.push(`the same case under load 40 of 8 cores is not green, not exit ${unreadable.status}: ${unreadable.output}`)
    }
    if (/\[(NOTCOMPARABLE|FAIL)\]/.test(unreadable.output)) {
        problems.push(`the same case under load 40 of 8 cores carries a verdict: ${unreadable.output}`)
    }
}
// --- the bound's kill: the shape the third state answers for too --------------------------------
// The margin rule above judges a case that finished. A case the runner's own `timeout_ms` ended is
// the other shape: on a host carrying more work than it has cores, part of the wall clock the bound
// measured belongs to somebody else, and a case that used a fraction of its bound's CPU is ended for
// a delay it did not cause. The rule reads the two figures the reading already carries -- the case's
// own CPU time and the host's load -- and the three answers are pinned here, because this is a
// function and not a host: the load is passed in, so the answer does not depend on what the machine
// running this file is doing.
//
//   * over the host's core count and under the bound in CPU time: not comparable, not red;
//   * a quiet host: the wall clock was the case's own, so the kill is a red;
//   * CPU time at the bound: the work is over the line whatever the host carried, so a red again.
const overCores = { load1: 40, nproc: 8 }
const belowCores = { load1: 3, nproc: 8 }
const killedUnder = (cpuMs, load) =>
    timeoutKillVerdict({ cpuMs, timeoutMs: 2000, canReadCpu: true, load })
if (!killedUnder(300, overCores).notComparable) {
    problems.push('a case the wall clock ended under load 40 of 8 after 300 ms of CPU is not the third state')
}
if (killedUnder(2000, overCores).notComparable) {
    problems.push('a case whose own CPU time reached its bound is not comparable under load 40 of 8')
}
if (killedUnder(2000, belowCores).notComparable) {
    problems.push('a case whose own CPU time reached its bound is not comparable under a quiet host')
}
if (killedUnder(300, belowCores).notComparable) {
    problems.push('a case the wall clock ended on a quiet host (load 3 of 8) is not comparable')
}
if (killedUnder(null, overCores).notComparable) {
    problems.push('a case with no CPU reading is not comparable: a missing figure is not a reading under the bound')
}
if (timeoutKillVerdict({ cpuMs: 300, timeoutMs: 2000, canReadCpu: false, load: overCores }).notComparable) {
    problems.push('a host that reports no CPU time for a child made a kill not comparable')
}
// The sentence a reader gets carries both figures and the window, not the word alone.
const killSentence = killedUnder(300, overCores).notComparable || ''
if (!/300 ms of CPU against a 2000 ms wall clock/.test(killSentence) || !/load 40/.test(killSentence)) {
    problems.push(`the not-comparable sentence does not carry the two figures and the load: ${killSentence}`)
}
// The reason each red row gives, and the sentence beside it. The runner decides why a case is red
// where the verdict is made -- the margin rule knows when its own sentence is the failure, and the
// runner knows when it ended the child itself rather than the signal the platform reports for that
// kill -- and writes that word (`red_reason`) and the failure's first line (`first_failure`) into the
// row. The promotion's red table reads those two cells and nothing else, so a row that stopped
// carrying them would leave a reader unable to say why anything is red without working it out again
// from durations and counts. Each class below is read off the run that makes a case red that way;
// where this host cannot make one (no CPU reading for the margin, no signals to report) the class is
// not judged here, for the reason the `[SKIP]` above gives, and the line below says how many were.
// A function declaration rather than a `const` arrow: the margin block above reads the row of the
// fixture it has just run, and it stands before the rows of every other class are read below.
function rowOfRun(run, plan, test) {
    const name = runDirOf(run.pid)
    if (!name) return { problem: `no log directory for ${test} (${logRoot})` }
    try {
        const record = JSON.parse(fs.readFileSync(path.join(logRoot, name, 'summary.json'), 'utf8'))
        const row = (record.test_timings || []).find((one) => one.plan === plan && one.test === test)
        return row ? { row } : { problem: `no row for ${plan}/${test} in ${name}` }
    } catch (error) {
        return { problem: `the record of ${test} could not be read (${error.message})` }
    }
}
{
    const judged = []
    const wantReason = (label, run, plan, test, cls, sentence) => {
        const got = rowOfRun(run, plan, test)
        if (got.problem) return problems.push(`${label}: ${got.problem}`)
        if (got.row.red_reason !== cls) {
            return problems.push(`${label}: the row says ${JSON.stringify(got.row.red_reason)}, expected ${cls}`)
        }
        if (!sentence.test(got.row.first_failure || '')) {
            return problems.push(`${label}: the row's first failure is ${JSON.stringify(got.row.first_failure)}`)
        }
        judged.push(cls)
    }
    wantReason('reason of a timeout', twiceRun, 'selftest.timeout_twice', 'timeout.twice', 'timeout', /timeout after \d+ ms/)
    // The margin rule writes no red any more (	imeoutMarginVerdict), so the class it used to
    // write has no row here to judge: cpu-margin survives only in records written before it
    // became a reading, which 	est/tools/promote.test.mjs pins from a synthetic row.
    if (!IS_WINDOWS) {
        wantReason('reason of a signal', signal, 'selftest.signal', 'wrong_signal', 'signal', /signal SIGABRT/)
        // An entry that expected a death and got an exit: the check that said no is about how the
        // process ended, so it is an `exit`, and its sentence names the expectation not met.
        wantReason('reason of an exit', signal, 'selftest.signal', 'exit_instead', 'exit', /expected signal/)
    }
    // A green case gives no reason and no sentence, so an unstated red is not confused with a green.
    const green = rowOfRun(signal, 'selftest.signal', IS_WINDOWS ? 'abrt_as_exit' : 'abrt')
    if (green.problem) {
        problems.push(`reason of a green row: ${green.problem}`)
    } else if (green.row.red_reason !== null || green.row.first_failure !== null) {
        problems.push(
            `reason of a green row: ${JSON.stringify([green.row.red_reason, green.row.first_failure])}, expected null and null`
        )
    }
    console.log(
        `[red-reason] ${judged.length} class(es) judged from the rows: ${judged.join(', ') || 'none'}` +
            (IS_WINDOWS ? '; the margin and signal classes are not judged on this host' : '')
    )
}
// The two readings themselves, printed and not only asserted: a check that says "pass" about a
// verdict nobody saw is the shape that let a third state exist in a sentence and not in a run. One
// line per run, each the runner's own summary line, so the gate's record of this case carries them.
// A host that cannot read the work of a bound has no second run to show, and the `[SKIP]` above is
// its record.
for (const [label, run] of [['quiet host', tightBound], ['busy host', unreadable]].filter(([, run]) => run !== null)) {
    console.log(`[load-class] ${label}: ${summaryLine(run.output) || '(no [SUMMARY] line)'}`)
}

// `width` is what was appended, taken from the set of values actually passed at the spawn; with the
// constant blanked the set is empty and the line says `inherited`. Four buckets that add up to the
// child count printed beside them: `fixed` took our `--jobs`, `own` named one in the call, `cli` only
// resolved a target, and `inherited` took the runner's default width.
const widthTaken = widthsPassed.size > 0 ? `fixed(${[...widthsPassed].join('|')})` : 'inherited'
console.log(
    `[calibration] child-runs=${cost.children}; width=${widthTaken}; `
        + `fixed=${widthTally.fixed}, own=${widthTally.named}, inherited=${widthTally.inherited}, `
        + `cli=${widthTally.cli}; wall=${spentWall.toFixed(1)} s`
)
// The entries a sweep does not cover, counted rather than described: what the source plans of every
// `[[sweeps]]` entry declare as `negative`, how many of those a sweep copies, how many it leaves out
// and which ruling the code implements (`a`: a `negative` entry is copied; `b`: its kind is left
// out). It reads the plan tree through the expansion itself, so it cannot disagree with the run.
//
// It is here because the count and the comment disagreed once and nothing said so: from the
// sweep's first commit the kind filter left `negative` out while the docstring above `expandSweeps`
// named only benchmarks and differential tests as left out, and 1258 entries -- 73% of the tree's
// `negative` ones -- were never copied. A line that prints the three numbers on every gate run is
// the difference between a coverage gap somebody has to remember and one that is in front of the
// reader; the counts are a reading, so they are printed and not asserted.
//
// The walk is the runner's own loader over the plan tree, a couple of hundred milliseconds for the
// whole tree (0.197 s over 372 plan files, measured on this machine), which is why it can sit in
// this file instead of needing a check of its own.
// --- a driver out-of-memory on the chosen card ------------------------------------------------
// The runner's rule is not the card selection's: a card that was chosen and then refused the case
// with a driver OOM gets one retry, after a wait, on the card with the most room left except the
// one that refused. Only when there is no such card is the case not run; a plain failure and a
// host-memory failure stay red and are never retried. The fixture records every attempt and the
// card ordinal the runner put in `CUDA_VISIBLE_DEVICES`, while the runner's own status lines and
// summary carry the verdicts. `CAMEL_TEST_GPU_OOM_WAIT_MS` shortens the wait here; the default is
// the production two seconds.
const oomListing = [
    '0, GPU-00000000-0000-0000-0000-000000000011, 1000, 24576, NVIDIA GeForce RTX 3090',
    '1, GPU-00000000-0000-0000-0000-000000000012, 5000, 24576, NVIDIA GeForce RTX 3090',
    '2, GPU-00000000-0000-0000-0000-000000000013, 23000, 24576, NVIDIA GeForce RTX 3090',
].join('\n')
const oomNoCardListing = [
    '0, GPU-00000000-0000-0000-0000-000000000011, 1000, 24576, NVIDIA GeForce RTX 3090',
    '1, GPU-00000000-0000-0000-0000-000000000012, 23000, 24576, NVIDIA GeForce RTX 3090',
].join('\n')
const oomPlan = path.join(here, 'gpu-oom', 'oom.plan.toml')
const oomNoCardPlan = path.join(here, 'gpu-oom', 'oom-no-card.plan.toml')
fs.rmSync(gpuOomState, { force: true })
const oom = runRunner([oomPlan, '--jobs', '1'], {
    CAMEL_TEST_GPU_CARDS: oomListing,
    CAMEL_SELFTEST_OOM_STATE: gpuOomState,
    CAMEL_TEST_GPU_OOM_WAIT_MS: '20',
})
const oomNoCard = runRunner([oomNoCardPlan, '--jobs', '1'], {
    CAMEL_TEST_GPU_CARDS: oomNoCardListing,
    CAMEL_SELFTEST_OOM_STATE: gpuOomState,
    CAMEL_TEST_GPU_OOM_WAIT_MS: '20',
})
const oomOut = oom.output
const oomNoCardOut = oomNoCard.output
if (oom.status !== 1) {
    problems.push(`gpu OOM: the run with three deliberate reds did not exit 1 (exit ${oom.status}):\n${oomOut}`)
}
if (!/\[SUMMARY\] total: 5, pass: 1, fail: 3, not run: 1\b/.test(oomOut)) {
    problems.push(`gpu OOM: unexpected summary (${summaryLine(oomOut)})`)
}
for (const [status, name] of [
    ['PASS', 'oom_then_passes'],
    ['NOTRUN', 'oom_twice'],
    ['FAIL', 'plain_fail'],
    ['FAIL', 'oom_then_plain_fail'],
    ['FAIL', 'host_oom'],
]) {
    if (!new RegExp(`^\\[${status}\\] ${name}\\b`, 'm').test(oomOut)) {
        problems.push(`gpu OOM: ${name} did not report [${status}]:\n${oomOut}`)
    }
}
if (/^\[(PASS|SKIP|FAIL)\] oom_twice\b/m.test(oomOut)) {
    problems.push(`gpu OOM: a case that ran out of memory twice was reported as something other than not run:\n${oomOut}`)
}
const retryWaitLines = oomOut
    .split(/\r?\n/)
    .filter((line) => line.includes('then retrying once on card 1, which has the most remaining memory'))
if (retryWaitLines.length !== 3) {
    problems.push(`gpu OOM: ${retryWaitLines.length} retry line(s), wanted 3 (one each for the three cases with an OOM first attempt):\n${oomOut}`)
}
// A run whose every case is not run started nothing: the runner exits 2, its neutral "nothing
// was started" code, which is neither green (0) nor red (1).
if (oomNoCard.status !== 2) {
    problems.push(`gpu OOM: a run with only not-run cases did not exit 2 (exit ${oomNoCard.status}):\n${oomNoCardOut}`)
}
if (!/\[SUMMARY\] total: 1, pass: 0, fail: 0, not run: 1\b/.test(oomNoCardOut)) {
    problems.push(`gpu OOM: unexpected no-card summary (${summaryLine(oomNoCardOut)})`)
}
if (!/^\[NOTRUN\] oom_no_other_card\b/m.test(oomNoCardOut)) {
    problems.push(`gpu OOM: no-other-card did not report [NOTRUN]:\n${oomNoCardOut}`)
}
if (/^\[(PASS|SKIP|FAIL)\] oom_no_other_card\b/m.test(oomNoCardOut)) {
    problems.push(`gpu OOM: no-other-card was reported as green, skipped or red:\n${oomNoCardOut}`)
}
if (!oomNoCardOut.includes('no other card is eligible')) {
    problems.push(`gpu OOM: the no-other-card run did not say why it did not retry:\n${oomNoCardOut}`)
}
const oomState = fs.existsSync(gpuOomState) ? fs.readFileSync(gpuOomState, 'utf8') : ''
function oomAttempts(name) {
    return oomState
        .split(/\r?\n/)
        .filter((line) => line.startsWith(`${name} `))
        .map((line) => line.split(/\s+/)[2])
}
for (const [name, cards] of [
    ['oom_then_passes', '0,1'],
    ['oom_twice', '0,1'],
    ['plain_fail', '0'],
    ['oom_then_plain_fail', '0,1'],
    ['host_oom', '0'],
    ['oom_no_other_card', '0'],
]) {
    const attempts = oomAttempts(name).join(',')
    if (attempts !== cards) {
        problems.push(`gpu OOM: ${name} ran on cards [${attempts}], wanted [${cards}]`)
    }
}

// --- the machine-wide GPU case lock -----------------------------------------------------------
// Two runner processes, each running one case that sleeps: the second runner must wait, must not
// overlap the first case, and must name the first runner's case and pid in its wait line. The path
// is the self-test's own, so no host run's lock is involved.
cost.children += 1
const lockCheck = spawnSync(process.execPath, [path.join(here, 'gpu-lock', 'check.mjs')], {
    encoding: 'utf8',
    cwd: repoRoot,
})
if (lockCheck.status !== 0) {
    problems.push(`GPU case lock: ${lockCheck.stdout}${lockCheck.stderr}`)
}

for (const suffix of ['', '.holder']) {
    try {
        fs.rmSync(`${gpuLockPath}${suffix}`, { force: true })
    } catch {
        // A lock file this self-test made; a removal failure is not a reading of the runner.
    }
}
try {
    fs.rmSync(gpuOomState, { force: true })
} catch {
    // Same for the OOM state of this self-test's child runs.
}

const sweepAccounting = negativeSweepAccounting(allPlanFiles)
console.log(negativeSweepLine(sweepAccounting))
if (problems.length > 0) {
    console.error(problems.join('\n'))
    console.error('--- runner output ---')
    console.error(output)
    // The problems come first because they are the summary and the run's output is the evidence
    // behind it; a red of this file is read top-down. They are repeated last as well: the runner
    // that starts this file keeps only the tail of a failing case's stderr, so the only way the
    // reason reaches the reader of the gate is to be the last thing printed.
    console.error('--- problems ---')
    console.error(problems.join('\n'))
    process.exit(1)
}
console.log('runner self-test ok')