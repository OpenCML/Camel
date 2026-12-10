#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The slow layer's red table, and the one command that refreshes it.
//
// The fast layer has a table a promotion is judged against, and the slow layer had none: a reading
// of it quoted "127 failed" and nothing else, so the question a red table answers -- which plans,
// which class of failure, which family of them is one defect and which is twelve -- could not be
// asked. This script reads one run's `summary.json` and writes that table, in the shape the promotion
// tables already use (`plan		test	class	evidence`), plus the two columns this layer needs: the
// `family` a row belongs to, so one card can be opened per family instead of per case, and the
// `tier`, because the same reading holds both layers and only the slow rows belong here.
//
// Two ways in, and they differ in what they cost:
//
//   node scripts/slow-reds.mjs --from <summary.json>     a run that already came back
//   node scripts/slow-reds.mjs --run                     a run made now, on the build host
//
// `--from` reads, `--run` builds and runs: it goes through `internal/tools/camel-remote.ps1` (the
// only entry that reaches the build host) with the whole plan tree at `--tier fast,slow --jobs 8`,
// then picks up the summary the run brought back. `--run` is a measure taken by hand, once a day or
// when a reading is wanted; it is not wired into a hook, a timer, the merge gate or a promotion,
// because a full two-layer pass costs half an hour of the build host that those flows are also
// waiting for.
//
// The table is the slow layer's baseline in the sense `scripts/lib/known-reds.mjs` reads: it is named
// `<date>-daily-all-<sha10>-reds.tsv` and sits beside `<date>-daily-all-<sha10>.record.json`, whose
// `comparison.comparable` says whether the selection is the one the previous daily-all reading had.
// A reading with the same `tier`, back ends, case scope and perf choice as the previous table's record
// is comparable; one that differs (a narrowed merge reading, a run that includes `perf/**`, another
// tier or back end set) is written with `comparable: false` and the difference as `why`, and known-reds
// then does not take it as a baseline. The record also names the tree, the tier, the back ends, who
// approved the run and the summary it was read from. `--out` decides where the table goes; the record
// is written beside it under the same stem.
//
// known-reds takes the first two cells of a row (`plan`, `test`) and skips lines that start with `#`,
// so the columns after them and the commented sections are free for what a reader wants.
//
// A row is a case that failed in the slow layer. `class` is the runner's own `red_reason`, and
// `evidence` is its `first_failure` as written -- truncated only past 200 characters, because a
// truncated evidence line reads as a different defect.
//
// `family` groups the rows a single defect can explain:
//
//   * a plan whose id is one family, listed in `PLAN_FAMILIES` below;
//   * `opt.*` is one family (`opt_passes`) because a rule that stops rewriting shows up in whichever
//     opt plan happens to assert on it first -- one plan per row would open twelve cards for one
//     cause. `opt.progen` is not one of those: it is a differential batch of random programs, and its
//     one case failing is its own finding;
//   * everything else is `isolated`: a plan with one failing case says nothing about a family until a
//     second reading shows it again.
//
// The header is four lines and a column line, so the file can be read without this script:
//
//   # tree: merge of <branch sha> onto <integration sha> (or `tree <sha>, <mode>` when the reading
//     has no base) | <date> | host <hostname> | -Jobs 8 |
//     tier fast,slow | wall_ms <n> | run <run id> | build <release|debug|profile>
//   # approved by: <dispatch id> (or `(not recorded)`)
//   # <n> failed in this layer; class: assertion <n>, exit <n>, signal <n>, timeout <n>
//   # family: <family> <n>, ...
//   # plan	test	class	evidence	family	tier
//
// and, below the rows, one commented section holds what the previous table did not have. "New" means
// new in this reading and not in the previous one: the entries the previous file did not name. The
// first table has nothing to compare against and says so instead.
//
//   node scripts/slow-reds.mjs --from <summary.json> --previous <older table>
//
// A row's `class` and `evidence` are what `redClass` in `scripts/lib/promotion-cards.mjs` makes of the
// run's row, the one function a promotion's red table is written with. The card that owns a case is
// read the way a promotion reads it: the card table the reports directory holds at the tip the reading
// measured (`HEAD` when that tip is not in this repository), judged by `cardsByCase` and
// `knownByCardOf`, so a back end's copy of a case is answered by the card of its case.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { cardsByCase, cardTableOn, knownByCardOf, redClass } from './lib/promotion-cards.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..')
const GATE = path.join(REPO, 'internal', 'tools', 'camel-remote.ps1')

