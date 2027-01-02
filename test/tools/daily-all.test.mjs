// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/daily-all.mjs` on a throwaway repository with the two reading commands replaced by a stub:
 *
 *   - not due when the newest landed record is 2 hours old, even when its name carries the measured
 *     commit; due when the record is 21 hours old; the 20-hour boundary is read from the record's
 *     `measured_at`, not from a state file;
 *   - the slow pass is the whole tree at 16 jobs with the standing approval, and a capped first pass
 *     is followed by one pass naming exactly the capped entries; the second pass is the same 16 jobs;
 *   - the two passes become one table, said as two runs; cases still unrun after the second pass are
 *     named in the record and are not rows or passes;
 *   - the table and record come from `slow-reds.mjs` and compare with the previous landed table through
 *     `known-reds`: one new red, one turned-green row, unchanged reds listed as neither;
 *   - the cases only a profile build runs follow by name on a profile build and are recorded separately;
 *   - the reading writes no state file and no extra ref; a second dry-run with the same landed record
 *     is still due by that record's own time.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import {
    DEFAULT_PROFILE_COMMAND,
    DEFAULT_SLOW_COMMAND,
    dailyFilesToDrop,
    dueOf,
    mergeSlowPasses,
    profileCasesOf,
} from '../../scripts/daily-all.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..')
const TOOL = path.join(REPO_ROOT, 'scripts', 'daily-all.mjs')
const SLOW_REDS = path.join(REPO_ROOT, 'scripts', 'slow-reds.mjs')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

// `camel-remote` refuses a plan run that does not name its build, and the stub
// below stands in for it, so the real command lines are read here.
check('the slow command names the release build', / -Build release /.test(DEFAULT_SLOW_COMMAND), DEFAULT_SLOW_COMMAND)
check('the profile command names the profile build', / -Build profile /.test(DEFAULT_PROFILE_COMMAND), DEFAULT_PROFILE_COMMAND)

check('the repository\'s own plans give the follow-up cases to name', profileCasesOf(REPO_ROOT).length > 0)

function finish() {
    const failed = checks.filter((one) => !one.holds)
    for (const one of failed) {
        console.log(`FAIL  ${one.name}`)
        for (const line of String(one.detail).split('\n').filter(Boolean).slice(0, 8)) console.log(`      ${line}`)
    }
    console.log(`daily-all: ${checks.length} checks, ${failed.length} failed`)
    process.exit(failed.length === 0 ? 0 : 1)
}

function git(cwd, args, { input, env, allowFailure = false } = {}) {
    const r = spawnSync('git', ['-C', cwd, ...args], {
        encoding: 'utf8',
        input,
        env: env || process.env,
        maxBuffer: 64 * 1024 * 1024,
    })
    if (r.error || r.status !== 0) {
        if (allowFailure) return ''
        throw new Error(`git ${args.join(' ')} failed: ${String(r.stderr || r.error?.message || '').trim()}`)
    }
    return String(r.stdout || '').replace(/\r?\n+$/, '')
}

// The due test is a pure read of the record's own time, including the exact 20-hour edge.
{
    const at = Date.parse('2026-12-29T12:00:00Z')
    const record = (hours) => ({ name: '2026-12-29-daily-all-935fe06ca0.record.json', at: at - hours * 3600000 })
    check('exactly 20 hours is due', dueOf(record(20), at, 20).due === true)
    check('just under 20 hours is not due', dueOf(record(19.99), at, 20).due === false)
    check('no record is due', dueOf({ none: true }, at, 20).due === true)
}

// Retention keeps the new pair and the newest other pair, and drops the oldest until the cap holds.
{
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'daily-retain-'))
    for (const name of [
        '2026-12-27-daily-all-8826c7d331-reds.tsv',
        '2026-12-28-daily-all-deadbeef00-reds.tsv',
        '2026-12-28-daily-all-deadbeef00.record.json',
        '2026-12-29-daily-all-0123456789-reds.tsv',
        '2026-12-29-daily-all-0123456789.record.json',
    ]) fs.writeFileSync(path.join(scratch, name), '')
    const dropped = dailyFilesToDrop(scratch, '2026-12-29-daily-all-0123456789-reds.tsv', 301, 300)
    check(
        'retention drops the oldest pair first and keeps the new pair and the newest previous pair',
        JSON.stringify(dropped.drop) === JSON.stringify(['2026-12-27-daily-all-8826c7d331-reds.tsv']) && dropped.count === 300,
        JSON.stringify(dropped),
    )
    const tight = dailyFilesToDrop(scratch, '2026-12-29-daily-all-0123456789-reds.tsv', 303, 300)
    check(
        'when still over the cap, the newest previous pair is dropped after the older one',
        tight.drop.includes('2026-12-27-daily-all-8826c7d331-reds.tsv') &&
            tight.drop.includes('2026-12-28-daily-all-deadbeef00-reds.tsv') &&
            tight.drop.includes('2026-12-28-daily-all-deadbeef00.record.json') &&
            !tight.drop.includes('2026-12-29-daily-all-0123456789.record.json') &&
            tight.count === 300,
        JSON.stringify(tight),
    )
    fs.rmSync(scratch, { recursive: true, force: true })
}

