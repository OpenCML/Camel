#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The whole-tree daily reading of the slow layer, after a promotion has published.
//
// One script owns the whole reading: whether it is due, the two slow passes the 30-minute test-time
// cap can need, the cases that only a profile build can run, the red table and its
// record, and landing the pair on integration. `promote.mjs` only starts this script after a
// successful publish; a script that cannot start costs the promotion one log line and nothing else.
//
// "Due" is read from the daily-all records already on integration, never from a file this script
// keeps: the newest record's name and the time inside it are the clock. No record, or one measured
// 20 hours ago or longer, starts a reading; a newer one makes this call a no-op.
//
// The slow reading is the whole plan tree at `-Tier slow -Backends fvm -Build release`,
// the build the promotion's readings use, made in the checkout it is given, with concurrency 16 and the standing approval, no stress
// plans. If the runner's 30-minute test-time cap leaves
// cases unrun, the next pass names exactly those entries, at 16 jobs, on the same commit. The two
// passes are one table and one record, said as two runs; what the second pass still cannot run is
// named individually in the record and is not a pass. The cases whose plan asks for the profile build
// and no other follow by name on that build; they are read from the plans of the measured commit, so
// a case declared there is run here without being listed anywhere else.
//
// The table and record are written by `scripts/slow-reds.mjs`; the comparison (`slow-reds` plus
// `known-reds`) names the new reds and the turned-green rows. The files are committed above the
// measured commit on a record branch and landed on integration as a records-only merge, with the
// same landing helper the promotion uses. If the integration tip does not carry the measured commit
// yet, or the landing is refused, the branch is left standing and the line says so.
//
// Usage:
//   node scripts/daily-all.mjs [--worktree <dir>] [--tip <sha>] [--out-dir <dir>]
//                              [--log-dir <dir>] [--now <iso>] [--min-hours 20]
//                              [--remote origin] [--records-ref origin/integration] [--no-fetch]
//                              [--no-profile] [--no-land] [--dry-run] [--verbose]
//
// Exit codes: 0 the reading is not due, or it ran and wrote its table; 2 the reading could not be
// made (the reason is one line on stderr). A failed profile follow-up is recorded and said, but does
// not throw away the slow reading.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'
import { splitCommand } from './lib/job.mjs'
import { fetchedSince, hostNameOfLog, runNameOfLog, summaryOfRun } from './lib/fetched.mjs'
import { DAILY_RECORD, DAILY_REDS_TABLE, newestDailyRecord, recordNameOf } from './lib/known-reds.mjs'
import { landRecords, mergeRecordsOntoTip } from './lib/records-landing.mjs'
import { excludedFromWholeTree } from '../test/tools/plan-kinds.mjs'
import { parseTomlFile } from '../test/tools/toml-lite.mjs'

/** How long a daily record may stand before another reading is due. */
export const DEFAULT_MIN_HOURS = 20

/** The owner's standing approval for the whole-tree slow reading. */
export const DEFAULT_APPROVED_BY = 'D-1216-30'

export const DEFAULT_JOBS = 16

/**
 * The cases under `worktree`'s plans that only a profile build runs: the entry, or its plan when the
 * entry says nothing, declares `build = ["profile"]`, or its device question asks for a profile
 * build (`have-cuda-device.mjs ... --profile`). A whole-tree release reading skips them, so
 * the follow-up names them. Kinds and layers the whole-tree reading leaves out are left out here too.
 *
 * The names are the runner's own (`--list-cases`): an entry that names its back ends runs as one
 * copy per back end, `<entry>.<back end>`, and the runner refuses a whole run over one name no case has.
 */
export function profileCasesOf(worktree) {
    const root = path.join(worktree, 'test', 'plans')
    const wanted = []
    const walk = (dir) => {
        for (const one of fs.readdirSync(dir, { withFileTypes: true })) {
            const file = path.join(dir, one.name)
            if (one.isDirectory()) {
                walk(file)
                continue
            }
            if (!one.name.endsWith('.plan.toml') || excludedFromWholeTree(file, root)) continue
            const plan = parseTomlFile(file)
            const written = new Set((plan.tests ?? []).map((entry) => entry.name))
            for (const entry of plan.tests ?? []) {
                const tier = entry.tier ?? plan.tier
                if (tier !== 'fast' && tier !== 'slow') continue
                const build = [entry.build ?? plan.defaults?.build ?? plan.build ?? []].flat()
                const question = [entry.skip_unless ?? plan.defaults?.skip_unless ?? []].flat()
                if ((build.length === 1 && build[0] === 'profile') || question.includes('--profile')) {
                    wanted.push({ plan: path.relative(worktree, file).replace(/\\/g, '/'), name: entry.name, written })
                }
            }
        }
    }
    if (fs.existsSync(root)) walk(root)
    if (wanted.length === 0) return []
    const casesOfPlan = new Map()
    for (const row of listedCases(worktree)) {
        const names = casesOfPlan.get(row.plan) ?? []
        names.push(row.name.slice(row.name.indexOf('/') + 1))
        casesOfPlan.set(row.plan, names)
    }
    const names = new Set()
    for (const { plan, name, written } of wanted) {
        for (const one of casesOfPlan.get(plan) ?? []) {
            const copy = one.startsWith(`${name}.`) && !one.slice(name.length + 1).includes('.') && !written.has(one)
            if (one === name || copy) names.add(one)
        }
    }
    return [...names].sort()
}

