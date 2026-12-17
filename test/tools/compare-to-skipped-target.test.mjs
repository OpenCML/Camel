// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What a `differential` entry does when the entry it compares to (`compare_to`) did not produce a
// result, read from real nested runs of a fixture plan (the fixture lives in `test/results/`, which
// is gitignored, and `--camel` names an empty stand-in file because nothing here starts the compiler):
//   * the target was skipped by a host condition: the comparing entry is skipped too, and its reason
//     names the target and quotes the target's own;
//   * the target ran and failed: the comparing entry is still judged, and the run is red;
//   * the target is not in the run at all: the entry still fails with "compare_to target not found".
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..')
const WORK = path.join(ROOT, 'test', 'results', 'compare-to-skipped-selftest')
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

function entry(name, lines = [], expectExit = 0) {
    return [
        '[[tests]]',
        `name = "${name}"`,
        'kind = "behavior"',
        'tool = "node"',
        'args = ["-e", "console.log(\'ran\')"]',
        `expect_exit = ${expectExit}`,
        'timeout_ms = 30000',
        ...lines,
        '',
    ]
}

function differential(name, target, lines = []) {
    return [
        '[[tests]]',
        `name = "${name}"`,
        'kind = "differential"',
        'tool = "node"',
        'args = ["-e", "console.log(\'ran\')"]',
        'expect_exit = 0',
        `compare_to = "${target}"`,
        'compare_fields = ["exit_code", "stdout_normalized"]',
        'timeout_ms = 30000',
        ...lines,
        '',
    ]
}

const FAILING_PROBE = 'skip_unless = ["node", "-e", "process.exit(3)"]'

function run(plan, ...extra) {
    fs.rmSync(WORK, { recursive: true, force: true })
    fs.mkdirSync(path.dirname(stubCamel), { recursive: true })
    fs.writeFileSync(stubCamel, '')
    fs.writeFileSync(planPath, ['id = "self.compare_to_skipped"', '', ...plan].join('\n'))
    const proc = spawnSync(
        process.execPath,
        [path.join('test', 'tools', 'run-tests.mjs'), planPath, '--jobs', '2', '--camel', stubCamel, ...extra],
        {
            cwd: ROOT,
            encoding: 'utf8',
            timeout: 120000,
            env: { ...process.env, CAMEL_TEST_RESULTS_ROOT: path.join(WORK, 'results') },
        },
    )
    const out = `${proc.stdout || ''}${proc.stderr || ''}`.replace(/\x1b\[[0-9;]*m/g, '')
    return { status: proc.status, out }
}

let r = run([...entry('target', [FAILING_PROBE]), ...differential('compares', 'target')])
check('a target skipped by its probe leaves the run green', r.status === 0, `exit ${r.status}: ${r.out.slice(-600)}`)
check(
    'the comparing entry is skipped, not failed',
    /\[SKIP\] compares/.test(r.out) && !/\[FAIL\] compares/.test(r.out) && /skip: 2/.test(r.out),
    r.out.slice(-800),
)
check(
    'its reason names the target and quotes the target\'s own reason',
    /the test it compares to \(target\) was skipped: precondition not met/.test(r.out),
    r.out.slice(-800),
)

r = run([
    ...entry('target', [], 5),
    ...differential('compares', 'target'),
])
check(
    'a target that ran and failed is judged as before: both are red and neither is skipped',
    r.status === 1 && /\[FAIL\] target/.test(r.out) && !/\[SKIP\]/.test(r.out) && /\[(FAIL|PASS)\] compares/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-800)}`,
)
check(
    'and the comparison against that target still runs',
    !/was skipped/.test(r.out) && !/compare_to target not found/.test(r.out),
    r.out.slice(-800),
)

r = run([...differential('compares', 'nobody')])
check(
    'a target that is not in the run stays a failure with its own message',
    r.status === 1 && /\[FAIL\] compares/.test(r.out) && /compare_to target not found: nobody/.test(r.out) && !/\[SKIP\]/.test(r.out),
    `exit ${r.status}: ${r.out.slice(-800)}`,
)

fs.rmSync(WORK, { recursive: true, force: true })
console.log(`compare-to-skipped-target: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