// A small unit of the merge: a second pass replaces only the capped entries it ran; a capped row the
// second pass could not run stays unrun; the first pass's judged rows keep their places.
{
    const first = {
        test_timings: [
            { plan: 'p', test: 'a', status: 'fail', tier: 'slow' },
            { plan: 'p', test: 'c', status: 'capped', tier: 'slow' },
            { plan: 'p', test: 'd', status: 'capped', tier: 'slow' },
        ],
        summary: { cappedRows: [{ plan: 'p', name: 'p/c' }, { plan: 'p', name: 'p/d' }] },
    }
    const second = {
        test_timings: [
            { plan: 'p', test: 'c', status: 'pass', tier: 'slow' },
            { plan: 'p', test: 'd', status: 'capped', tier: 'slow' },
        ],
        summary: { cappedRows: [{ plan: 'p', name: 'p/d' }] },
    }
    const merged = mergeSlowPasses(first, second)
    check(
        'the merged reading keeps judged rows, takes the rerun row, and leaves the still-capped one unrun',
        merged.test_timings.map((r) => `${r.plan}/${r.test}:${r.status}`).join(',') === 'p/a:fail,p/c:pass' &&
            JSON.stringify(merged.unrun_after_second_run) === JSON.stringify(['p/d']) &&
            merged.summary.fail === 1 && merged.summary.pass === 1 && merged.summary.capped === 1,
        JSON.stringify({ rows: merged.test_timings, unrun: merged.unrun_after_second_run, summary: merged.summary }),
    )
}

// ---- the throwaway repository: a clean measured tip, a previous landed pair, and a fresh landed record
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'daily-all-'))
const wt = path.join(scratch, 'wt')
const reports = path.join(wt, 'internal', 'reports')
fs.mkdirSync(reports, { recursive: true })
git(wt, ['init', '--quiet', '-b', 'main'])
git(wt, ['config', 'user.name', 'daily-test'])
git(wt, ['config', 'user.email', 'daily-test@example.invalid'])
git(wt, ['config', 'core.autocrlf', 'false'])
fs.writeFileSync(path.join(wt, 'seed.txt'), 'seed\n')
// The cases the profile follow-up names are read from the measured tree's own plans.
const planFile = (kind, name, text) => {
    fs.mkdirSync(path.join(wt, 'test', 'plans', kind), { recursive: true })
    fs.writeFileSync(path.join(wt, 'test', 'plans', kind, `${name}.plan.toml`), text)
}
planFile('feat', 'mixed', [
    'id = "mixed"', 'tier = "fast"',
    '[[tests]]', 'name = "counts"', 'build = ["profile"]',
    '[[tests]]', 'name = "both"', 'build = ["release", "profile"]',
    '[[tests]]', 'name = "plain"',
    '[[tests]]', 'name = "device"', 'skip_unless = ["node", "test/tools/have-cuda-device.mjs", "0", "--profile"]',
    '[[tests]]', 'name = "device_plain"', 'skip_unless = ["node", "test/tools/have-cuda-device.mjs", "0"]', '',
].join('\n'))
planFile('feat', 'whole', ['id = "whole"', 'tier = "slow"', 'build = ["profile"]', '[[tests]]', 'name = "inherits"', ''].join('\n'))
// An entry that names its back ends runs under the copy's name, which only the runner knows.
planFile('feat', 'copies', ['id = "copies"', 'tier = "fast"', '[[tests]]', 'name = "waits"', 'build = ["profile"]', 'backends = ["prl"]', '[[tests]]', 'name = "waits.release"', 'build = ["release"]', ''].join('\n'))
const listed = {
    mixed: ['counts', 'both', 'plain', 'device', 'device_plain'],
    whole: ['inherits'],
    copies: ['waits.prl', 'waits.release'],
}
const listing = Object.entries(listed).flatMap(([plan, names]) =>
    names.map((name) => JSON.stringify({ name: `${plan}/${name}`, plan: `test/plans/feat/${plan}.plan.toml` }))).join('\n')
