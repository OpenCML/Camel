// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The runner's two hard rules: a full-tier or stress run needs an approval id, and no run uses more
// than the test-time cap of pure test time. The runs here use node-tool fixture plans and a stand-in
// install (the plans never start it), so no build is needed.
//
// What this file compares is the runner's console contract -- the `[SUMMARY]` marker, the
// `[APPROVED]` announcement, the cap heading and the roster layout -- and that text *is* the feature
// here: a person at a terminal reads the roster to see which cases the cap stopped, and
// `capRosterLines` is the formatter under test. The runner's machine channel (`summary.json`) carries
// the cap counts (`capReached`, `capped`, `cappedRows`, `capLimitMs`) but not these markers or the
// layout, and a run's own directory is only known when the caller names it
// (`CAMEL_TEST_RUN_NAME`), so turning these checks into field reads would mean teaching the gate a
// second output contract instead of reading the one it has. They stay sentence checks on purpose.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { approvalNeeds, approvalRefusal, capReached, capRosterLines, testCapMs, TEST_CAP_MINUTES, unsettledCaseLines } from './run-tests.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const runner = path.join(here, 'run-tests.mjs')
const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const install = fs.mkdtempSync(path.join(os.tmpdir(), 'cap-install-'))
fs.mkdirSync(path.join(install, 'bin'))
const camel = path.join(install, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
fs.writeFileSync(camel, '')

const run = (args, env = {}) => {
    const proc = spawnSync(process.execPath, [runner, '--camel', camel, '--jobs', '1', ...args], {
        cwd: repo,
        encoding: 'utf8',
        env: { ...process.env, ...env },
    })
    return { status: proc.status, output: stripAnsi(`${proc.stdout}${proc.stderr}`) }
}
const fixture = (name) => path.join(here, 'selftest', 'cap', name)

// ---- the approval rule, as pure functions --------------------------------------------------
{
    check('fast tier needs no approval', approvalNeeds({ tier: 'fast' }).length === 0)
    check('the whole suite at every layer needs approval (no target)', approvalNeeds({ tier: 'all', targets: [] }).length === 1)
    check('the plans root at --tier all needs approval', approvalNeeds({ tier: 'all', targets: [path.join(repo, 'test', 'plans')] }).length === 1)
    check('a list naming every layer is the full tier', approvalNeeds({ tier: 'fast,slow,milestone', targets: [] }).length === 1)
    check('a named directory at --tier all needs none', approvalNeeds({ tier: 'all', targets: [path.join(repo, 'test', 'plans', 'feat', 'trans')] }).length === 0)
    check('perf plans at --tier all need none', approvalNeeds({ tier: 'all', targets: [path.join(repo, 'test', 'plans', 'perf')] }).length === 0)
    check('a merge reading (fast,slow) needs none', approvalNeeds({ tier: 'fast,slow', selectionCases: path.join(repo, 'test', '.selection.json') }).length === 0)
    check('a slow layer over the whole tree needs approval even without milestone', approvalNeeds({ tier: 'slow', targets: [] }).length === 1)
    check('a merge reading (fast,slow) over the whole tree needs approval', approvalNeeds({ tier: 'fast,slow', targets: [] }).length === 1)
    const stress = { __planPath: path.join(repo, 'test', 'plans', 'stress', 'mm', 'gc.plan.toml') }
    const feat = { __planPath: path.join(repo, 'test', 'plans', 'feat', 'x.plan.toml') }
    check('a stress plan needs approval', approvalNeeds({ tier: 'fast' }, [feat, stress]).length === 1)
    check('a feat plan needs none', approvalNeeds({ tier: 'fast' }, [feat]).length === 0)
    const refusal = approvalRefusal({ tier: 'all', targets: [], approvedBy: null }) || ''
    check('without the flag the refusal is one Chinese line', /需要负责人批准/.test(refusal) && !refusal.includes('\n'))
    check('with the flag there is no refusal', approvalRefusal({ tier: 'all', targets: [], approvedBy: 'D-1202-340' }, [stress]) === null)
}

// ---- the refusal and the announcement, end to end -------------------------------------------
{
    const refused = run([path.join(repo, 'test', 'plans'), '--tier', 'all'])
    check('the plans root at --tier all without --approved-by is refused, non-zero', refused.status === 2 && /需要负责人批准/.test(refused.output), refused.output)
    const stress = run([path.join(repo, 'test', 'plans', 'stress', 'mm', 'gc.plan.toml'), '--tier', 'slow'])
    check('a stress plan without --approved-by is refused, non-zero', stress.status === 2 && /压力测试计划/.test(stress.output), stress.output)
    const ungated = run([fixture('cap_green.plan.toml'), '--tier', 'all'], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '1500' })
    check('a named plan at --tier all runs without approval (the perf-run shape)', ungated.status === 0 && ungated.output.includes('[SUMMARY]') && !ungated.output.includes('[APPROVED]'), ungated.output)
    const unused = run([fixture('cap_green.plan.toml'), '--tier', 'all', '--approved-by', 'D-1202-340'], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '1500' })
    check('an approval id on a run that needs none is reported unused and not announced', /approval id D-1202-340 not used/.test(unused.output) && !unused.output.includes('[APPROVED]') && /\[SUMMARY\]/.test(unused.output), unused.output)
    const approved = run([path.join(repo, 'test', 'plans', 'stress', 'mm', 'gc.plan.toml'), '--tier', 'slow', '--approved-by', 'D-1202-340'], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '300' })
    check('a run that needs approval announces it', /\[APPROVED\] approved: D-1202-340 \(/.test(approved.output), approved.output)
    const bad = run([fixture('cap_green.plan.toml'), '--approved-by', 'nope'])
    check('a malformed approval id is refused', bad.status === 1 && /dispatch id/.test(bad.output), bad.output)
    // A dispatch id counts up from 1 each day, so the relay of an approval can carry a short one.
    const short = run([fixture('cap_green.plan.toml'), '--tier', 'all', '--approved-by', 'D-1216-7'], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '1500' })
    check('an approval id whose day count has one digit is taken', /approval id D-1216-7 not used/.test(short.output) && !/dispatch id/.test(short.output), short.output)
    const noDay = run([fixture('cap_green.plan.toml'), '--approved-by', 'D-1216-'])
    check('an approval id with no count after the day is refused', noDay.status === 1 && /dispatch id/.test(noDay.output), noDay.output)
    const cli = spawnSync(process.execPath, [path.join(repo, 'test', 'runner.mjs'), '--all'], { cwd: repo, encoding: 'utf8' })
    check('test/runner.mjs --all is refused without approval', cli.status === 2 && /需要负责人批准/.test(`${cli.stdout}${cli.stderr}`))
}