// A plan id whose failing cases are one defect until a reading says otherwise.
const PLAN_FAMILIES = new Map([
    ['linear.jit_framed', 'jit_framed_faults'],
    ['mm.gc_pacing', 'mm_gc_pacing'],
    ['compile.ref', 'compile_ref'],
    ['modules.tiles', 'modules_tiles'],
    ['modules.stdlib_registry', 'modules_stdlib_registry'],
    ['linear.loop_collect', 'linear_loop_collect'],
    ['modules.onnx', 'modules_onnx'],
    ['linear.faults', 'linear_faults_diag'],
    ['docs.links', 'docs_links'],
    ['consistency.entering', 'consistency_entering'],
    ['consistency.limits', 'consistency_limits'],
    ['para.exec_pred', 'para_exec_pred'],
    ['modules.graph_facts', 'modules_graph_facts'],
    ['linear.loops', 'linear_loops'],
])

// The families `opt.*` is one of, and the one it is not: `opt.progen` compares random programs
// against a reference computed outside the compiler, which is a finding of its own.
const OPT_PASSES = 'opt_passes'
const OPT_ISOLATED = 'opt.progen'
const ISOLATED = 'isolated'

// The names known-reds reads: the table, and the record that sits beside it under the same stem.
const DAILY_TABLE = /^(\d{4}-\d{2}-\d{2})-daily-all-([0-9a-f]+)-reds\.tsv$/
const recordPathOf = (table) => table.replace(/-reds\.tsv$/, '.record.json')

const TMP_DIR = fs.existsSync('D:\\Temp') ? 'D:\\Temp' : os.tmpdir()

function familyOf(plan) {
    if (PLAN_FAMILIES.has(plan)) return PLAN_FAMILIES.get(plan)
    if (plan === OPT_ISOLATED) return ISOLATED
    if (plan.startsWith('opt.')) return OPT_PASSES
    return ISOLATED
}

function usage() {
    return [
        'usage: node scripts/slow-reds.mjs --from <summary.json> [--out <file>] [--host <name>]',
        '       node scripts/slow-reds.mjs --run [--jobs 8] [--worktree <dir>] [--out <file>]',
        '',
        '  --from <file>    a run\'s summary.json, already back from the host',
        '  --run            run the whole tree at --tier fast,slow through the gate, then read it',
        '  --jobs <n>       the width the plan runs at (default 8, and what the readings are quoted at)',
        '  --worktree <dir> the tree the gate copies to the host (default: this repository)',
        '  --out <file>     the table; default internal/reports/<date>-daily-all-<sha10>-reds.tsv',
        '  --previous <file> the table to compare against; default the newest other daily-all table',
        '  --host <name>    the build host\'s name, when it cannot be asked',
        '  --no-copy        do not write the copy to ' + TMP_DIR,
        '  --print          print the table instead of writing it (no record is written)',
        '',
        'A copy of every table and record is also written to ' + TMP_DIR + ' so a reading survives the',
        'branch it was made on.',
    ].join('\n')
}