fs.mkdirSync(path.join(wt, 'test', 'tools'), { recursive: true })
fs.writeFileSync(path.join(wt, 'test', 'tools', 'run-tests.mjs'), `if (process.argv.includes('--list-cases')) console.log(${JSON.stringify(listing)})\n`)
planFile('stress', 'left_out', ['id = "stress.left_out"', 'tier = "slow"', 'build = ["profile"]', '[[tests]]', 'name = "stress_counts"', ''].join('\n'))
git(wt, ['add', '.'])
git(wt, ['commit', '--quiet', '-m', 'seed'])
const tip = git(wt, ['rev-parse', 'HEAD'])

const nowIso = '2026-12-29T12:00:00Z'
const nowMs = Date.parse(nowIso)
const oldIso = new Date(nowMs - 21 * 3600 * 1000).toISOString()
const freshIso = new Date(nowMs - 2 * 3600 * 1000).toISOString()
const oldRecordName = '2026-12-28-daily-all-deadbeef00.record.json'
const oldTableName = '2026-12-28-daily-all-deadbeef00-reds.tsv'
const freshRecordName = '2026-12-29-daily-all-935fe06ca0.record.json'

const previousTable = [
    '# tree: tree deadbeef00, named | 2026-12-28 12:00 (+08:00) | host old-host | -Jobs 16 | tier slow | wall_ms 1 | run old | build release',
    '# approved by: D-1216-30',
    '# 2 failed in this layer; class: assertion 2',
    '# family: q 2',
    '# plan\ttest\tclass\tevidence\tfamily\ttier',
    'q\tgone\tassertion\told failure one\tq\tslow',
    'q\tkept\tassertion\told failure two\tq\tslow',
    '',
].join('\n')
const oldRecord = JSON.stringify({ kind: 'daily-all', date: '2026-12-28', measured_at: oldIso, tip: 'deadbeef00' })

function makeRef(ref, files, parent) {
    const index = path.join(scratch, `index-${ref.replace(/[^A-Za-z0-9]/g, '-')}`)
    const env = { ...process.env, GIT_INDEX_FILE: index }
    try {
        git(wt, ['read-tree', parent], { env })
        for (const [file, text] of Object.entries(files)) {
            const blob = git(wt, ['hash-object', '-w', '--stdin'], { input: text, env })
            git(wt, ['update-index', '--add', '--cacheinfo', `100644,${blob},${file}`], { env })
        }
        const tree = git(wt, ['write-tree'], { env })
        const commit = git(wt, ['commit-tree', tree, '-p', parent, '-m', `records ${ref}`], { env })
        git(wt, ['update-ref', `refs/heads/${ref}`, commit])
    } finally {
        fs.rmSync(index, { force: true })
    }
}

makeRef('records-old', {
    [`internal/reports/${oldTableName}`]: previousTable,
    [`internal/reports/${oldRecordName}`]: oldRecord,
}, tip)
makeRef('records-fresh', {
    [`internal/reports/${freshRecordName}`]: JSON.stringify({
        kind: 'daily-all',
        date: '2026-12-29',
        measured_at: freshIso,
        tip: '935fe06ca0',
        new_reds: 0,
        new_red_names: [],
    }),
}, tip)

