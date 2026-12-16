// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Five properties of how the runner starts an entry, each read from a real nested run of a fixture
// plan (the fixture lives in `test/results/`, which is gitignored, and `--camel` names an empty
// stand-in file because nothing here starts the compiler):
//   * a `skip_unless` probe that fails skips the entry at once, and it takes no card: a host whose
//     every card is busy still reports the probe's reason, not the device selection's;
//   * a probe that does not return within `skip_unless_timeout_ms` ends the entry with a failure
//     that names the probe, and the run goes on to the entries after it;
//   * `--entry` selects entries in an ordinary run, and a pattern that names nothing is a refusal;
//   * a plan file target is read at the layer like any other target: it starts the entries its layer
//     declares, leaves the others out, and names the count it started;
//   * a plan file target whose entries all belong to another layer starts nothing, and that is a
//     failure of the run rather than a green run of zero tests.
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..')
const WORK = path.join(ROOT, 'test', 'results', 'plan-launch-selftest')
const stubCamel = path.join(WORK, 'install', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const planPath = path.join(WORK, 'inner.plan.toml')
let checks = 0
let failed = 0

function check(name, ok, detail) {
    checks++
    if (ok) {
        console.log(`ok    ${name}`)
    } else {
        failed++
        console.log(`FAIL  ${name}${detail ? `: ${detail}` : ''}`)
    }
}

function entry(name, lines = []) {
    return [
        '[[tests]]',
        `name = "${name}"`,
        'kind = "behavior"',
        'tool = "node"',
        'args = ["-e", "console.log(\'ran\')"]',
        'expect_exit = 0',
        'timeout_ms = 30000',
        ...lines,
        '',
    ]
}

const FAILING_PROBE = 'skip_unless = ["node", "-e", "process.exit(3)"]'
const HANGING_PROBE = 'skip_unless = ["node", "-e", "setTimeout(() => {}, 60000)"]'

function run(plan, ...extra) {
    fs.rmSync(WORK, { recursive: true, force: true })
    fs.mkdirSync(path.dirname(stubCamel), { recursive: true })
    fs.writeFileSync(stubCamel, '')
    fs.writeFileSync(planPath, ['id = "self.plan_launch"', '', ...plan].join('\n'))
    const started = Date.now()
    const proc = spawnSync(
        process.execPath,
        [path.join('test', 'tools', 'run-tests.mjs'), planPath, '--jobs', '2', '--camel', stubCamel, ...extra],
        {
            cwd: ROOT,
            encoding: 'utf8',
            timeout: 120000,
            // Every card on the host is busy: a device selection that ran before the probe would
            // skip with its own reason.
            // The nested runs write their record into this test's own root, not the tree's
            // `test/results/log`: two of the seven record the failures this test asserts, and a
            // directory that recorded a failure is never pruned (`test/tools/runner-output.mjs`), so
            // a shared root makes the tree's log grow by one directory per invocation -- and every
            // later runner, these seven included, scans all of them before it starts.
            env: {
                ...process.env,
                CAMEL_TEST_RESULTS_ROOT: path.join(WORK, 'results'),
                CAMEL_TEST_GPU_CARDS: '0, GPU-a, 40000, 40960, busy card',
            },
        },
    )
    const out = `${proc.stdout || ''}${proc.stderr || ''}`.replace(/\x1b\[[0-9;]*m/g, '')
    return { status: proc.status, out, wallMs: Date.now() - started }
}

let r = run([...entry('skipped', [FAILING_PROBE, 'cuda_free_device = true']), ...entry('after')])
check('a failing probe skips the entry and the run is green', r.status === 0 && /\[SKIP\] skipped/.test(r.out) && /skip: 1/.test(r.out), `exit ${r.status}`)
check('the skip names the probe, not a busy card', /precondition not met/.test(r.out) && !/no idle CUDA device/.test(r.out), r.out.slice(-500))

r = run([...entry('hung', [HANGING_PROBE, 'skip_unless_timeout_ms = 500']), ...entry('after')])
check('a probe past its limit fails the entry', r.status === 1 && /\[FAIL\] hung/.test(r.out), `exit ${r.status}`)
check('the failure names the probe and its limit', /precondition probe did not return within 500 ms/.test(r.out), r.out.slice(-500))
check('the entry after it still runs', /\[PASS\] after/.test(r.out))
check('the run does not wait for the probe', r.wallMs < 40000, `${r.wallMs} ms`)

r = run([...entry('a'), ...entry('b')], '--entry', 'a')
check('--entry selects one entry of an ordinary run', r.status === 0 && /total: 1, pass: 1/.test(r.out), r.out.slice(-400))
r = run([...entry('a'), ...entry('b')], '--entry', 'nothing_like_this')
check('--entry that names nothing refuses the run', r.status === 2 && /--entry matched no entry/.test(r.out), `exit ${r.status}`)

r = run([...entry('a')], '--tier', 'fast')
check(
    'a plan file target runs the entries its layer declares, and names the count',
    r.status === 0 && /total: 1, pass: 1/.test(r.out) && /read at --tier fast: 1 entry of 1 plan file\(s\) started/.test(r.out),
    r.out.slice(0, 600),
)
r = run([...entry('a'), ...entry('b', ['tier = "slow"'])], '--tier', 'fast')
check(
    'a plan file target leaves out the entries of another layer',
    r.status === 0 && /\[PASS\] a\b/.test(r.out) && !/\[PASS\] b\b/.test(r.out) && /total: 1, pass: 1/.test(r.out),
    r.out.slice(0, 600),
)
r = run([...entry('a')], '--tier', 'slow')
check(
    'a plan file target that declares none of the layer fails the run',
    r.status === 1 && /this run selected no test at all/.test(r.out) && !/\[PASS\] a\b/.test(r.out),
    r.out.slice(0, 600),
)

// `runRaw` is `run` for a command line that is not "this plan file and then extra words": a wrong
// plan name is the target itself, and the fixture plan must not be in the selection the refusal is
// about. The stub install is the same, and so is the results root the nested runs write into.
function runRaw(...argv) {
    fs.rmSync(WORK, { recursive: true, force: true })
    fs.mkdirSync(path.dirname(stubCamel), { recursive: true })
    fs.writeFileSync(stubCamel, '')
    const proc = spawnSync(
        process.execPath,
        [path.join('test', 'tools', 'run-tests.mjs'), ...argv, '--jobs', '2', '--camel', stubCamel],
        {
            cwd: ROOT,
            encoding: 'utf8',
            timeout: 120000,
            env: {
                ...process.env,
                CAMEL_TEST_RESULTS_ROOT: path.join(WORK, 'results'),
                CAMEL_TEST_GPU_CARDS: '0, GPU-a, 40000, 40960, busy card',
            },
        },
    )
    const out = `${proc.stdout || ''}${proc.stderr || ''}`.replace(/\x1b\[[0-9;]*m/g, '')
    return { status: proc.status, out, wallMs: 0 }
}

// A wrong name is refused with the name and the names nearest to it, before anything starts: the
// reading of a mistyped name must not be a smaller run, and the answer a caller needs is the name
// they meant.
r = run([...entry('a'), ...entry('b')], '--entry', 'self.plan_launch/aa')
check(
    'a wrong --entry name is refused, names the typo and the entries nearest to it, and starts nothing',
    r.status === 2 &&
        /--entry matched no entry: 'self\.plan_launch\/aa' \(closest: 'self\.plan_launch\/a'/.test(r.out) &&
        !/\[SUMMARY\]/.test(r.out) &&
        !/\[PASS\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)
// The refusal is explained by a line the reader has already seen: the reading says what the run
// selected (0 started, the pattern it names) *before* the refusal says why. The order is the point --
// the sentence "selected 0" and the sentence "here is the name" are two halves of one answer, and a
// refusal printed above the reading sends the reader to the plan stage for a selection question.
check(
    'the reading line is printed before the refusal it explains',
    r.out.indexOf('[reading]') >= 0 && r.out.indexOf('[reading]') < r.out.indexOf('[PLAN ERROR]'),
    `exit ${r.status}: ${r.out.slice(0, 900)}`,
)
r = runRaw('test/plans/feat/parra')
check(
    'a plan target that is not there is refused, named, and starts nothing',
    r.status === 2 && /test\/plans\/feat\/parra names nothing in this tree/.test(r.out) && !/\[SUMMARY\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)
check(
    'and names the plans nearest to the misspelling',
    /Did you mean .*test\/plans\/feat\/para/.test(r.out),
    r.out.slice(-600),
)
r = run([...entry('a'), ...entry('b')], '--entry', 'a', '--tier', 'fast')
check(
    'the reading opens with what it selected: plans, entries, layer and build',
    /\[reading\] selection: 1 named target\(s\) \(test\/results\/plan-launch-selftest\/inner\.plan\.toml\) -- those plans and nothing else; layer: fast; build: release/.test(
        r.out,
    ) && /entries: 1 started \(1 --entry pattern\(s\): 'a'\)/.test(r.out),
    r.out.slice(0, 700),
)

// A correctly spelled name in another layer: `--tier` filters before the names are matched, so the
// entry is nowhere in the selection. The run must not report only "no [SUMMARY]" -- it names the
// entry, the layer it belongs to and the flag that reads it, and starts nothing.
r = run([...entry('a'), ...entry('b', ['tier = "slow"'])], '--tier', 'fast', '--entry', 'self.plan_launch/b')
check(
    'a correctly spelled entry of another layer is refused, names its layer, and starts nothing',
    r.status === 2 &&
        /--entry named 1 entry not in the 'fast' layer: 'self\.plan_launch\/b' is layer 'slow'/.test(r.out) &&
        /selected 0 entries, so nothing was started: --tier slow/.test(r.out) &&
        !/\[SUMMARY\]/.test(r.out) &&
        !/\[PASS\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-700)}`,
)
check(
    'and the reading line says what it selected and what the layer left out',
    /\[reading\] .*entries: 0 started/.test(r.out) &&
        /left out by layer 'fast': 1 named entry 'self\.plan_launch\/b' \(layer slow\)/.test(r.out),
    r.out.slice(0, 900),
)

// The same zero without a pattern: the plan file is read and this layer holds none of its entries.
r = run([...entry('b', ['tier = "slow"'])], '--tier', 'fast')
check(
    'a selection whose entries are all in another layer fails the run and says why it started nothing',
    r.status === 1 &&
        /declares 1 test\(s\) none of which this run selects/.test(r.out) &&
        !/\[SUMMARY\]/.test(r.out) &&
        !/\[PASS\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)
r = run(['tier = "slow"', ...entry('b')], '--tier', 'fast')
check(
    'a plan file of another layer selects nothing, and the count says which layer its entries are in',
    r.status === 1 &&
        /this run selected no test at all: 1 plan file\(s\) were read and none of their entries is in the 'fast' layer \(declared: 1 in 'slow'\)/.test(
            r.out,
        ) &&
        !/\[SUMMARY\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)
r = run([...entry('a'), ...entry('b', ['tier = "slow"'])], '--tier', 'fast', '--entry', 'self.plan_launch/b', '--list-cases')
check(
    'a listing of nothing is refused too, instead of printing cases: 0',
    r.status === 2 && /not in the 'fast' layer/.test(r.out) && /0 entries/.test(r.out) && !/cases: 0/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)

// A word the CLI does not take is a plan error in an entry that expects the CLI to accept it, and the
// subject of a negative entry whose expected stderr names that option: the first is refused before
// anything starts, the second runs and is judged by what it expects.
const MISUSED_GC = ['-e', "console.error('Invalid --gc key: nursery_mb'); process.exit(1)", '--', '--gc', 'nursery_mb=4']
r = run([
    '[[tests]]', 'name = "gc_kind_by_mistake"', 'kind = "behavior"', 'tool = "node"',
    `args = ${JSON.stringify(MISUSED_GC)}`, 'expect_exit = 1', 'timeout_ms = 30000', '',
])
check(
    'an entry that writes a --gc word the CLI does not take, expecting it accepted, is a plan error',
    r.status === 2 && /\[PLAN ERROR\].*'nursery_mb' is not one of the words --gc takes/.test(r.out) && !/\[PASS\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)
r = run([
    '[[tests]]', 'name = "gc_kind_refused"', 'kind = "negative"', 'tool = "node"',
    `args = ${JSON.stringify(MISUSED_GC)}`, 'expect_exit = 1', 'expect_stderr_contains = ["Invalid --gc key"]',
    'timeout_ms = 30000', '',
])
check(
    'a negative entry whose expected stderr names --gc runs, and is judged by its expectation',
    r.status === 0 && !/\[PLAN ERROR\]/.test(r.out) && /\[PASS\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-600)}`,
)

// A case the bound ended on its first attempt and that ran to the end and failed an assertion on the
// second: the row says why the case is red by the attempt that decided it -- an assertion, not a
// timeout -- and keeps the first attempt's reason under `rerun`.
{
    const stepDir = fs.mkdtempSync(path.join(path.dirname(WORK), 'plan-launch-rerun-'))
    const step = path.join(stepDir, 'step.mjs').split(path.sep).join('/')
    const marker = path.join(stepDir, 'marker').split(path.sep).join('/')
    fs.writeFileSync(
        step,
        "import fs from 'node:fs'\nconst marker = process.argv[2]\n" +
            "if (!fs.existsSync(marker)) { fs.writeFileSync(marker, 'first'); setTimeout(() => {}, 60000) }\n" +
            "else console.log('RESIDUAL live_blocks=8')\n",
    )
    r = run([
        '[[tests]]', 'name = "times_out_then_fails"', 'kind = "behavior"', 'tool = "node"',
        `args = ${JSON.stringify([step, marker])}`, 'expect_exit = 0',
        'expect_stdout_contains = ["RESIDUAL live_blocks=7"]', 'timeout_ms = 1500', '',
    ])
    const summaryFile = (() => {
        const stack = [path.join(WORK, 'results')]
        while (stack.length) {
            const dir = stack.pop()
            if (!fs.existsSync(dir)) continue
            for (const name of fs.readdirSync(dir)) {
                const full = path.join(dir, name)
                if (name === 'summary.json') return full
                if (fs.statSync(full).isDirectory()) stack.push(full)
            }
        }
        return null
    })()
    const row = summaryFile
        ? (JSON.parse(fs.readFileSync(summaryFile, 'utf8')).test_timings || []).find((one) => one.test === 'times_out_then_fails')
        : null
    check(
        'a re-run that ran to the end and failed an assertion is filed as an assertion, with the first attempt kept under rerun',
        row && row.status === 'fail' && row.red_reason === 'assertion' && row.timed_out === false &&
            /RESIDUAL live_blocks=7/.test(row.first_failure || '') &&
            row.rerun && row.rerun.first_timed_out === true && row.rerun.first_red_reason === 'timeout',
        JSON.stringify(row),
    )
    fs.rmSync(stepDir, { recursive: true, force: true })
}

fs.rmSync(WORK, { recursive: true, force: true })
console.log(`plan-launch: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