/** The cases the runner of `worktree` has in the fast and slow layers of a profile build. */
function listedCases(worktree) {
    const runner = path.join(worktree, 'test', 'tools', 'run-tests.mjs')
    const listed = spawnSync(process.execPath, [runner, 'test/plans', '--tier', 'fast,slow', '--build', 'profile', '--list-cases'], {
        cwd: worktree, encoding: 'utf8', maxBuffer: 128 * 1024 * 1024,
    })
    if (listed.status !== 0) {
        throw new Error(`the runner could not list the profile cases: ${String(listed.stderr || listed.error?.message || '').trim().split(/\r?\n/)[0] || `exit ${listed.status}`}`)
    }
    return listed.stdout.split(/\r?\n/).filter((line) => line.startsWith('{')).map((line) => JSON.parse(line))
}

export const DEFAULT_SLOW_COMMAND =
    'pwsh -NoProfile -File "{worktree}/internal/tools/camel-remote.ps1" -Path "{worktree}" ' +
    '-Plan test/plans -Tier slow -Backends fvm -Build release -SlotWaitSeconds 3600 -ApprovedBy {approvedBy} -Jobs {jobs} ' +
    '-FetchFile summary.json -FromThisRun {entries}'

export const DEFAULT_PROFILE_COMMAND =
    'pwsh -NoProfile -File "{worktree}/internal/tools/camel-remote.ps1" -Path "{worktree}" ' +
    '-Plan test/plans -Tier fast,slow -Build profile -SlotWaitSeconds 3600 -ApprovedBy {approvedBy} -Jobs {jobs} ' +
    '-Entry "{profileEntries}" -FetchFile summary.json -FromThisRun'

const USAGE = [
    'Usage: node scripts/daily-all.mjs [options]',
    '  --worktree <dir>       the checkout at the published commit (default: the repository this script is in)',
    '  --tip <sha>            the commit the reading names (default: HEAD of --worktree; must agree with it)',
    '  --out-dir <dir>        where the table and record go (default: <worktree>/internal/reports)',
    '  --log-dir <dir>        where pass logs and the merged summary go (default: under the temp directory)',
    '  --now <iso>            the clock for the due test and the record time (default: now)',
    '  --min-hours <n>        hours a daily record stands before the next reading (default: 20)',
    '  --remote <name>        the git remote (default: origin)',
    '  --records-ref <ref>    the ref the landed records are read from (default: <remote>/integration)',
    '  --no-fetch             do not fetch the remote before reading the records; tests and offline runs',
    '  --no-profile           skip the cases only a profile build runs',
    '  --no-land              write the table and record but do not commit, push or land them',
    '  --dry-run              decide whether the reading is due and stop; write nothing',
    '  --verbose              print each pass\'s output as it is read',
    '  --slow-run <name>      read this already fetched run as the first slow pass instead of running it',
    '  --slow-command <c>     the slow-pass command; {worktree}, {jobs}, {entries}, {approvedBy}, {repo}, {remote} and {sha}',
    '  --profile-command <c>  the profile follow-up command; {worktree}, {jobs}, {profileEntries}, {approvedBy}, {repo}, {remote} and {sha}',
    '  --profile-entries <a,b>  the profile case names (default: every case whose plan asks for the profile build alone)',
    '  --slow-reds-script <path>  the slow-reds writer (default: <worktree>/scripts/slow-reds.mjs)',
    '  --record-branch <name> the record branch to commit on (default: record/daily-all-<date>-<sha12>-<run>)',
    '  --help                 print this text',
].join('\n')

function fill(template, values) {
    return String(template).replace(/\{([A-Za-z0-9_]+)\}/g, (whole, key) =>
        Object.prototype.hasOwnProperty.call(values, key) ? String(values[key]) : whole)
}

function parseArgs(argv) {
    const args = {
        worktree: null,
        tip: null,
        outDir: null,
        logDir: null,
        now: null,
        minHours: DEFAULT_MIN_HOURS,
        remote: 'origin',
        recordsRef: null,
        noFetch: false,
        noProfile: false,
        noLand: false,
        dryRun: false,
        verbose: false,
        slowRun: null,
        slowCommand: DEFAULT_SLOW_COMMAND,
        profileCommand: DEFAULT_PROFILE_COMMAND,
        profileEntries: null,
        slowRedsScript: null,
        recordBranch: null,
        jobs: DEFAULT_JOBS,
        approvedBy: DEFAULT_APPROVED_BY,
    }
    for (let i = 0; i < argv.length; i += 1) {
        const a = argv[i]
        const next = () => {
            const v = argv[++i]
            if (v === undefined) throw new Error(`${a} needs a value`)
            return v
        }
        switch (a) {
            case '--worktree': args.worktree = next(); break
            case '--tip': args.tip = next(); break
            case '--out-dir': args.outDir = next(); break
            case '--log-dir': args.logDir = next(); break
            case '--now': args.now = next(); break
            case '--min-hours': args.minHours = Number(next()); break
            case '--jobs': args.jobs = Number(next()); break
            case '--approved-by': args.approvedBy = next(); break
            case '--remote': args.remote = next(); break
            case '--records-ref': args.recordsRef = next(); break
            case '--no-fetch': args.noFetch = true; break
            case '--no-profile': args.noProfile = true; break
            case '--no-land': args.noLand = true; break
            case '--dry-run': args.dryRun = true; break
            case '--verbose': args.verbose = true; break
            case '--slow-run': args.slowRun = next(); break
            case '--slow-command': args.slowCommand = next(); break
            case '--profile-command': args.profileCommand = next(); break
            case '--profile-entries': args.profileEntries = next().split(',').map((one) => one.trim()).filter(Boolean); break
            case '--slow-reds-script': args.slowRedsScript = next(); break
            case '--record-branch': args.recordBranch = next(); break
            case '--help': case '-h': args.help = true; break
            default: throw new Error(`unknown argument: ${a}`)
        }
    }
    if (!args.help && (!Number.isFinite(args.minHours) || args.minHours <= 0)) throw new Error('--min-hours must be a positive number')
    if (!args.help && (!Number.isFinite(args.jobs) || args.jobs < 1)) throw new Error('--jobs must be a positive integer')
    return args
}