// The stub reading command: it writes a summary where `camel-remote` would put the fetched one, prints
// the run name and host as the real tool does, and records every call's arguments. Its two slow calls
// are the capped first pass and the named second pass; the third call is the profile follow-up.
const callsFile = path.join(scratch, 'calls.jsonl')
const stub = path.join(scratch, 'stub-reading.mjs')
fs.writeFileSync(stub, String.raw`
import fs from 'node:fs'
import path from 'node:path'

const [kind, worktree, ...rest] = process.argv.slice(2)
const calls = fs.existsSync(process.env.DAILY_TEST_CALLS)
    ? fs.readFileSync(process.env.DAILY_TEST_CALLS, 'utf8').split('\n').filter(Boolean).length
    : 0
fs.appendFileSync(process.env.DAILY_TEST_CALLS, JSON.stringify({ kind, args: rest }) + '\n')
const slowCalls = fs.existsSync(process.env.DAILY_TEST_CALLS)
    ? fs.readFileSync(process.env.DAILY_TEST_CALLS, 'utf8').split('\n').filter((line) => line.includes('"kind":"slow"')).length
    : 0
const run = kind === 'profile'
    ? '20261229_150000_3_aaa3'
    : (slowCalls === 1 ? '20261229_150000_1_aaa1' : '20261229_150000_2_aaa2')
const tip = process.env.DAILY_TEST_TIP
const summaryFile = path.join(worktree, 'test', 'results', 'fetched', run, 'summary.json')
fs.mkdirSync(path.dirname(summaryFile), { recursive: true })

function slowRow(plan, test, status, cpu) {
    return {
        plan,
        plan_path: 'test/plans/test.plan.toml',
        test,
        tier: 'slow',
        status,
        cpu_ms: cpu,
        wall_ms: cpu + 1,
        ...(status === 'fail' ? { red_reason: 'assertion failed: expected 1, got 2', first_failure: 'expected 1, got 2' } : {}),
    }
}

function summary(rows, cappedRows) {
    return {
        generated_at: process.env.DAILY_TEST_NOW,
        build: 'release',
        tier: 'slow',
        jobs: 16,
        approved_by: 'D-1216-30',
        wall_ms: 12345,
        build_seconds: 100,
        test_seconds: 1200,
        host: 'daily-test-host',
        reading_record: { commit: tip, mode: 'named', backends: ['fvm'], cases: 'whole' },
        test_timings: rows,
        summary: {
            pass: rows.filter((r) => r.status === 'pass').length,
            fail: rows.filter((r) => r.status === 'fail').length,
            skip: rows.filter((r) => r.status === 'skip').length,
            xfail: 0,
            capped: cappedRows.length,
            cappedRows,
        },
    }
}

let doc
if (kind === 'profile') {
    const entries = String(rest[0] || '').split(',').filter(Boolean)
    doc = summary(entries.map((entry, i) => ({
        plan: 'gpu.profile',
        plan_path: 'test/plans/gpu/profile.plan.toml',
        test: entry,
        tier: 'slow',
        status: entry === 'device' ? 'fail' : 'pass',
        cpu_ms: 5 + i,
        wall_ms: 6 + i,
        ...(entry === 'device' ? { red_reason: 'profile-only assertion failed' } : {}),
    })), [])
} else if (rest.includes('-Entry')) {
    const names = String(rest[rest.indexOf('-Entry') + 1] || '').split(',').filter(Boolean)
    doc = summary(names.map((name) => {
        const [plan, test] = name.split('/')
        return slowRow(plan, test, test === 'd' ? 'capped' : 'pass', 10)
    }), names.filter((name) => name.endsWith('/d')).map((name) => ({ plan: name.split('/')[0], name })))
} else {
    const rows = [
        slowRow('p', 'a', 'fail', 9999),
        slowRow('q', 'kept', 'fail', 9000),
        slowRow('p', 'b', 'pass', 3),
    ]
    for (let i = 0; i < 25; i += 1) rows.push(slowRow('p', 'cpu' + i, 'pass', 1000 + i))
    rows.push(slowRow('p', 'c', 'capped', 2), slowRow('p', 'd', 'capped', 1))
    doc = summary(rows, [{ plan: 'p', name: 'p/c' }, { plan: 'p', name: 'p/d' }])
}
fs.writeFileSync(summaryFile, JSON.stringify(doc, null, 2) + '\n')
process.stdout.write('[camel-remote] run name: ' + run + '\nHOST_NAME=daily-test-host\n')
// As the real tool does: a run with a red case ends with 1.
process.exitCode = doc.summary.fail > 0 ? 1 : 0
`)

const slowCommand = `node "${stub}" slow "{worktree}" {entries}`
const profileCommand = `node "${stub}" profile "{worktree}" "{profileEntries}"`
const env = { ...process.env, DAILY_TEST_CALLS: callsFile, DAILY_TEST_TIP: tip, DAILY_TEST_NOW: nowIso }

function runDaily(ref, extra = []) {
    return spawnSync(process.execPath, [
        TOOL,
        '--worktree', wt,
        '--records-ref', `refs/heads/${ref}`,
        '--no-fetch',
        '--no-land',
        '--out-dir', reports,
        '--log-dir', path.join(scratch, 'logs', ref),
        '--now', nowIso,
        '--slow-command', slowCommand,
        '--profile-command', profileCommand,
        '--slow-reds-script', SLOW_REDS,
        ...extra,
    ], { encoding: 'utf8', env, cwd: REPO_ROOT, maxBuffer: 64 * 1024 * 1024 })
}