function parseArgs(argv) {
    const args = { jobs: 8, print: false }
    for (let i = 0; i < argv.length; i++) {
        const a = argv[i]
        const next = () => {
            const v = argv[++i]
            if (v === undefined) throw new Error(`${a} needs a value`)
            return v
        }
        switch (a) {
            case '--from': args.from = next(); break
            case '--run': args.run = true; break
            case '--jobs': args.jobs = Number(next()); break
            case '--worktree': args.worktree = next(); break
            case '--out': args.out = next(); break
            case '--previous': args.previous = next(); break
            case '--host': args.host = next(); break
            case '--print': args.print = true; break
            case '--no-copy': args.noCopy = true; break
            case '--help': case '-h': args.help = true; break
            default: throw new Error(`unknown argument: ${a}`)
        }
    }
    if (!args.help && !args.from && !args.run) throw new Error('name either --from <summary.json> or --run')
    return args
}

function readJson(file) {
    return JSON.parse(fs.readFileSync(file, 'utf8'))
}

// The run id is the fetched directory's name (`20261211_002449_50008_75uh`), which is the only place
// it is written: `summary.json` itself carries the timings and not the name they belong to.
function runIdOf(file) {
    const dir = path.basename(path.dirname(file))
    return /^\d{8}_\d{6}_/.test(dir) ? dir : ''
}

function shortSha(sha) {
    return typeof sha === 'string' && sha.length >= 10 ? sha.slice(0, 10) : '(none)'
}

const PERF_PLAN = /(^|[\\/])perf[\\/]/

// What the reading selected, in the terms two readings are compared by.
function selectionOf(summary) {
    const record = summary.reading_record || {}
    const timings = Array.isArray(summary.test_timings) ? summary.test_timings : []
    const planPaths = [...(Array.isArray(record.plans) ? record.plans : []), ...timings.map((t) => t.plan_path || '')]
    const backends = record.backends === null || record.backends === undefined
        ? 'all'
        : Array.isArray(record.backends) ? [...record.backends].sort().join(',') : String(record.backends)
    return {
        tier: String(summary.tier ?? ''),
        backends,
        cases: record.cases || 'unknown',
        perf: planPaths.some((p) => PERF_PLAN.test(String(p))),
    }
}

function differences(now, before) {
    return Object.keys(now).filter((k) => now[k] !== before[k]).map((k) => `${k} ${JSON.stringify(before[k])} -> ${JSON.stringify(now[k])}`)
}

// The `comparison` of the record: comparable only against a previous daily-all table whose record
// names the same selection (or against none, when there is no previous table to differ from).
function comparisonOf(selection, previousFile) {
    if (!previousFile) {
        return { with: null, comparable: true, why: 'no earlier daily-all table: this is the first reading of its selection' }
    }
    const name = path.basename(previousFile)
    let before = null
    try {
        before = readJson(recordPathOf(previousFile)).selection || null
    } catch {
        before = null
    }
    if (!before) {
        return { with: name, comparable: false, why: `the previous table has no record naming its selection, so the two cannot be said to be the same selection` }
    }
    const diff = differences(selection, before)
    return diff.length === 0
        ? { with: name, comparable: true, why: `same selection as ${name}: ${Object.entries(selection).map(([k, v]) => `${k} ${v}`).join(', ')}` }
        : { with: name, comparable: false, why: `not the same selection as ${name}: ${diff.join('; ')}` }
}

function recordOf(summary, rows, runFile, args, host, selection, comparison, tableName, date) {
    const reading = summary.reading_record || {}
    const tree = reading.commit || reading.tree || null
    return {
        kind: 'daily-all',
        date,
        tip: tree,
        measured_tip: tree,
        base: reading.base || null,
        mode: reading.mode || null,
        tier: summary.tier,
        layer_rows: 'slow',
        backends: reading.backendsWhy || selection.backends,
        selection,
        scope: reading.cases === 'whole' ? 'test/plans (the whole plan tree)' : `narrowed to ${(reading.plans || []).length} plan(s)`,
        jobs: summary.jobs,
        build: summary.build,
        approved_by: summary.approved_by || null,
        host,
        measured_at: summary.generated_at || null,
        run: runIdOf(runFile) || null,
        summary: path.resolve(runFile),
        red_table: tableName,
        red_table_format: 'plan\ttest\tclass\tevidence\tfamily\ttier',
        red_table_rows: rows.length,
        families: Object.fromEntries(countBy(rows, 'family')),
        comparison,
    }
}