export function dueOf(latest, nowMs, minHours) {
    if (!latest || latest.none) return { due: true, why: 'no daily-all record is on the records ref' }
    if (latest.at === null || latest.at === undefined) {
        return { due: true, why: `the newest daily-all record ${latest.name} carries no readable time` }
    }
    const ageMinutes = Math.round((nowMs - latest.at) / 60000)
    const due = (nowMs - latest.at) / 3600000 >= minHours
    return {
        due,
        ageMinutes,
        why: due
            ? `the newest daily-all record ${latest.name} was measured ${(ageMinutes / 60).toFixed(1)} h ago (>= ${minHours} h)`
            : `the newest daily-all record ${latest.name} was measured ${(ageMinutes / 60).toFixed(1)} h ago (< ${minHours} h)`,
    }
}

function git(cwd, args, allowFailure = false) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', maxBuffer: 128 * 1024 * 1024 })
    if (run.error || run.status !== 0) {
        if (allowFailure) return { ok: false, stdout: '', stderr: String(run.stderr || run.error?.message || '') }
        throw new Error(`git ${args.join(' ')} failed: ${String(run.stderr || run.error?.message || '').trim().split(/\r?\n/)[0]}`)
    }
    return { ok: true, stdout: String(run.stdout || ''), stderr: String(run.stderr || '') }
}

function gitLine(cwd, args, allowFailure = false) {
    const run = git(cwd, args, allowFailure)
    return run.ok ? run.stdout.trim() : ''
}

function namesUnder(worktree, ref) {
    const listed = gitLine(worktree, ['ls-tree', '--name-only', ref, 'internal/reports/'])
    return listed.split(/\r?\n/).map((line) => line.trim()).filter(Boolean).map((line) => path.posix.basename(line))
}

function readRecordFromRef(worktree, ref, name) {
    const text = gitLine(worktree, ['show', `${ref}:internal/reports/${name}`])
    return JSON.parse(text)
}

/** The newest daily-all record on `ref`, read by the name and the time the record carries. */
export function latestRecordOf(worktree, ref) {
    const names = namesUnder(worktree, ref).filter((name) => DAILY_RECORD.test(name))
    return newestDailyRecord({ names, read: (name) => readRecordFromRef(worktree, ref, name) })
}

/** The newest daily red table on `ref` other than `avoidName`; null when there is none. */
function latestTableOf(worktree, ref, avoidName) {
    const names = namesUnder(worktree, ref)
        .filter((name) => DAILY_REDS_TABLE.test(name) && name !== avoidName)
        .sort((a, b) => b.localeCompare(a))
    for (const name of names) {
        const text = gitLine(worktree, ['show', `${ref}:internal/reports/${name}`], true)
        if (text) return { name, text }
    }
    return null
}

function readTableAndRecordFromRef(worktree, ref, name) {
    const table = gitLine(worktree, ['show', `${ref}:internal/reports/${name}`], true)
    if (!table) return null
    const recordName = recordNameOf(name)
    const record = recordName ? gitLine(worktree, ['show', `${ref}:internal/reports/${recordName}`], true) : ''
    return { name, table, recordName: record ? recordName : null, record: record || null }
}

function countByStatus(rows) {
    const counts = { pass: 0, fail: 0, skip: 0, xfail: 0, capped: 0, notcomparable: 0, notrun: 0, other: 0 }
    for (const row of rows) {
        const status = String(row.status || '')
        counts[Object.prototype.hasOwnProperty.call(counts, status) ? status : 'other'] += 1
    }
    return counts
}

function cpuTop(rows, count = 20) {
    return rows
        .filter((row) => Number.isFinite(Number(row.cpu_ms)))
        .slice()
        .sort((a, b) => Number(b.cpu_ms) - Number(a.cpu_ms))
        .slice(0, count)
        .map((row) => ({
            plan: row.plan,
            test: row.test,
            status: row.status,
            cpu_ms: Number(row.cpu_ms),
            wall_ms: Number.isFinite(Number(row.wall_ms)) ? Number(row.wall_ms) : null,
        }))
}

function entryNameOfCapped(row) {
    const name = String(row && row.name ? row.name : '')
    if (name.includes('/')) return name
    return `${row && row.plan ? row.plan : ''}/${name}`.replace(/^\/+/, '')
}

/** The cases a summary's 30-minute cap left unrun, as the runner lists them for `--entry`. */
function unrunOf(summary) {
    const listed = summary?.summary?.cappedRows
    if (Array.isArray(listed) && listed.length > 0) {
        return { names: listed.map(entryNameOfCapped).filter(Boolean), capped: listed.length }
    }
    const rows = Array.isArray(summary?.test_timings) ? summary.test_timings : []
    const names = rows.filter((row) => row.status === 'capped').map((row) => `${row.plan}/${row.test}`)
    if (names.length > 0) return { names, capped: names.length }
    const count = Number(summary?.capped_unrun ?? summary?.summary?.capped ?? 0)
    return { names: [], capped: count > 0 ? count : 0 }
}