function calls() {
    if (!fs.existsSync(callsFile)) return []
    return fs.readFileSync(callsFile, 'utf8').split('\n').filter(Boolean).map((line) => JSON.parse(line))
}

// 1. Fresh landed record, in a name that carries the measured commit: no reading starts.
{
    const result = runDaily('records-fresh')
    check('a fresh commit-suffixed daily-all record makes the reading not due', result.status === 0 && /not due/.test(result.stdout), result.stdout + result.stderr)
    check('a reading that is not due runs no slow pass and no profile pass', calls().length === 0, JSON.stringify(calls()))
}

// 2. A 21-hour-old landed record: the reading is due and runs everything.
{
    const result = runDaily('records-old')
    check('a daily-all record older than 20 hours starts the reading', result.status === 0 && /due:/.test(result.stdout), result.stdout + result.stderr)
    const made = calls()
    const slow = made.filter((one) => one.kind === 'slow')
    const profile = made.filter((one) => one.kind === 'profile')
    check('the reading made two slow passes and one profile pass', slow.length === 2 && profile.length === 1, JSON.stringify(made.map((one) => [one.kind, one.args])))
    check(
        'the first slow pass names no entry, and the second names exactly the capped entries',
        !slow[0].args.includes('-Entry') &&
            JSON.stringify(slow[1].args.slice(slow[1].args.indexOf('-Entry'))) === JSON.stringify(['-Entry', 'p/c,p/d']),
        JSON.stringify(slow.map((one) => one.args)),
    )
    check(
        'the profile follow-up names exactly the cases the plans give to the profile build alone',
        profile.length === 1 && profile[0].args[0] === 'counts,device,inherits,waits.prl',
        JSON.stringify(profile[0]?.args),
    )

    const pad = (n) => String(n).padStart(2, '0')
    const d = new Date(nowMs)
    const expectedTable = `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}-daily-all-${tip.slice(0, 10)}-reds.tsv`
    const tableFile = path.join(reports, expectedTable)
    check('the table is named after the measured commit and the record beside it is written', fs.existsSync(tableFile) && fs.existsSync(tableFile.replace(/-reds\.tsv$/, '.record.json')))
    const table = fs.existsSync(tableFile) ? fs.readFileSync(tableFile, 'utf8') : ''
    const body = table.split('\n').filter((line) => line && !line.startsWith('#'))
    check(
        'the table says it is a two-pass reading and names both runs',
        table.includes('# two-pass reading') && table.includes('# run 1 20261229_150000_1_aaa1') && table.includes('# run 2 20261229_150000_2_aaa2'),
        table.split('\n').slice(0, 8).join('\n'),
    )
    check(
        'the table carries only the failed slow rows, and a capped row is not one of them',
        body.length === 2 && body.some((line) => line.startsWith('p\ta\t')) && body.some((line) => line.startsWith('q\tkept\t')) &&
            !body.some((line) => line.includes('p/c') || line.includes('p/d') || line.includes('device')),
        body.join('\n'),
    )
    check(
        'the new red and the turned-green row are said against the previous landed table',
        /# new since 2026-12-28-daily-all-deadbeef00-reds\.tsv: 1 of 2/.test(table) &&
            /# new\tp\ta\t/.test(table) &&
            /# turned green since 2026-12-28-daily-all-deadbeef00-reds\.tsv: 1/.test(table) &&
            /# turned-green\tq\tgone/.test(table),
        table.split('\n').filter((line) => /new|green|failed in this layer/.test(line)).join('\n'),
    )
    check('the profile follow-up is a separate section, not rows of the slow table', /# profile follow-up: 4 named case\(s\)/.test(table) && /# profile\tfail\tgpu\.profile\tdevice/.test(table))

    const recordFile = tableFile.replace(/-reds\.tsv$/, '.record.json')
    let record = null
    try {
        record = JSON.parse(fs.readFileSync(recordFile, 'utf8'))
    } catch (error) {
        check('the record is readable JSON', false, String(error))
    }
    if (record) {
        check(
            'the record merges the two passes and names the case still unrun after the second',
            record.run === '20261229_150000_1_aaa1+20261229_150000_2_aaa2' &&
                Array.isArray(record.passes) && record.passes.length === 2 &&
                record.passes[0].run === '20261229_150000_1_aaa1' && record.passes[1].run === '20261229_150000_2_aaa2' &&
                JSON.stringify(record.unrun_after_second_run) === JSON.stringify(['p/d']) &&
                record.passes[0].capped === 2 && record.passes[1].capped === 1,
            JSON.stringify({ run: record.run, passes: record.passes?.map((p) => p.run), unrun: record.unrun_after_second_run, summary: record.summary }),
        )
        check(
            'the record compares against the previous pair, with one new red, one turned green, and the unchanged red in neither',
            record.new_reds === 1 && JSON.stringify(record.new_red_names) === JSON.stringify(['p\ta']) &&
                record.turned_green === 1 && JSON.stringify(record.turned_green_names) === JSON.stringify(['q\tgone']) &&
                record.comparison?.with === '2026-12-28-daily-all-deadbeef00-reds.tsv',
            JSON.stringify({ new: record.new_red_names, green: record.turned_green_names, comparison: record.comparison }),
        )
        check(
            'the record keeps the top 20 CPU cases from the pass, highest first',
            Array.isArray(record.passes?.[0]?.cpu_top) && record.passes[0].cpu_top.length === 20 &&
                record.passes[0].cpu_top[0].test === 'a' && record.passes[0].cpu_top[1].test === 'kept' &&
                record.passes[0].cpu_top[19].test === 'cpu7',
            JSON.stringify(record.passes?.[0]?.cpu_top?.map((one) => one.test)),
        )
        check(
            'the record carries the profile follow-up as its own object with the single profile failure',
            record.profile?.entries?.length === 4 && record.profile?.results?.length === 4 &&
                record.profile.results.filter((one) => one.status === 'fail').length === 1 &&
                record.profile.results.find((one) => one.status === 'fail')?.test === 'device' &&
                record.profile.error === null,
            JSON.stringify({ entries: record.profile?.entries?.length, results: record.profile?.results, error: record.profile?.error }),
        )
    }

    // The record's own time, not a file this run wrote, is the clock: a dry-run with the same landed
    // record is still due, and no extra branch/state was created.
    const before = calls().length
    const again = runDaily('records-old', ['--dry-run'])
    check(
        'a second call with the same landed record is still due by that record, with no state file',
        again.status === 0 && /due:/.test(again.stdout) && calls().length === before,
        again.stdout + again.stderr,
    )
    // A run that ended earlier becomes the first pass without being run again; only what it left is.
    const earlier = path.join(scratch, 'earlier-reports')
    const taken = runDaily('records-old', ['--slow-run', '20261229_150000_1_aaa1', '--out-dir', earlier])
    const after = calls().slice(before)
    const recordName = fs.existsSync(earlier) ? fs.readdirSync(earlier).find((name) => name.endsWith('.record.json')) : null
    const earlierRecord = recordName ? JSON.parse(fs.readFileSync(path.join(earlier, recordName), 'utf8')) : null
    check(
        'an earlier run is recorded with its own time, and only its capped cases are run',
        taken.status === 0 && after.filter((one) => one.kind === 'slow').every((one) => one.args.includes('-Entry')) &&
            earlierRecord?.passes?.[0]?.run === '20261229_150000_1_aaa1' &&
            Date.parse(earlierRecord.passes[0].ended_at) === Date.parse(nowIso) && earlierRecord.passes[0].duration_seconds === 12.3,
        taken.stdout + taken.stderr + JSON.stringify(earlierRecord?.passes?.[0]),
    )
    const refs = git(wt, ['for-each-ref', '--format=%(refname)', 'refs/heads'])
    check(
        'the reading leaves no extra ref when it does not land',
        refs.split('\n').filter(Boolean).sort().join(',') === 'refs/heads/main,refs/heads/records-fresh,refs/heads/records-old',
        refs,
    )
    const rootEntries = fs.readdirSync(wt).sort()
    check(
        'the reading leaves no state file beside the table: only the fixture and its fetched summary remain',
        JSON.stringify(rootEntries) === JSON.stringify(['.git', 'internal', 'seed.txt', 'test']) ||
            (rootEntries.includes('test') && !rootEntries.some((name) => /state|daily-all\.json|lane-state/i.test(name))),
        JSON.stringify(rootEntries),
    )
}

fs.rmSync(scratch, { recursive: true, force: true })
finish()
