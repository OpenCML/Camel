// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Self-test of the two load-class guards:
//
//   * test/tools/check-load-class.mjs must fire on bad/ (two tests writing one path, a fixed
//     port, a fixed temporary path in a case) and pass on good/ (the same shape under
//     ${test_tmp}). A guard that cannot fail is not a guard;
//   * the runner's margin rule (TIMEOUT_MARGIN in test/tools/run-tests.mjs) must fail a test
//     that uses a quarter of its timeout or more **of its own CPU time** (margin/tight.plan.toml:
//     eight workers burning to a 400 ms deadline against a 1600 ms bound) and pass the same work
//     with room (margin/room.plan.toml: the same work against 120 s, which no amount of load on a
//     working machine turns into 30 s of the test's own CPU time). The reading is the work's, not
//      the host's; a fixture that waited instead of burning would be a test with no work
//     against a bound with room, and would stop proving anything the moment the rule stopped
//     reading the wall clock. A fixture that burned that work on one thread would be killed by its
//     own liveness bound on a busy host before this rule could speak -- measured at 970-1040 ms of
//     wall for 400 ms of CPU inside a -Jobs 8 gate against a 1000 ms bound -- so burn_parallel.mjs
//     stops every worker at a deadline and the wall cannot decide this fixture;
//
//   node test/tools/selftest/load-class/run.mjs
import path from 'node:path'
import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '..', '..', '..', '..')
const checker = path.join(repoRoot, 'test', 'tools', 'check-load-class.mjs')
const runner = path.join(repoRoot, 'test', 'tools', 'run-tests.mjs')

const problems = []
const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')

function run(command, args) {
    const proc = spawnSync(command, args, { encoding: 'utf8', cwd: repoRoot })
    return { status: proc.status, output: stripAnsi(`${proc.stdout}${proc.stderr}`) }
}

function expect(name, condition, detail) {
    if (!condition) problems.push(`${name}: ${detail}`)
}

// (1) The shared-place guard is red on the bad fixture, for each of the three rules.
{
    const bad = run(process.execPath, [checker, '--root', path.join(here, 'bad')])
    expect('bad exits 1', bad.status === 1, `exit ${bad.status}`)
    expect(
        'bad reports the shared path',
        bad.output.includes('writer.one') && bad.output.includes('writer.two') &&
            bad.output.includes('selftest-shared.out'),
        bad.output
    )
    expect(
        'bad reports the fixed port',
        bad.output.includes('listener.fixed_port') && bad.output.includes('8765'),
        bad.output
    )
    expect(
        'bad reports the fixed temporary path',
        bad.output.includes('/tmp/selftest-load-class.log'),
        bad.output
    )
}
{
    const good = run(process.execPath, [checker, '--root', path.join(here, 'good')])
    expect('good exits 0', good.status === 0, good.output)
    expect('good passes', good.output.includes('PASS every test writes'), good.output)
}

// (2) The runner's margin rule fires on a tight bound and not on a real one: a test that spends a
// quarter of its timeout in its own CPU time is failed and named, and the same work with room over it
// passes. Each fixture keeps a run of its own, so the exit code it is asserted against belongs to that
// fixture alone; a nesting of the runner prunes test/results and reads one summary per run directory
// there (test/tools/runner-output.mjs#pruneRunnerOutput), and a fixture pays that price for its own
// verdict rather than sharing a run's.
{
    const tight = run(process.execPath, [
        runner,
        path.join(repoRoot, 'test', 'tools', 'selftest', 'margin', 'tight.plan.toml'),
        '--jobs',
        '1',
    ])
    expect('the tight bound makes the run exit 1', tight.status === 1, `exit ${tight.status}: ${tight.output}`)
    expect(
        'tight run names the margin',
        tight.output.includes('[FAIL] tight_bound') && tight.output.includes('margin'),
        tight.output
    )
}
{
    const room = run(process.execPath, [
        runner,
        path.join(repoRoot, 'test', 'tools', 'selftest', 'margin', 'room.plan.toml'),
        '--jobs',
        '1',
    ])
    expect('room run exits 0', room.status === 0, room.output)
    expect('room run passes', room.output.includes('[PASS] room_to_spare'), room.output)
}

// The fixture run writes a log directory under test/results like any other run; the outer
// runner keeps its own. Nothing here deletes a path the caller owns.
if (problems.length > 0) {
    for (const problem of problems) console.log(`FAILED: ${problem}`)
    process.exit(1)
}
console.log(
    'load-class self-test ok: 3 shared-place rules fire on a bad plan, none on a good one, and the ' +
        "runner refuses a bound with no room over the work's own CPU time while the same work with room " +
        'over it passes'
)