function summaryPathFor(worktree, output, startedMs) {
    const run = runNameOfLog(output)
    const named = summaryOfRun(worktree, run)
    if (named) return { run, path: named }
    const fallback = fetchedSince(worktree, 'summary.json', startedMs)
    return { run: run || (fallback ? path.basename(path.dirname(fallback)) : ''), path: fallback }
}

function readSummary(file) {
    const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    if (!Array.isArray(doc.test_timings)) throw new Error(`the summary at ${file} has no test_timings[]`)
    return doc
}

function logTail(output, lines = 40) {
    const all = String(output || '').trim().split(/\r?\n/)
    return all.slice(-lines).join('\n')
}

/**
 * Runs one reading command and returns the run it named, its summary, and the two clocks. The output
 * is kept in the pass log; the console gets progress and a tail on failure, not the whole transcript.
 */
function runReading({ label, command, values, worktree, logDir, timeoutSeconds, verbose }) {
    const line = fill(command, values)
    const [program, ...args] = splitCommand(line)
    if (!program) throw new Error(`${label}: the command is empty`)
    const startedMs = Date.now()
    const startedAt = new Date(startedMs).toISOString()
    const result = spawnSync(program, args, {
        cwd: worktree,
        env: process.env,
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
        timeout: Math.max(1, timeoutSeconds) * 1000,
    })
    const endedMs = Date.now()
    const endedAt = new Date(endedMs).toISOString()
    const output = `${result.stdout || ''}${result.stderr || ''}`
    fs.mkdirSync(logDir, { recursive: true })
    const logFile = path.join(logDir, `${label}.log`)
    fs.writeFileSync(logFile, `${startedAt} [daily-all] ${label}: ${line}\n${output}${output.endsWith('\n') || !output ? '' : '\n'}`)
    if (verbose) process.stdout.write(output)
    // A plan run with a red case ends with a non-zero status, and the reds are what this reading is for.
    // What says the reading was taken is the summary of the run the output names; without one the
    // status and the output's tail say why it was not.
    const found = result.error ? { run: '', path: null } : summaryPathFor(worktree, output, startedMs)
    if (result.error || (result.status !== 0 && !(found.run && found.path))) {
        throw new Error(
            `${label} failed (${result.error ? result.error.message : `exit ${result.status}`})` +
            `${output.trim() ? `:\n${logTail(output, 20)}` : ''}; its output is in ${logFile}`,
        )
    }
    if (!found.path) throw new Error(`${label} printed no run name and fetched no summary.json; its output is in ${logFile}`)
    const summary = readSummary(found.path)
    const host = hostNameOfLog(output) || (typeof summary.host === 'string' ? summary.host : summary.host?.name) || null
    return {
        label,
        line,
        run: found.run || path.basename(path.dirname(found.path)),
        summaryPath: found.path,
        summary,
        host: host || null,
        startedAt,
        endedAt,
        durationMs: endedMs - startedMs,
        startedMs,
        endedMs,
        logFile,
        output,
    }
}

/** A run of this checkout that ended earlier, as a reading: its clock is the one its summary carries. */
function readingOfRun({ label, run, worktree, tip }) {
    const file = summaryOfRun(worktree, run)
    if (!file) throw new Error(`${label}: no fetched summary.json for the run ${run} under ${worktree}`)
    const summary = readSummary(file)
    const commit = String(summary.reading_record?.commit || '')
    if (!commit || !tip.startsWith(commit)) throw new Error(`${label}: the run ${run} read ${commit || 'no named commit'}, not ${tip}`)
    const endedMs = Date.parse(summary.generated_at)
    const durationMs = Number(summary.wall_ms)
    if (!Number.isFinite(endedMs) || !Number.isFinite(durationMs)) throw new Error(`${label}: the summary of ${run} names no time`)
    const startedMs = endedMs - durationMs
    const host = (typeof summary.host === 'string' ? summary.host : summary.host?.name) || null
    return {
        label,
        line: `(run ${run}, taken earlier)`,
        run,
        summaryPath: file,
        summary,
        host,
        startedAt: new Date(startedMs).toISOString(),
        endedAt: new Date(endedMs).toISOString(),
        durationMs,
        startedMs,
        endedMs,
        logFile: null,
        output: '',
    }
}

function passRecordOf(pass) {
    const summary = pass.summary
    const rows = summary.test_timings
    const counts = countByStatus(rows)
    const unrun = unrunOf(summary)
    return {
        run: pass.run,
        kind: 'slow',
        started_at: pass.startedAt,
        ended_at: pass.endedAt,
        duration_seconds: Math.round(pass.durationMs / 100) / 10,
        wall_ms: Number(summary.wall_ms ?? pass.durationMs),
        build_seconds: summary.build_seconds ?? null,
        test_seconds: summary.test_seconds ?? null,
        jobs: summary.jobs ?? null,
        build: summary.build ?? null,
        approved_by: summary.approved_by ?? null,
        cases: rows.length,
        pass: counts.pass,
        fail: counts.fail,
        skip: counts.skip,
        xfail: counts.xfail,
        capped: unrun.capped,
        unrun: unrun.names,
        cpu_top: cpuTop(rows),
    }
}

/**
 * The two-pass merge: every case the first pass judged stays; a case the first pass's cap left is
 * replaced by its second-pass row, or named as still unrun when the second pass could not run it.
 * The result is one summary the slow-reds writer can read as one table, plus the names that stayed
 * unrun so the record can name them individually.
 */