// ---- the cap ---------------------------------------------------------------------------------
{
    check('the cap is 30 minutes', TEST_CAP_MINUTES === 30 && testCapMs({}) === 30 * 60_000)
    check('the cap reads nothing before the first case starts', capReached(null, 1e9, 1000) === false)
    check('the cap fires at the limit and not before', capReached(0, 999, 1000) === false && capReached(0, 1000, 1000) === true)

    // The quick case has to end before the cap on a loaded host too; the slow one sleeps 15 s.
    const env = { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '6000' }
    const green = run([fixture('cap_green.plan.toml')], env)
    check('a capped run whose cases that ran are green exits 0', green.status === 0, green.output)
    check('it prints the cap heading with the count of cases not run', /\[CAP\] 6000 ms: not run \(3 case\(s\)\)/.test(green.output), green.output)
    check('the running slow case and the two behind it are listed', ['cap.slow', 'cap.after_one', 'cap.after_two'].every((name) => green.output.includes(`/${name}`)), green.output)
    check('unrun cases are not counted as passed', /\bpass: 1\b/.test(green.output) && /fail: 0/.test(green.output), green.output)

    const red = run([fixture('cap_red.plan.toml')], env)
    check('a capped run with a red among the cases that ran exits non-zero', red.status === 1, red.output)
    check('the red is reported and the unrun are listed apart', /\[FAIL\] cap\.red/.test(red.output) && /not run \(2 case\(s\)\)/.test(red.output), red.output)

    const none = run([fixture('cap_none.plan.toml')], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '1500' })
    check('a run capped before any case completed exits 0, never 2', none.status === 0, none.output)
    check('it lists every case as not run', none.output.includes('not run (2 case(s))') && none.output.includes('/cap.first') && none.output.includes('/cap.second'), none.output)

    const lines = capRosterLines({ capReached: true, capped: 2, capLimitMs: 30 * 60_000, cappedRows: [{ plan: 'p', name: 'p/a' }, { plan: 'q', name: 'q/b' }] })
    check('the roster heading names 30 min and counts per plan', lines[0] === '[CAP] 30 min: not run (2 case(s))' && lines.includes('  p: 1 not run'), lines.join('|'))
    check('a run the cap did not touch prints no roster', capRosterLines({ capReached: false, capped: 0, capLimitMs: 1000, cappedRows: [] }).length === 0)

    // The count of cases the cap stopped is on the summary line itself: a truncated reading and a
    // complete one would otherwise have the same shape, and a reader who reads that line first -- a
    // merge seat deciding whether to sign -- would take the short one for the whole. A run the cap never
    // reached keeps the line it had, so the field says something when it is there.
    const summaryOf = (text) => (text.split('\n').find((line) => line.includes('[SUMMARY]')) || '').trim()
    check('a capped run says on its summary line how many cases it did not run', /, capped: 3 not run/.test(summaryOf(green.output)), summaryOf(green.output))
    const uncapped = run([path.join(here, 'selftest', 'scratch.plan.toml'), '--tier', 'fast'])
    check('a run the cap never reached has no capped field on its summary line', summaryOf(uncapped.output) !== '' && !/capped:/.test(summaryOf(uncapped.output)), summaryOf(uncapped.output))
}