function dateOf(summary) {
    const t = summary.generated_at
    if (!t) return '(no date)'
    // The runner writes UTC; the table is read here, so the local form is the one quoted, with the
    // zone it was read in.
    const d = new Date(t)
    if (Number.isNaN(d.getTime())) return String(t)
    const off = -d.getTimezoneOffset()
    const sign = off >= 0 ? '+' : '-'
    const hh = String(Math.floor(Math.abs(off) / 60)).padStart(2, '0')
    const mm = String(Math.abs(off) % 60).padStart(2, '0')
    const pad = (n) => String(n).padStart(2, '0')
    return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())} (${sign}${hh}${mm})`
}

// One line, one row: tabs are the separator, so a tab or a newline inside evidence would split the
// row into columns that are not there.
function clean(text, max = 200) {
    const flat = String(text === null || text === undefined ? '' : text).replace(/[\t\r\n]+/g, ' ').trim()
    if (flat.length <= max) return flat
    return flat.slice(0, max - 1) + '…'
}

function rowsOf(summary) {
    const timings = Array.isArray(summary.test_timings) ? summary.test_timings : []
    const rows = []
    for (const t of timings) {
        if (t.status !== 'fail' || t.tier !== 'slow') continue
        rows.push({
            plan: t.plan,
            test: t.test,
            class: t.red_reason || (t.timed_out ? 'timeout' : t.signal ? 'signal' : 'exit'),
            evidence: clean(t.first_failure),
            family: familyOf(t.plan),
            tier: t.tier,
        })
    }
    rows.sort((a, b) =>
        a.family.localeCompare(b.family) || a.plan.localeCompare(b.plan) || a.test.localeCompare(b.test))
    return rows
}

function countBy(rows, key) {
    const counts = new Map()
    for (const r of rows) counts.set(r[key], (counts.get(r[key]) || 0) + 1)
    return [...counts.entries()].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0]))
}

function hostName(args, sshHost) {
    if (args.host) return args.host
    if (!sshHost) return '(unknown)'
    // Read-only, one word: the gate itself reaches the host over this alias, and a reading whose
    // header does not name the machine it was taken on cannot be compared with the next one.
    const r = spawnSync('ssh', ['-o', 'BatchMode=yes', '-o', 'ConnectTimeout=8', sshHost, 'hostname'], { encoding: 'utf8' })
    const name = (r.stdout || '').trim().split(/\r?\n/)[0]
    return r.status === 0 && name ? name : '(unknown)'
}

function gateConfig(worktree) {
    const file = path.join(worktree, 'internal', 'tools', 'camel-gate.local.json')
    if (!fs.existsSync(file)) return {}
    try {
        return readJson(file)
    } catch {
        return {}
    }
}

// The card table a promotion reads, at the tip this reading measured, judged the way a promotion
// judges it.
async function cardsOf(summary, worktree) {
    const git = (args) => {
        const r = spawnSync('git', ['-C', worktree, ...args], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
        return r.status === 0 ? r.stdout.replace(/\n+$/, '') : null
    }
    const commit = (summary.reading_record || {}).commit
    const rev = commit && git(['rev-parse', '--verify', '--quiet', `${commit}^{commit}`]) ? commit : 'HEAD'
    const read = cardTableOn(git, rev, 'internal/reports')
    const { isBackEndName } = await import('../test/tools/run-tests.mjs')
    return { cardOfCase: cardsByCase(read.status === 'ok' ? read.rows : [], isBackEndName), isBackEndName }
}

function header(summary, rows, runFile, args, host, cards) {
    const record = summary.reading_record || {}
    const treeSha = record.commit || record.tree
    const tree = record.base && record.mode === 'merge'
        ? `merge of ${shortSha(record.commit)} onto ${shortSha(record.base)}`
        : `tree ${shortSha(treeSha)}, ${record.mode || 'unknown mode'}`
    const lines = []
    lines.push(
        `# tree: ${tree} | ${dateOf(summary)} | host ${host} | -Jobs ${summary.jobs} | ` +
        `tier ${summary.tier} | wall_ms ${Math.round(summary.wall_ms)} | ` +
        `run ${runIdOf(runFile) || '(unnamed)'} | build ${summary.build}`)
    lines.push(`# approved by: ${summary.approved_by || '(not recorded)'}`)
    lines.push(`# ${rows.length} failed in this layer; class: ` +
        countBy(rows, 'class').map(([k, n]) => `${k} ${n}`).join(', '))
    lines.push('# family: ' + countBy(rows, 'family').map(([k, n]) => `${k} ${n}`).join(', '))
    if (cards.cardOfCase.size === 0) lines.push('# (no card table: rows are unowned until a card is opened per family)')
    lines.push('# plan\ttest\tclass\tevidence\tfamily\ttier')
    return lines
}