export function mergeSlowPasses(first, second) {
    const firstRows = Array.isArray(first.test_timings) ? first.test_timings : []
    const secondRows = Array.isArray(second?.test_timings) ? second.test_timings : []
    const byKey = new Map()
    for (const row of secondRows) byKey.set(`${row.plan}\t${row.test}`, row)
    const merged = []
    const stillUnrun = []
    for (const row of firstRows) {
        const key = `${row.plan}\t${row.test}`
        if (row.status !== 'capped') {
            merged.push(row)
            continue
        }
        if (byKey.has(key)) {
            const replacement = byKey.get(key)
            byKey.delete(key)
            if (replacement.status === 'capped') stillUnrun.push(`${row.plan}/${row.test}`)
            else merged.push(replacement)
        } else {
            stillUnrun.push(`${row.plan}/${row.test}`)
        }
    }
    // A second pass was asked only for the capped cases; anything else it carried is still a row of
    // the reading, and a capped one is still unrun rather than a pass.
    for (const row of byKey.values()) {
        if (row.status === 'capped') stillUnrun.push(`${row.plan}/${row.test}`)
        else merged.push(row)
    }
    if (second) {
        for (const name of unrunOf(second).names) {
            if (!stillUnrun.includes(name)) stillUnrun.push(name)
        }
    }
    const counts = countByStatus(merged)
    return {
        test_timings: merged,
        summary: {
            pass: counts.pass,
            fail: counts.fail,
            skip: counts.skip,
            xfail: counts.xfail,
            capped: stillUnrun.length,
            notcomparable: counts.notcomparable,
            notrun: counts.notrun,
            total: merged.length + stillUnrun.length,
        },
        capped: stillUnrun.length > 0,
        capped_unrun: stillUnrun.length,
        unrun_after_second_run: stillUnrun,
    }
}

function passLine(label, pass, row) {
    return `# ${label} ${row.run}: ${row.started_at}..${row.ended_at}, wall ${row.duration_seconds} s, ` +
        `jobs ${row.jobs ?? '?'}, ${row.cases} case(s) (pass ${row.pass}, fail ${row.fail}, skip ${row.skip}, capped ${row.capped})`
}

/**
 * Writes the table and record with the existing slow-reds writer, then adds the two-pass run block and
 * the profile follow-up to the record (the table header carries the run block from the summary). The
 * previous table and its record are materialised under the log directory so the writer compares them
 * exactly as it compares any other daily-all pair.
 */
function writeDailyOutputs({ worktree, outDir, logDir, tip, nowMs, first, second, merged, profile, previous, host, slowRedsScript }) {
    const pad = (n) => String(n).padStart(2, '0')
    const dateObj = new Date(nowMs)
    const date = `${dateObj.getFullYear()}-${pad(dateObj.getMonth() + 1)}-${pad(dateObj.getDate())}`
    const sha10 = String(tip).slice(0, 10)
    const tableName = `${date}-daily-all-${sha10}-reds.tsv`
    const outFile = path.join(outDir, tableName)
    const runs = [first.run, ...(second ? [second.run] : [])]
    const runKey = runs.join('+')
    const mergedDir = path.join(logDir, runKey)
    fs.mkdirSync(mergedDir, { recursive: true })
    const mergedFile = path.join(mergedDir, 'summary.json')

    const passRows = [first, ...(second ? [second] : [])].map(passRecordOf)
    for (const row of passRows) row.kind = row.run === first.run ? 'slow-full' : 'slow-rerun'
    const passLines = []
    passLines.push(
        second
            ? `# two-pass reading, merged from 2 runs on tree ${sha10}: first pass the whole slow layer; second pass names the cases the 30-minute cap left`
            : `# one-pass reading on tree ${sha10}: the whole slow layer finished inside the 30-minute cap`,
    )
    passLines.push(passLine('run 1', first, passRows[0]))
    if (second) passLines.push(passLine('run 2', second, passRows[1]))
    passLines.push(
        merged.unrun_after_second_run.length > 0
            ? `# unrun after the second pass: ${merged.unrun_after_second_run.length} case(s), named in the record and not counted as passes`
            : '# unrun after the second pass: 0 cases',
    )

    const reading = first.summary.reading_record || {}
    const base = {
        generated_at: new Date(nowMs).toISOString(),
        build: first.summary.build ?? null,
        tier: 'slow',
        jobs: first.summary.jobs ?? null,
        approved_by: first.summary.approved_by ?? DEFAULT_APPROVED_BY,
        wall_ms: passRows.reduce((sum, row) => sum + (Number(row.wall_ms) || 0), 0),
        capped: merged.capped,
        capped_unrun: merged.capped_unrun,
        test_timings: merged.test_timings,
        summary: merged.summary,
        reading_record: {
            ...reading,
            commit: tip,
            tree: tip,
            base: null,
            mode: reading.mode || 'named',
            backends: ['fvm'],
            backendsWhy: 'fvm (asked on the command line)',
            cases: 'whole',
            plans: [],
        },
        pass_lines: passLines,
        passes: passRows,
        unrun_after_second_run: merged.unrun_after_second_run,
    }
    fs.writeFileSync(mergedFile, JSON.stringify(base, null, 2) + '\n')

    const previousDir = path.join(logDir, 'previous')
    let previousFile = ''
    if (previous) {
        fs.mkdirSync(previousDir, { recursive: true })
        previousFile = path.join(previousDir, previous.name)
        fs.writeFileSync(previousFile, previous.table)
        if (previous.recordName && previous.record) {
            fs.writeFileSync(path.join(previousDir, previous.recordName), previous.record)
        }
    }

    const slowRed = slowRedsScript || path.join(worktree, 'scripts', 'slow-reds.mjs')
    const args = [slowRed, '--from', mergedFile, '--worktree', worktree, '--out', outFile, '--host', host || '(unknown)']
    if (previousFile) args.push('--previous', previousFile)
    const written = spawnSync(process.execPath, args, { cwd: worktree, env: process.env, encoding: 'utf8', maxBuffer: 128 * 1024 * 1024 })
    if (written.error || written.status !== 0) {
        throw new Error(`slow-reds failed: ${String(written.stderr || written.stdout || written.error?.message || '').trim().split(/\r?\n/).slice(-3).join(' / ')}`)
    }
    const recordFile = path.join(outDir, recordNameOf(tableName))
    let record
    try {
        record = JSON.parse(fs.readFileSync(recordFile, 'utf8'))
    } catch (error) {
        throw new Error(`the record ${recordFile} was not written: ${error.message}`)
    }
    record.run = runKey
    record.summary_path = first.summaryPath
    record.summaries = [first, ...(second ? [second] : [])].map((pass) => pass.summaryPath)
    record.merged_summary = mergedFile
    record.passes = passRows
    if (profile) record.profile = profile
    fs.writeFileSync(recordFile, JSON.stringify(record, null, 2) + '\n')

    const table = fs.readFileSync(outFile, 'utf8')
    if (profile) {
        const lines = []
        if (profile.error) {
            lines.push(`# profile follow-up failed: ${profile.error}`)
        } else {
            const counts = countByStatus(profile.rows || [])
            lines.push(
                `# profile follow-up: ${profile.entries.length} named case(s), run ${profile.run}, build profile, ` +
                `pass ${counts.pass}, fail ${counts.fail}, skip ${counts.skip}, capped ${counts.capped}`,
            )
            for (const one of profile.results || []) {
                lines.push(
                    `# profile\t${one.status}\t${one.plan || '-'}\t${one.test || one.entry}` +
                    `${one.reason ? `\t${one.reason}` : ''}`,
                )
            }
        }
        fs.writeFileSync(outFile, `${table.replace(/\n*$/, '\n')}\n${lines.join('\n')}\n`)
    }
    return { date, tableName, recordFile, table, previousName: previous ? previous.name : null }
}

