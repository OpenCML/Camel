// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// An entry that writes an assertion its kind does not read is refused where the plan is read.
//
// `kind = "behavior"` beside `golden = "unused.dot"` names a golden the entry never reads: the
// entry keeps `expect_exit` and passes whatever the program prints, so a plan can be green while
// asserting nothing about the file it names. The loader asks `check-plan-fields.mjs`'s table
// (`GATED`) and refuses that entry with a sentence naming the file, the entry, the field, the kinds
// that do read it and the fields this kind does read.
//
// What this file pins is that sentence and the shape of the refusal: the plan is the thing that
// fails -- its `[SUMMARY]` still prints, the run exits non-zero, and one bad plan does not take the
// run down -- three different mismatches are all refused (a `behavior` entry naming a golden, a
// `snapshot` entry naming a `compare_to`, and a `negative` entry, which is a label on `behavior`
// and so reads no gated field at all), `[defaults] kind` is judged as the kind it declares, and
// the fields every kind reads are never refused. The last two are the other half: a gate that
// refuses everything is as wrong as one that refuses nothing, and it is the harder failure to
// notice, because every wrong plan then still looks red.
//
// The fixture plans are written into `test/results/` (gitignored): a plan that is red on purpose
// must not be part of the tree a gate reads.
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..')
const WORK = path.join(ROOT, 'test', 'results', 'plan-kind-fields-selftest')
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

fs.rmSync(WORK, { recursive: true, force: true })
fs.mkdirSync(WORK, { recursive: true })

const writePlan = (name, lines) => {
    const planPath = path.join(WORK, name)
    fs.writeFileSync(planPath, `${lines.join('\n')}\n`)
    return planPath
}