function previousRows(file) {
    const rows = []
    if (!file || !fs.existsSync(file)) return rows
    for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
        if (!line || line.startsWith('#')) continue
        const [plan, test] = line.split('\t')
        if (plan && test) rows.push({ plan, test })
    }
    return rows
}

function newestTable(dir, notThis) {
    if (!fs.existsSync(dir)) return ''
    const tables = fs.readdirSync(dir)
        .filter((n) => DAILY_TABLE.test(n))
        .map((n) => path.join(dir, n))
        .filter((f) => path.resolve(f) !== path.resolve(notThis))
        .map((f) => ({ f, t: fs.statSync(f).mtimeMs }))
        .sort((a, b) => b.t - a.t)
    return tables.length ? tables[0].f : ''
}

function render(summary, rows, runFile, args, host, cards, previousFile) {
    const out = header(summary, rows, runFile, args, host, cards)
    for (const r of rows) {
        out.push([r.plan, r.test, r.class, r.evidence, r.family, r.tier].join('\t'))
    }
    const prev = previousRows(previousFile)
    out.push('')
    if (!previousFile || prev.length === 0) {
        out.push('# new since the previous table: none to compare -- this is the first table of this layer')
        return out.join('\n') + '\n'
    }
    const known = new Set(prev.map((p) => `${p.plan}\t${p.test}`))
    const fresh = rows.filter((r) => !known.has(`${r.plan}\t${r.test}`))
    const owned = new Map(knownByCardOf(fresh.map((r) => `${r.plan}\t${r.test}`), cards.cardOfCase, cards.isBackEndName)
        .knownByCard.map((k) => [k.case, k.card]))
    out.push(`# new since ${path.basename(previousFile)}: ${fresh.length} of ${rows.length}`)
    for (const r of fresh) {
        out.push(['# new', r.plan, r.test, r.class, r.evidence, r.family, owned.get(`${r.plan} ${r.test}`) || '-'].join('\t'))
    }
    return out.join('\n') + '\n'
}

function latestSummary(worktree, sinceMs) {
    const dir = path.join(worktree, 'test', 'results', 'fetched')
    if (!fs.existsSync(dir)) return ''
    const runs = fs.readdirSync(dir)
        .map((n) => path.join(dir, n, 'summary.json'))
        .filter((f) => fs.existsSync(f))
        .map((f) => ({ f, t: fs.statSync(f).mtimeMs }))
        .filter((x) => x.t >= sinceMs)
        .sort((a, b) => b.t - a.t)
    return runs.length ? runs[0].f : ''
}