/**
 * Which daily-all files to drop after this reading wrote its pair: the newest other pair is kept
 * beside the new one, and files are dropped oldest-first until the internal file count is back under
 * its fixed cap. Only daily-all table/record files are ever candidates.
 */
export function dailyFilesToDrop(reportsDir, currentTable, internalFileCount, cap = 300) {
    const files = fs.readdirSync(reportsDir)
    const groups = new Map()
    for (const name of files) {
        const table = DAILY_REDS_TABLE.exec(name)
        const record = DAILY_RECORD.exec(name)
        if (!table && !record) continue
        const stem = table ? `${table[1]}-daily-all-${table[2]}` : `${record[1]}-daily-all${record[2] ? `-${record[2]}` : ''}`
        if (!groups.has(stem)) groups.set(stem, [])
        groups.get(stem).push(name)
    }
    const currentStem = currentTable.replace(/-reds\.tsv$/, '')
    const ordered = [...groups.keys()].sort((a, b) => b.localeCompare(a))
    const others = ordered.filter((stem) => stem !== currentStem)
    const newestOther = others[0] || null
    const drop = []
    let count = internalFileCount
    // The newest other pair stays as the history the next reading compares with; anything older than
    // it is dropped. The file cap decides whether even that newest other pair has to go.
    for (const stem of others) {
        if (stem === newestOther) continue
        for (const name of groups.get(stem)) drop.push(name)
        count -= groups.get(stem).length
    }
    if (newestOther && count > cap) {
        for (const name of groups.get(newestOther)) drop.push(name)
        count -= groups.get(newestOther).length
    }
    return { drop, count }
}

function walkFiles(dir) {
    const out = []
    const stack = [dir]
    while (stack.length) {
        const one = stack.pop()
        let entries = []
        try {
            entries = fs.readdirSync(one, { withFileTypes: true })
        } catch {
            continue
        }
        for (const entry of entries) {
            const file = path.join(one, entry.name)
            if (entry.isDirectory()) stack.push(file)
            else out.push(file)
        }
    }
    return out
}

function profileFollowUp({ args, worktree, logDir, tip, host }) {
    if (args.noProfile) return { skipped: true, entries: [], results: [] }
    try {
        args.profileEntries ??= profileCasesOf(worktree)
        if (args.profileEntries.length === 0) return { skipped: true, entries: [], results: [] }
        const pass = runReading({
            label: 'profile',
            command: args.profileCommand,
            values: {
                worktree,
                jobs: args.jobs,
                profileEntries: args.profileEntries.join(','),
                entries: '',
                approvedBy: args.approvedBy,
                repo: worktree,
                remote: args.remote,
                sha: tip,
            },
            worktree,
            logDir,
            timeoutSeconds: 6 * 3600,
            verbose: args.verbose,
        })
        const rows = pass.summary.test_timings
        const results = []
        for (const entry of args.profileEntries) {
            const matching = rows.filter((row) => row.test === entry || String(row.test).startsWith(`${entry}.`))
            if (matching.length === 0) {
                results.push({ entry, status: 'missing' })
                continue
            }
            for (const row of matching) {
                const reason = row.red_reason || row.first_failure || ''
                results.push({
                    entry,
                    plan: row.plan,
                    test: row.test,
                    status: row.status,
                    ...(reason ? { reason: String(reason).replace(/[\t\r\n]+/g, ' ').slice(0, 200) } : {}),
                })
            }
        }
        return {
            run: pass.run,
            summary: pass.summaryPath,
            started_at: pass.startedAt,
            ended_at: pass.endedAt,
            duration_seconds: Math.round(pass.durationMs / 100) / 10,
            jobs: pass.summary.jobs ?? args.jobs,
            entries: args.profileEntries,
            rows,
            results,
            error: null,
        }
    } catch (error) {
        return { entries: args.profileEntries ?? [], results: [], error: String(error.message || error) }
    }
}