const run = (planPath) => {
    const proc = spawnSync(
        process.execPath,
        [path.join('test', 'tools', 'run-tests.mjs'), path.relative(ROOT, planPath), '--jobs', '1'],
        { cwd: ROOT, encoding: 'utf8', timeout: 180000 },
    )
    return {
        out: `${proc.stdout || ''}${proc.stderr || ''}`.replace(/\x1b\[[0-9;]*m/g, ''),
        status: proc.status,
    }
}

// One entry per fixture, `tool = "node"` so no case file and no built camel is needed: the plan is
// judged before anything runs, and the entry that is not refused prints what its golden says.

// 1. `behavior` with a `golden`: the field a `snapshot` entry reads.
const behaviorGolden = run(
    writePlan('behavior-golden.plan.toml', [
        'id = "self.kind_fields_behavior_golden"',
        '',
        '[[tests]]',
        'name = "kind_fields.behavior_golden"',
        'kind = "behavior"',
        'tool = "node"',
        'args = ["-e", "process.exit(0)"]',
        'expect_exit = 0',
        'golden = "unused.dot"',
    ]),
)
check(
    'a behavior entry naming a golden is a red plan, not a green entry',
    /\[FAIL\]\s+<invalid plan>/.test(behaviorGolden.out) && behaviorGolden.status === 1,
    `exit ${behaviorGolden.status}\n${behaviorGolden.out.slice(-900)}`,
)
check(
    'the refusal names the kind, the field and the kind that reads it',
    behaviorGolden.out.includes("kind 'behavior' does not read golden") &&
        behaviorGolden.out.includes("(read by kind 'snapshot')"),
    behaviorGolden.out.slice(-900),
)
check(
    'the refusal says which fields this kind does read',
    behaviorGolden.out.includes('that kind reads []'),
    behaviorGolden.out.slice(-900),
)
check(
    'the failing plan keeps the run: the summary prints and the entry is named',
    /\[SUMMARY\] total: 1, pass: 0, fail: 1/.test(behaviorGolden.out) &&
        behaviorGolden.out.includes("test 'kind_fields.behavior_golden'"),
    behaviorGolden.out.slice(-900),
)

// 2. `snapshot` with a `compare_to`: the two owners are separate, so the sentence's owner list is
//    read from the table and not written into the gate.
const snapshotCompareTo = run(
    writePlan('snapshot-compare-to.plan.toml', [
        'id = "self.kind_fields_snapshot_compare_to"',
        '',
        '[[tests]]',
        'name = "kind_fields.snapshot_compare_to"',
        'kind = "snapshot"',
        'tool = "node"',
        'args = ["-e", "console.log(\'x\')"]',
        'golden = "unused2.dot"',
        'compare_to = "kind_fields.snapshot_compare_to"',
    ]),
)
check(
    'a snapshot entry naming a compare_to is refused, and the owner named is the differential kind',
    snapshotCompareTo.status === 1 &&
        snapshotCompareTo.out.includes("kind 'snapshot' does not read compare_to") &&
        snapshotCompareTo.out.includes("(read by kind 'differential')"),
    `exit ${snapshotCompareTo.status}\n${snapshotCompareTo.out.slice(-900)}`,
)

// 3. `negative` is a label on `behavior` (docs/test-plans.md, "Common Test Fields"): it has no
//    block of its own, so it reads no gated field and a golden beside it asserts nothing.
const labelGolden = run(
    writePlan('label-golden.plan.toml', [
        'id = "self.kind_fields_label_golden"',
        '',
        '[[tests]]',
        'name = "kind_fields.label_golden"',
        'kind = "negative"',
        'tool = "node"',
        'args = ["-e", "process.exit(0)"]',
        'expect_exit = 0',
        'golden = "unused3.dot"',
    ]),
)
check(
    'the label kinds have no block of their own, so a golden beside one is refused too',
    labelGolden.status === 1 &&
        labelGolden.out.includes("kind 'negative' does not read golden") &&
        labelGolden.out.includes("that kind reads []"),
    `exit ${labelGolden.status}\n${labelGolden.out.slice(-900)}`,
)

// 4 and 5. The green half: a kind inherited from `[defaults]` is judged as that kind (and the
// gated field it reads is accepted there), and the fields every kind reads are accepted on an entry
// whose own kind reads none of the gated ones. `behavior` is that kind on purpose: it reads no
// gated field at all, so only the always-read half can make this entry legal.
//
// A benchmark entry is not used for the second one although `perf_budget_mean_ms` is the field only
// it reads: a benchmark verdict needs the run to measure CPU time, and a host that cannot report it
// fails the entry for a reason that has nothing to do with this gate -- a red of the measurement,
// which would make this check red on such a host and right nowhere.
fs.writeFileSync(path.join(WORK, 'defaults_kind.dot'), 'hello\n')
const green = run(
    writePlan('green.plan.toml', [
        'id = "self.kind_fields_green"',
        '',
        '[defaults]',
        'kind = "snapshot"',
        '',
        '[[tests]]',
        'name = "kind_fields.defaults_kind_golden"',
        'tool = "node"',
        'args = ["-e", "console.log(\'hello\')"]',
        'golden = "defaults_kind.dot"',
        '',
        '[[tests]]',
        'name = "kind_fields.behavior_always_fields"',
        'kind = "behavior"',
        'tool = "node"',
        'args = ["-e", "console.log(\'always\')"]',
        'expect_exit = 0',
        'expect_stdout_contains = ["always"]',
        'normalizers = ["strip_ansi"]',
        'build = ["release"]',
    ]),
)
check(
    'a kind inherited from [defaults] is judged as the kind it declares',
    green.out.includes('[PASS] kind_fields.defaults_kind_golden') &&
        !green.out.includes('does not read'),
    green.out.slice(-900),
)
check(
    'the fields every kind reads are never refused, whatever the entry kind is',
    !/runner error/.test(green.out) && green.status === 0,
    `exit ${green.status}\n${green.out.slice(-900)}`,
)

console.log(`plan-kind-fields: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)