function runGate(args) {
    const worktree = path.resolve(args.worktree || REPO)
    const started = Date.now()
    const cmd = [
        '-NoProfile', '-File', path.join(worktree, 'internal', 'tools', 'camel-remote.ps1'),
        '-Path', worktree,
        '-Plan', 'test/plans',
        '-Tier', 'fast,slow',
        '-Jobs', String(args.jobs),
        '-Kind', 'lane',
    ]
    console.log(`[slow-reds] gate: pwsh ${cmd.join(' ')}`)
    const r = spawnSync('pwsh', cmd, { stdio: 'inherit', cwd: worktree })
    if (r.status !== 0) {
        throw new Error(`the gate run failed (exit ${r.status}); its own reds are the reading, not this table's`)
    }
    const file = latestSummary(worktree, started)
    if (!file) throw new Error('the gate finished but brought no summary.json back')
    return file
}

async function main() {
    const args = parseArgs(process.argv.slice(2))
    if (args.help) {
        console.log(usage())
        return 0
    }
    const worktree = path.resolve(args.worktree || REPO)
    const runFile = args.run ? runGate(args) : path.resolve(args.from)
    if (!fs.existsSync(runFile)) throw new Error(`no such summary: ${runFile}`)
    const summary = readJson(runFile)
    const rows = rowsOf(summary)
    if (rows.length === 0 && summary.tier !== 'fast,slow') {
        console.error(`[slow-reds] warning: tier is "${summary.tier}", so this reading did not select the slow layer`)
    }
    const cards = await cardsOf(summary, worktree)
    const host = hostName(args, gateConfig(worktree).sshHost)
    const record = summary.reading_record || {}
    const sha = shortSha(record.base || record.tree || record.commit)
    // The run writes UTC; the table is filed by the day it was read here, which is the day a reader
    // looks it up by, so the local date decides the name.
    const stamp = new Date(summary.generated_at || Date.now())
    const pad = (n) => String(n).padStart(2, '0')
    const date = Number.isNaN(stamp.getTime())
        ? 'unknown-date'
        : `${stamp.getFullYear()}-${pad(stamp.getMonth() + 1)}-${pad(stamp.getDate())}`
    const outFile = path.resolve(args.out ||
        path.join(worktree, 'internal', 'reports', `${date}-daily-all-${sha}-reds.tsv`))
    const tableMatch = DAILY_TABLE.exec(path.basename(outFile))
    if (!args.print && !tableMatch) {
        throw new Error(`the table is named ${path.basename(outFile)}; known-reds reads <date>-daily-all-<sha>-reds.tsv, and the sha of this reading is ${sha}`)
    }
    const previous = args.previous
        ? path.resolve(args.previous)
        : newestTable(path.dirname(outFile), outFile)
    const selection = selectionOf(summary)
    const comparison = comparisonOf(selection, previous)
    const recordText = JSON.stringify(
        recordOf(summary, rows, runFile, args, host, selection, comparison, path.basename(outFile), date), null, 2) + '\n'
    const text = render(summary, rows, runFile, args, host, cards, previous)
    if (args.print) {
        process.stdout.write(text)
        return 0
    }
    fs.mkdirSync(path.dirname(outFile), { recursive: true })
    fs.writeFileSync(outFile, text)
    fs.writeFileSync(recordPathOf(outFile), recordText)
    // A copy outside the tree, so the table outlives the branch it was written on.
    const tmpCopy = path.join(TMP_DIR, path.basename(outFile))
    if (!args.noCopy) {
        fs.writeFileSync(tmpCopy, text)
        fs.writeFileSync(path.join(TMP_DIR, path.basename(recordPathOf(outFile))), recordText)
    }
    console.log(`[slow-reds] host ${host}; ${rows.length} slow red(s); families ` +
        countBy(rows, 'family').length)
    console.log(`[slow-reds] table: ${outFile}`)
    console.log(`[slow-reds] record: ${recordPathOf(outFile)} (comparable: ${comparison.comparable})`)
    if (!args.noCopy) console.log(`[slow-reds] copy:  ${tmpCopy}`)
    if (previous) console.log(`[slow-reds] compared against ${previous}`)
    return 0
}

try {
    process.exitCode = await main()
} catch (error) {
    console.error(`[slow-reds] ${error.message}`)
    process.exitCode = 2
}