/** Commit the pair above `tip`, push the record branch, and land it on integration as a records-only merge. */
async function landDaily({ worktree, outDir, tableName, tip, branch, previousName, remote, log }) {
    const reportsRel = path.posix.relative(worktree.replace(/\\/g, '/'), path.resolve(outDir).replace(/\\/g, '/')) || 'internal/reports'
    const internalDir = path.join(worktree, 'internal')
    let internalCount = walkFiles(internalDir).length
    const { drop, count } = dailyFilesToDrop(outDir, tableName, internalCount)
    for (const name of drop) fs.rmSync(path.join(outDir, name), { force: true })
    internalCount = count
    if (internalCount > 300) {
        log(`[daily-all] internal/ holds ${internalCount} files after the daily retention (cap 300); the landing may be refused`)
    }
    if (previousName && drop.includes(previousName)) {
        log(`[daily-all] dropped the older daily-all files after writing the new pair: ${drop.join(', ')}`)
    }

    const head = gitLine(worktree, ['rev-parse', 'HEAD'])
    if (head !== tip) throw new Error(`the worktree is at ${head.slice(0, 12)}, not at the measured ${tip.slice(0, 12)}`)
    git(worktree, ['checkout', '--quiet', '-B', branch, tip])
    git(worktree, ['add', '-A', '--', reportsRel])
    git(worktree, ['-c', 'commit.gpgsign=false', 'commit', '--quiet', '-m', 'daily-all: record the slow layer red table and its reading'])
    const recordCommit = gitLine(worktree, ['rev-parse', 'HEAD'])
    log(`[daily-all] record commit ${recordCommit.slice(0, 12)} on ${branch}`)

    const branchPush = git(worktree, ['push', '--quiet', remote, `${branch}:refs/heads/${branch}`], true)
    log(branchPush.ok
        ? `[daily-all] record branch ${branch} pushed`
        : `[daily-all] record branch ${branch} did not reach the remote: ${String(branchPush.stderr).trim().split(/\r?\n/)[0] || 'unknown reason'}`)

    const landing = await landRecords({
        recordBranch: branch,
        promotion: 'daily-all',
        remote,
        measuredTip: tip,
        readIntegration: async () => {
            const fetched = git(worktree, ['fetch', '--quiet', remote, 'integration'], true)
            if (!fetched.ok) return null
            const read = gitLine(worktree, ['rev-parse', '--verify', '--quiet', `${remote}/integration^{commit}`], true)
            if (!/^[0-9a-f]{40}$/.test(read)) return null
            const carries = spawnSync('git', ['-C', worktree, 'merge-base', '--is-ancestor', tip, read], { encoding: 'utf8' }).status === 0
            return { tip: read, carries }
        },
        mergeOnto: (on) => mergeRecordsOntoTip({ tree: worktree, on, recordCommit, recordBranch: branch, reports: reportsRel }),
        push: (sha) => {
            const pushed = git(worktree, ['push', '--quiet', remote, `${sha}:refs/heads/integration`], true)
            return pushed.ok
                ? { code: 0 }
                : { code: 1, said: String(pushed.stderr || '').trim() }
        },
        log: (line) => log(line),
    })
    if (landing.landed) log(`[daily-all] landed on integration as ${String(landing.merged || '').slice(0, 12)}`)
    else log(`[daily-all] the record branch ${branch} is standing; land it on integration as a records-only merge by hand`)
    return { landed: landing.landed, recordCommit, branch, dropped: drop }
}