// ---- an entry that says nothing, ended by the bound -------------------------------------------
//
// The plan's silence is an assertion of the ordinary end (`expect_exit = 0`), so a child the runner
// ended at its bound is not a child that ended ordinarily. Read as "there is no exit code to compare
// with", the killed case passed every entry that left the field out. The fixture holds three entries
// differing only in how the child ends and in whether the entry writes the field: the quiet one, the
// killed one that says nothing, and the killed one that asks for exit 0. The decided row is the
// re-run's, whose bound is the first attempt's doubled (`RERUN_TIMEOUT_FACTOR`), so the number in
// the sentence grows with the factor and the check reads the sentence rather than the number.
{
    const silent = run([fixture('silent.plan.toml')])
    check(
        'a case the bound ended, under an entry that says nothing about the exit code, is red',
        silent.status === 1 &&
            /\[FAIL\] silent\.killed/.test(silent.output) &&
            /exited timeout after \d+ ms, and this entry says nothing about the exit code/.test(silent.output),
        silent.output,
    )
    check('the quiet entry of the same plan is still green, so the red is the killed child', /\[PASS\] silent\.quick/.test(silent.output), silent.output)
    check('an entry that writes `expect_exit` gets its own sentence for the same kill', /expected exit 0, got timeout after \d+ ms/.test(silent.output), silent.output)
}

// ---- the re-runs are test time as well ---------------------------------------------------------
//
// Two entries are ended by their 400 ms bound and each is run again with twice that, one after the
// other. The second re-run cannot start before 1600 ms of test time, so a 1500 ms cap always stops it;
// on a slow host the cap may stop an entry's first run too, so only the count of re-runs is read.
{
    const spent = run([fixture('silent.plan.toml')], { CAMEL_RUNNER_TEST_CAP_MS_FOR_SELFTEST: '1500' })
    const again = Number((/, re-run: (\d+)/.exec(spent.output) || [])[1] || 0)
    check('no case is run again once the cap is used up', again <= 1, spent.output)
}

// A run ended from outside names the cases it was in, each with the step it stood at.
{
    const at = (name, clock, more = {}) => ({ entry: { plan: { id: 'p' }, test: { name }, ...more }, clock, holdsGpuLock: more.lock === true })
    const lines = unsettledCaseLines(
        [
            at('done', { dependenciesDoneAt: 0, acquiredAt: 1 }, { settled: true }),
            at('queued', { dependenciesDoneAt: 0 }),
            at('hung', { dependenciesDoneAt: 0, probeAt: 100, preconditionAt: 200, acquiredAt: 1000 }, { lock: true }),
            at('locked', { dependenciesDoneAt: 2000 }, { lock: true })
        ],
        5000
    )
    check('an ended run names the running case and the holder of the lock, and no case that only waits', lines.join('\n') ===
        '[ENDED] p/hung: running for 4.0 s, holding the GPU case lock\n' +
        '[ENDED] p/locked: waiting to start for 3.0 s, holding the GPU case lock', lines.join('\n'))
}

fs.rmSync(install, { recursive: true, force: true })
console.log(`${checks - failed}/${checks} checks passed`)
process.exit(failed === 0 ? 0 : 1)