async function main(argv = process.argv.slice(2)) {
    const args = parseArgs(argv)
    if (args.help) {
        console.log(USAGE)
        return 0
    }
    const scriptRepo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
    const worktree = path.resolve(args.worktree || scriptRepo)
    const nowMs = args.now ? Date.parse(args.now) : Date.now()
    if (!Number.isFinite(nowMs)) throw new Error(`--now is not a time: ${args.now}`)
    const tip = gitLine(worktree, ['rev-parse', 'HEAD'])
    if (!/^[0-9a-f]{40}$/.test(tip)) throw new Error(`the worktree ${worktree} has no commit to read`)
    if (args.tip && args.tip !== tip) {
        throw new Error(`--tip ${args.tip.slice(0, 12)} does not name the worktree's HEAD ${tip.slice(0, 12)}`)
    }
    const reportsRel = 'internal/reports'
    const outDir = path.resolve(args.outDir || path.join(worktree, reportsRel))
    const logDir = path.resolve(args.logDir || path.join(os.tmpdir(), 'camel-daily-all', `${new Date(nowMs).toISOString().replace(/[:.]/g, '-')}-${tip.slice(0, 10)}`))
    const recordsRef = args.recordsRef || `${args.remote}/integration`

    if (!args.noFetch) {
        const fetched = git(worktree, ['fetch', '--quiet', '--no-tags', args.remote, 'integration'], true)
        if (!fetched.ok) {
            throw new Error(`the landed records could not be read: fetching ${args.remote}/integration failed: ${String(fetched.stderr).trim().split(/\r?\n/)[0] || 'unknown reason'}`)
        }
    }
    let latest
    try {
        latest = latestRecordOf(worktree, recordsRef)
    } catch (error) {
        throw new Error(`the landed daily-all records could not be read from ${recordsRef}: ${error.message}`)
    }
    const due = dueOf(latest, nowMs, args.minHours)
    if (!due.due) {
        console.log(`[daily-all] not due: ${due.why}`)
        return 0
    }
    console.log(`[daily-all] due: ${due.why}`)
    if (args.dryRun) return 0

    const first = args.slowRun ? readingOfRun({ label: 'slow-1', run: args.slowRun, worktree, tip }) : runReading({
        label: 'slow-1',
        command: args.slowCommand,
        values: {
            worktree,
            jobs: args.jobs,
            entries: '',
            approvedBy: args.approvedBy,
            repo: worktree,
            remote: args.remote,
            sha: tip,
        },
        worktree,
        logDir,
        timeoutSeconds: 6 * 3600,
        verbose: args.verbose,
    })
    console.log(`[daily-all] pass 1 run ${first.run}: ${first.summary.test_timings.length} case(s) in ${Math.round(first.durationMs / 1000)} s`)

    const firstUnrun = unrunOf(first.summary)
    let second = null
    if (firstUnrun.names.length > 0) {
        const entries = `-Entry "${firstUnrun.names.join(',')}"`
        second = runReading({
            label: 'slow-2',
            command: args.slowCommand,
            values: {
                worktree,
                jobs: args.jobs,
                entries,
                approvedBy: args.approvedBy,
                repo: worktree,
                remote: args.remote,
                sha: tip,
            },
            worktree,
            logDir,
            timeoutSeconds: 6 * 3600,
            verbose: args.verbose,
        })
        console.log(`[daily-all] pass 2 run ${second.run}: ${second.summary.test_timings.length} named case(s) in ${Math.round(second.durationMs / 1000)} s`)
    } else if (firstUnrun.capped > 0) {
        console.log(`[daily-all] pass 1 reports ${firstUnrun.capped} case(s) capped but names none for a second pass`)
    }

    const merged = mergeSlowPasses(first.summary, second?.summary ?? null)
    for (const pass of [first, second].filter(Boolean)) {
        const rows = passRecordOf(pass).cpu_top
        if (rows.length > 0) {
            console.log(`[daily-all] CPU top ${rows.length} run ${pass.run}: ` +
                rows.slice(0, 5).map((row) => `${row.plan}/${row.test} ${row.cpu_ms} ms`).join('; '))
        }
    }
    const profile = profileFollowUp({ args, worktree, logDir, tip, host: first.host })
    if (profile.error) console.log(`[daily-all] profile follow-up failed: ${profile.error}`)
    else if (!profile.skipped) {
        const counts = countByStatus(profile.rows || [])
        console.log(`[daily-all] profile run ${profile.run}: named ${profile.entries.length}, pass ${counts.pass}, fail ${counts.fail}, skip ${counts.skip}`)
        for (const one of profile.results.filter((row) => row.status !== 'pass' && row.status !== 'skip')) {
            console.log(`[daily-all] profile ${one.status}: ${one.plan ?? '-'}/${one.test ?? one.entry}`)
        }
    }

    const pad = (n) => String(n).padStart(2, '0')
    const dateObj = new Date(nowMs)
    const ownTableName = `${dateObj.getFullYear()}-${pad(dateObj.getMonth() + 1)}-${pad(dateObj.getDate())}-daily-all-${tip.slice(0, 10)}-reds.tsv`
    const previous = latestTableOf(worktree, recordsRef, ownTableName)
    const previousFull = previous ? readTableAndRecordFromRef(worktree, recordsRef, previous.name) : null
    const wrote = writeDailyOutputs({
        worktree,
        outDir,
        logDir,
        tip,
        nowMs,
        first,
        second,
        merged,
        profile,
        previous: previousFull,
        host: first.host,
        slowRedsScript: args.slowRedsScript,
    })
    console.log(`[daily-all] table: ${path.join(outDir, wrote.tableName)}`)
    console.log(`[daily-all] record: ${wrote.recordFile}`)
    console.log(
        `[daily-all] ${merged.test_timings.length} case(s) in the slow reading; ` +
        `${merged.unrun_after_second_run.length} still unrun; ` +
        `${first ? 'two' : 'one'} slow pass(es); compared with ${wrote.previousName || 'no earlier table'}`,
    )

    if (args.noLand) {
        console.log('[daily-all] --no-land: table and record written; nothing was committed or landed')
        return 0
    }
    const branch = args.recordBranch ||
        `record/daily-all-${wrote.date}-${tip.slice(0, 12)}-${String(first.run).replace(/[^A-Za-z0-9_-]/g, '-')}`
    await landDaily({ worktree, outDir, tableName: wrote.tableName, tip, branch, previousName: wrote.previousName, remote: args.remote, log: (line) => console.log(line) })
    return 0
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(fileURLToPath(import.meta.url))
if (isMain) {
    main()
        .then((code) => {
            process.exitCode = code
        })
        .catch((error) => {
            console.error(`[daily-all] ${String(error && error.message ? error.message : error).split(/\r?\n/)[0]}`)
            process.exitCode = 2
        })
}
