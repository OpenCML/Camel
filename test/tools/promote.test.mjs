// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/promote.mjs` over a throwaway repository, with the layer, the cleanup and the publish
 * replaced by stubs. The repository carries a previous promotion's red table (promotion 4)
 * and its record, and a merge after the commit that record names.
 *
 * Read from the result: `start` returns at once while the worker goes on; `status` moves through
 * the phases to the verdict; a case the runner re-ran after a timeout is not red when the re-run
 * passed and is when it timed out again; a layer that was cut short, or whose reading lacks a case
 * of the previous reading, publishes nothing and names the cases; the layer's reading is the run the
 * job's own log names and not the newest file in the fetched directory -- a post-stage run's summary
 * beside it is not read in its place, a reading that was not sent back is reported as that, and a run
 * directory swept away after the run is found and named; a child past its limit ends the job in its
 * phase; the records name promotion 4's table; `cancel` and a worker killed without a chance to
 * clean up both leave no process of the job alive (the stub starts a grandchild whose pid is read
 * back) and free the lock; the publish command is handed exactly the measured sha.
 *
 * The tree-maker is a stub too: it makes the worktree and writes the machine-local settings file, as the
 * real one does, and the layer stub refuses a tree without that file, as the host tooling does. A
 * tree-maker that fails ends the job in the tree phase with what it said.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { isRedStatus } from './run-tests.mjs'
import { execFileSync, spawn, spawnSync } from '../../scripts/lib/child-process.mjs'
import { cardsByCase, knownByCardOf, misplacedCards, standingCards } from '../../scripts/lib/promotion-cards.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

import { acquireLock, Children, createJob, killJobProcesses, pidExists, readJob, startTimeOf, updateJob } from '../../scripts/lib/job.mjs'
import { sectionsOf } from './sections.mjs'
import { killProcessTree } from './kill-tree.mjs'
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = path.resolve(here, '..', '..', 'scripts', 'promote.mjs')
const IS_WINDOWS = process.platform === 'win32'

const checks = []

// The sections it runs (`--sections worker,compare`); naming none runs them all.
const want = await sectionsOf('promote', import.meta.url)

// A run that has to say where its time went: with `CAMEL_SELFCHECK_TRACE=1` each check is printed as
// it is recorded, with the seconds since the previous one, so a run that ends in a timeout names the
// check it stopped inside instead of ending in silence.
const TRACE = process.env.CAMEL_SELFCHECK_TRACE === '1'
let traceTick = Date.now()
function traced(name, holds, detail) {
    if (!TRACE) return
    const now = Date.now()
    const why = String(detail ?? '').replace(/\n/g, ' / ').slice(0, 400)
    console.log(`[check] ${((now - traceTick) / 1000).toFixed(2)}s ${holds ? 'ok  ' : 'FAIL'} ${name}${holds ? '' : ` [${why}]`}`)
    traceTick = now
}

function check(name, holds, detail) {
    traced(name, holds, detail)
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const slash = (p) => p.replace(/\\/g, '/')
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

function write(file, text) {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, text)
}

function commitAll(dir, message) {
    git(dir, ['add', '-A'])
    git(dir, ['-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', 'commit', '--quiet', '-m', message])
    return git(dir, ['rev-parse', 'HEAD'])
}

const root = tempDir('promote-', { keep: Boolean(process.env.PROMOTE_KEEP) })
const repo = path.join(root, 'repo')
const stubs = path.join(root, 'stubs')
fs.mkdirSync(repo, { recursive: true })
git(repo, ['init', '--quiet', '-b', 'main'])
git(repo, ['config', 'core.autocrlf', 'false'])
write(path.join(repo, 'a.txt'), 'a\n')
// The files that decide the verdict, copied from the orchestrating tree, so the measured commit carries the same tools.
const realRoot = path.resolve(here, '..', '..')
const listed = /const VERDICT_TOOLS = \[([^\]]*)\]/.exec(fs.readFileSync(tool, 'utf8'))
const names = listed ? [...listed[1].matchAll(/'([^']+)'/g)].map((m) => m[1]) : []
for (const file of names) write(path.join(repo, file), fs.readFileSync(path.join(realRoot, file), 'utf8').replace(/\r\n/g, '\n'))
write(path.join(repo, '.gitignore'), 'internal/tools/camel-gate.local.json\n')
// scripts/test.js (a verdict tool, copied above) hands its arguments to the runner; this one answers the
// back-end question the way a selection file with no limit does.
write(path.join(repo, 'test/runner.mjs'), "export function main() { console.log('(no limit: every back end)') }" + String.fromCharCode(10))

const first = commitAll(repo, 'first')
git(repo, ['update-ref', 'refs/remotes/origin/develop', first])
// A bare repository as this tree's own remote. The publish reads develop back from the remote after
// the push, so a test whose publish is a stub needs somewhere for that read to look: the stub moves
// this repository's develop, and the read-back is of a remote, not of the tree that wrote it.
const originRemote = path.join(root, 'origin.git')
git(root, ['init', '--quiet', '--bare', '-b', 'develop', originRemote])
git(repo, ['remote', 'add', 'origin', slash(originRemote)])
write(path.join(repo, 'internal/reports/2026-11-24-promotion-4-reds.tsv'), 'p\told_red\nq\tother_old_red\n')
write(path.join(repo, 'internal/reports/2026-11-24-promotion-4-durations.tsv'), "# plan_id\tcase\tstatus\tchild_ms\tslot_ms\np\tok\tpass\t1\t1\np\told_red\tfail\t1\t1\np\tknown\txfail\t1\t1\nq\tskipped\tskip\t1\t1\nq\tslow\tpass\t1\t1\n")
write(path.join(repo, 'internal/reports/2026-11-24-promotion-4.record.json'), JSON.stringify({ kind: 'promotion', promotion: 4, tip: first, pushed_develop_sha: first }))
commitAll(repo, 'reports of promotion 4')
git(repo, ['checkout', '--quiet', '-b', 'feature'])
write(path.join(repo, 'b.txt'), 'b\n')
// the table of entries that moved, as the tree at the tip holds it
write(path.join(repo, 'test/selection/moved-entries.json'), JSON.stringify({ entries: [{ old: 'q/slow', new: 'q/slow_renamed', plan: 'test/plans/q.plan.toml', split: false }] }))
commitAll(repo, 'feature work')
git(repo, ['checkout', '--quiet', 'main'])
git(repo, ['-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', 'merge', '--quiet', '--no-ff', '-m', 'merge feature', 'feature'])
const tip = git(repo, ['rev-parse', 'HEAD'])

// A second repository that holds the card table: a card is written there, and it is the one place a
// statement about which item owns a case is read from. The second row names a case whose entry has
// copies over several back ends, without naming a copy: it is the case's card.
const tableRepo = path.join(root, 'repo-card-table')
fs.cpSync(repo, tableRepo, { recursive: true })
write(
    path.join(tableRepo, 'internal/reports/2026-11-26-promotion-reds-cards.tsv'),
    '# plan\tentry\titem\np\told_red\tC-1204-214\nmodules.autodiff_library_reverse\tautodiff.scalar_weight_in_tensor_loop\tC-1206-491\n',
)
const tableTip = commitAll(tableRepo, 'the explicit card table')

// The gpu observation's cases, as the record names them: one row per case, keyed by case name. A
// summary that carries them is what a run on a host with a device writes; the promotion lists them and
// does not judge by them.
const GPU_CASE_NAMES = ['gpu_case_a', 'gpu_case_b', 'gpu_case_c', 'gpu_case_d', 'gpu_case_e', 'gpu_case_f']
const gpuReadingRecord = (names) => ({ cases: 'whole', reds: names.map((test) => ({ plan: 'gpu', test, plan_path: null })) })

// A second repository whose earlier promotion already carries gpu rows -- a table written before the
// promotion stopped writing them. They are the observation's rows, not the layer's: skipped when the
// table is read, so the six are neither known reds nor reds this reading lost.
const gpuRepo = path.join(root, 'repo-gpu-table')
fs.cpSync(repo, gpuRepo, { recursive: true })
write(
    path.join(gpuRepo, 'internal/reports/2026-11-25-promotion-5-reds.tsv'),
    '# 7 failed in this layer; 0 taken in as known; 7 left in this table; 6 red in the gpu observation\n' +
        '# plan\ttest\tclass\tevidence\n' +
        'p\told_red\texit\tstatus=fail\n' +
        GPU_CASE_NAMES.map((name) => `gpu\t${name}\tgpu\tgpu observation`).join('\n') +
        '\n',
)
write(path.join(gpuRepo, 'internal/reports/2026-11-25-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip: first, pushed_develop_sha: first, gpu: { read: true, reds: [...GPU_CASE_NAMES, 'gpu_gone'] } }))
const gpuTip = commitAll(gpuRepo, 'reports of promotion 5, which carries the gpu cases')

// Two repositories whose previous promotions read different back ends. Promotion 5 read fvm alone and
// holds a smaller red table than promotion 4; in the first repository promotion 4 read every back end,
// in the second it read fvm as well.
function backendsRepo(name, backendsOf4) {
    const dir = path.join(root, name)
    fs.cpSync(repo, dir, { recursive: true })
    write(path.join(dir, 'internal/reports/2026-11-25-promotion-5-reds.tsv'), 'p\told_red\n')
    write(path.join(dir, 'internal/reports/2026-11-25-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip: first, pushed_develop_sha: first, backends: { read: 'fvm' } }))
    write(path.join(dir, 'internal/reports/2026-11-24-promotion-4.record.json'), JSON.stringify({ kind: 'promotion', promotion: 4, tip: first, pushed_develop_sha: first, backends: { read: backendsOf4 } }))
    return { dir, tip: commitAll(dir, 'promotions 5 (fvm) and 4 (' + backendsOf4 + ')') }
}
const coveredRepo = backendsRepo('repo-backends-all', 'all')
const narrowRepo = backendsRepo('repo-backends-fvm', 'fvm')

// A previous promotion whose table holds one case that failed by exit code and one that a signal
// ended: the first may turn into a crash (a new crash), the second stays one (not new).
const crashRepo = path.join(root, 'repo-crash-table')
fs.cpSync(repo, crashRepo, { recursive: true })
write(
    path.join(crashRepo, 'internal/reports/2026-11-25-promotion-5-reds.tsv'),
    '# 3 failed in this layer; 0 taken in as known; 3 left in this table\n' +
        '# plan\ttest\tclass\tevidence\n' +
        'p\told_red\tassertion\tverification exited 1\n' +
        'p\twas_exit\texit\texpected exit 0, got exit 1\n' +
        'p\twas_signal\tsignal\texpected exit 0, got signal SIGSEGV (rc=139)\n',
)
write(path.join(crashRepo, 'internal/reports/2026-11-25-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip: first, pushed_develop_sha: first }))
const crashTip = commitAll(crashRepo, 'reports of promotion 5, whose reds are an exit and a signal')

// ---- the stubs: one for the layer, one for the publish
write(
    path.join(stubs, 'treemaker.mjs'),
    `import fs from 'node:fs'
import { execFileSync } from 'node:child_process'
const [repo, tree, sha, scenarioFile, ...hooks] = process.argv.slice(2)
const scenario = JSON.parse(fs.readFileSync(scenarioFile, 'utf8'))
fs.appendFileSync(scenario.trees, JSON.stringify({ tree, sha, hooks }) + '\\n')
if (scenario.treeHangs) await new Promise((resolve) => setTimeout(resolve, 600000))
if (scenario.treeFails) {
    console.log(scenario.treeFails)
    process.exit(3)
}
execFileSync('git', ['-C', repo, 'worktree', 'add', '--detach', tree, sha], { stdio: 'ignore' })
fs.mkdirSync(tree + '/internal/tools', { recursive: true })
fs.writeFileSync(tree + '/internal/tools/camel-gate.local.json', '{"sshHost":"stub"}')
`,
)
write(
    path.join(stubs, 'layer.mjs'),
    `import fs from 'node:fs'
import { spawn } from 'node:child_process'
const [worktree, scenarioFile] = process.argv.slice(2)
const scenario = JSON.parse(fs.readFileSync(scenarioFile, 'utf8'))
if (!fs.existsSync(worktree + '/internal/tools/camel-gate.local.json')) {
    console.log("the local settings file has no 'sshHost'")
    process.exit(2)
}
const grand = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 600000)'], { stdio: 'ignore' })
fs.appendFileSync(scenario.pids, JSON.stringify({ stub: process.pid, grandchild: grand.pid }) + '\\n')
// The name this run is called, printed before the work exactly as \`camel-remote\` prints it: the
// promotion reads the reading by this name, not by which file was written last.
const runName = scenario.runName ?? '20261129_000000_1_test'
if (!scenario.noRunName) console.log('[camel-remote] run name: ' + runName)
// The host's own name for itself, echoed as the tool echoes it: a run that is not told one prints nothing.
if (scenario.hostName) console.log('HOST_NAME=' + scenario.hostName)
// What a layer run prints as it goes: a plan line when it enters a plan, a case line when it starts
// one. The fixture prints them so a run that is ended in the middle leaves the same shape of log a
// real one does -- the last line is the case that was running, and the plan line above it is its plan.
for (const step of scenario.progress ?? []) {
    console.log('[PLAN] ' + step.plan_path + ': ' + step.plan)
    for (const name of step.cases) {
        console.log('[PASS] ' + name + ' (10 ms)')
        await new Promise((resolve) => setTimeout(resolve, step.ms ?? 200))
    }
}
await new Promise((resolve) => setTimeout(resolve, scenario.layerMs))
// A layer that a test holds open runs until the test writes the file it waits for, so what is asked of a
// promotion in flight does not race the machine.
while (scenario.layerUntil && !fs.existsSync(scenario.layerUntil)) await new Promise((resolve) => setTimeout(resolve, 100))
grand.kill()
const fetched = worktree + '/test/results/fetched'
const summary = (name, rows) => {
    fs.mkdirSync(fetched + '/' + name, { recursive: true })
    // \`reading_record\` is the run's own record of what it read: the plan's reds are in
    // \`test_timings\`, and the gpu observation's are rows of this field (\`plan\`, \`test\`,
    // \`plan_path\`), one per case. The verdict is the first's; the second is listed in the record.
    fs.writeFileSync(
        fetched + '/' + name + '/summary.json',
        JSON.stringify({ tier: scenario.tier ?? 'fast', build: scenario.build ?? 'release', test_timings: rows, ...(scenario.record ? { reading_record: scenario.record } : {}), ...(scenario.checks ? { checks: scenario.checks } : {}) }),
    )
}
if (!scenario.noSummary) summary(runName, scenario.rows)
// A later, shorter run in the same tree (a post-stage runner does exactly this): it writes its own
// directory after ours, so "the newest file" and "this run's file" are different answers. The pause
// is there so the later file's write time is strictly newer on every file system.
if (scenario.extraRun) {
    await new Promise((resolve) => setTimeout(resolve, 80))
    summary(scenario.extraRun.name, scenario.extraRun.rows)
}
// A run directory that was swept away after the run wrote it: its reading is gone from the tree.
if (scenario.dropNamed) fs.rmSync(fetched + '/' + runName, { recursive: true, force: true })
process.exit(scenario.layerExit ?? (scenario.rows.some((row) => row.status === 'fail') ? 1 : 0))
`,
)
write(
    path.join(stubs, 'listcases.mjs'),
    `import fs from 'node:fs'
const scenario = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
if (scenario.listFails) {
    console.error('no runner here')
    process.exit(2)
}
for (const row of scenario.treeCases ?? []) console.log(JSON.stringify(row))
console.log('cases: ' + (scenario.treeCases ?? []).length)
`,
)
write(
    path.join(stubs, 'publish.mjs'),
    `import fs from 'node:fs'
import { execFileSync } from 'node:child_process'
const [sha, worktree, file, bare] = process.argv.slice(2)
// A publish whose push fails: the network is down while the file beside the record exists.
if (fs.existsSync(file + '.down')) {
    console.error('fatal: unable to access the remote')
    process.exit(128)
}
fs.writeFileSync(file, JSON.stringify({ sha, worktree }))
// A publish that answers success without pushing: the record says the publish happened while the
// remote's develop is left where it was, and the read-back after the publish is what notices.
if (fs.existsSync(file + '.stay')) process.exit(0)
// What a publish leaves behind on its remote: develop moved to the commit it published. The
// promotion reads it back and compares it with the commit it measured. Pushed from the worktree,
// which is a checkout of that commit and so holds the object the ref has to name.
execFileSync('git', ['-C', worktree, 'push', '--quiet', '--force', bare, sha + ':refs/heads/develop'], { stdio: 'ignore' })
`,
)
// The profile compile check: it answers the scenario's `compileExit`, or the number in the
// file beside the scenario when there is one, so a second compile can answer differently from the first.
write(
    path.join(stubs, 'compile.mjs'),
    `import fs from 'node:fs'
const [tree, file] = process.argv.slice(2)
const scenario = JSON.parse(fs.readFileSync(file, 'utf8'))
fs.appendFileSync(file + '.compiled', tree + '\\n')
console.log('[camel-remote] run name: the-compile-run')
process.exit(fs.existsSync(file + '.exit') ? Number(fs.readFileSync(file + '.exit', 'utf8')) : scenario.compileExit ?? 0)
`,
)
write(
    path.join(stubs, 'cleanup.mjs'),
    `import fs from 'node:fs'
fs.appendFileSync(process.argv[2], 'cleaned\\n')
`,
)

// One `test_timings` row. A red one carries the two cells the runner writes for it -- the reason it
// decided, in one word, and the first line its failure carried -- because the promotion reads those
// and nothing else; a fixture that left them out would be a record published before those cells
// existed, which is a different reading on purpose (`rowOfOldRecord` below).
const row = (plan, test, status, extra = {}) => {
    const one = { plan, plan_path: `test/plans/${plan}.plan.toml`, test, tier: 'fast', status, red: isRedStatus(status), timed_out: false, child_ms: 10, slot_ms: 12, ...extra }
    if (!one.red || one.red_reason !== undefined) return one
    if (one.timed_out === true) return { ...one, red_reason: 'timeout', first_failure: `expected exit 0, got timeout after ${one.timeout_ms || 30000} ms` }
    if (one.signal) return { ...one, red_reason: 'signal', first_failure: `exited signal ${one.signal}, and this entry says nothing about the exit code: an entry expects the ordinary end of a process unless it writes \`expect_exit\`` }
    return { ...one, red_reason: 'assertion', first_failure: 'verification exited 1' }
}
// The shape of a record published before the runner wrote the reason cells: no `red_reason`, no
// `first_failure`, and plenty else for arithmetic to work from. A reading that recomputes the class
// from these would answer, so a reading that answers `not-recorded` is the one that does not guess.
const rowOfOldRecord = (plan, test, extra = {}) => ({
    plan,
    plan_path: `test/plans/${plan}.plan.toml`,
    test,
    tier: 'fast',
    status: 'fail',
    red: true,
    timed_out: false,
    child_ms: 10,
    slot_ms: 12,
    verify_ms: 54,
    cpu_ms: 1584.884,
    timeout_ms: 6000,
    cpu_limit_ms: 1500,
    cpu_margin_x: 0.946,
    cpu_margin_basis: 'timeout_margin',
    ...extra,
})
const BASE_ROWS = [
    row('p', 'ok', 'pass'),
    row('p', 'old_red', 'fail'),
    row('p', 'known', 'xfail'),
    row('q', 'skipped', 'skip'),
    // timed out in the layer, passed on the runner's own re-run: the row carries the final verdict
    row('q', 'slow', 'pass', { rerun: { first_timed_out: true, status: 'pass' } }),
]
// A timeout that ended the case twice, using almost none of its wall: the shape of a hang, and the
// reading that keeps it a red now that a timeout is judged by its CPU (see `HUNG_CPU_SHARE`).
const TWICE = [...BASE_ROWS.slice(0, 4), row('q', 'slow', 'fail', { timed_out: true, child_ms: 400, cpu_ms: 4, rerun: { first_timed_out: true, status: 'fail' } })]

let counter = 0
function scenario(overrides) {
    counter += 1
    const dir = path.join(root, `scenario-${counter}`)
    fs.mkdirSync(dir, { recursive: true })
    const doc = { layerMs: 50, rows: BASE_ROWS, pids: slash(path.join(dir, 'pids.jsonl')), trees: slash(path.join(dir, 'trees.jsonl')), ...overrides }
    write(path.join(dir, 'scenario.json'), JSON.stringify(doc))
    const q = (p) => `"${slash(p)}"`
    const args = [
        // A scenario may name another repository (one whose reports say more than the shared one):
        // its tip is the commit that repository's reports are read at.
        '--repo', doc.repo ?? repo,
        '--state-dir', path.join(dir, 'state'),
        '--tip', doc.tip ?? tip,
        // The layer the stub reads is the fast layer, and it says so: `promote.mjs` refuses a layer
        // command that names no tier, because a plan run with no tier reads the plan file's own default.
        '--layer', `node ${q(path.join(stubs, 'layer.mjs'))} "{worktree}" ${q(path.join(dir, 'scenario.json'))} --tier fast`,
        '--tree-maker', `node ${q(path.join(stubs, 'treemaker.mjs'))} "{repo}" "{tree}" {sha} ${q(path.join(dir, 'scenario.json'))}`,
        '--cleanup', `node ${q(path.join(stubs, 'cleanup.mjs'))} ${q(path.join(dir, 'cleanup.log'))}`,
        '--compile-command', `node ${q(path.join(stubs, 'compile.mjs'))} "{tree}" ${q(path.join(dir, 'scenario.json'))}`,
        '--publish-command', `node ${q(path.join(stubs, 'publish.mjs'))} {sha} "{worktree}" ${q(path.join(dir, 'published.json'))} ${q(originRemote)}`,
        '--list-cases-command', `node ${q(path.join(stubs, 'listcases.mjs'))} ${q(path.join(dir, 'scenario.json'))}`,
        '--no-fetch',
        '--heartbeat-interval', '1',
    ]
    return { dir, args, state: path.join(dir, 'state'), file: (name) => path.join(dir, name) }
}

function promote(sub, args, extra = [], env = null) {
    const started = Date.now()
    const run = spawnSync(process.execPath, [tool, sub, ...extra, ...args], {
        encoding: 'utf8',
        timeout: 60000,
        env: env ? { ...process.env, ...env } : process.env,
    })
    return { code: run.status, out: String(run.stdout || ''), err: String(run.stderr || ''), ms: Date.now() - started }
}

function status(s) {
    const run = promote('status', ['--repo', repo, '--state-dir', s.state], ['--json'])
    try {
        return { ...JSON.parse(run.out), _code: run.code }
    } catch {
        return { phase: `unreadable: ${run.out}${run.err}` }
    }
}

// The refusal as a caller reads it: the one line of fields beside the sentence, on stderr. A check
// that reads it cannot be moved by a reworded sentence.
const REFUSAL = 'PROMOTE_REFUSAL '
function refusalOf(run) {
    const line = String(run.err)
        .split('\n')
        .filter((one) => one.startsWith(REFUSAL))
        .pop()
    if (!line) return null
    try {
        return JSON.parse(line.slice(REFUSAL.length))
    } catch {
        return null
    }
}

/** The newest job's record as it lies on disk, or null while there is none to read. */
function recorded(s) {
    const jobs = path.join(s.state, 'promotion')
    try {
        const newest = fs.readdirSync(jobs).filter((name) => fs.existsSync(path.join(jobs, name, 'job.json'))).sort().pop()
        return newest ? JSON.parse(fs.readFileSync(path.join(jobs, newest, 'job.json'), 'utf8')) : null
    } catch {
        return null
    }
}

// `status` starts two programs, so between two of its answers the record on disk is read instead. It
// is asked when the record says what is waited for, when the worker is gone, and every three seconds.
async function until(s, wanted, ms = 60000) {
    const seen = []
    let asked = recorded(s) ? Date.now() : 0
    const stop = Date.now() + ms
    let job = null
    let missing = 0
    while (Date.now() < stop) {
        const now = recorded(s)
        const quiet = now && !wanted(now) && (!now.worker || pidExists(now.worker.pid)) && Date.now() - asked < 3000
        if (quiet) {
            if (seen[seen.length - 1] !== now.phase) seen.push(now.phase)
            await sleep(100)
            continue
        }
        job = status(s)
        asked = Date.now()
        if (seen[seen.length - 1] !== job.phase) seen.push(job.phase)
        if (wanted(job)) break
        // A job that was never made is not late: `start` writes the job before it returns, so a status
        // that cannot find one will not find one later either, and waiting a minute for it turns one
        // refusal into twelve minutes of silence.
        missing = String(job.phase || '').startsWith('unreadable:') ? missing + 1 : 0
        if (missing >= 5) break
        await sleep(300)
    }
    return { job, seen }
}

// What a promotion says about a finished measurement, asked of `judgeAndRecord` itself: the scenario's rows
// as the layer's summary, the scenario's repository, and no process of the promotion's own. A scenario that
// is about the comparison or the record uses this (`publishes` is whether a publish would follow); one about the start, the worker, a cancel, the lock or a
// publish runs the tool. The tree is the same for every scenario of one commit and is made once.
const measured = new Map()
async function judged(s, extra = []) {
    const words = [...s.args, ...extra]
    const said = (name) => (words.includes(name) ? words[words.lastIndexOf(name) + 1] : null)
    const at = { repo: path.resolve(said('--repo')), tip: said('--tip'), remote: said('--remote') ?? 'origin', develop: 'develop' }
    const { judgeAndRecord, layerBackends, layerPlans } = await import('../../scripts/promote.mjs')
    const work = path.join(s.state, 'promotion')
    const id = 'judged'
    const dir = path.join(work, id)
    const key = `${at.repo} ${at.tip}`
    fs.mkdirSync(dir, { recursive: true })
    if (!measured.has(key)) {
        const tree = path.join(root, `measured-${measured.size + 1}`)
        git(at.repo, ['worktree', 'add', '--quiet', '--detach', tree, at.tip])
        measured.set(key, { tree, reading: await layerBackends({ ...at, tree, dir }), plans: await layerPlans(tree) })
    }
    const { tree, reading, plans } = measured.get(key)
    fs.rmSync(path.join(tree, 'test/results'), { recursive: true, force: true })
    const doc = JSON.parse(fs.readFileSync(s.file('scenario.json'), 'utf8'))
    const summaryFile = path.join(dir, 'summary.json')
    const config = {
        ...at,
        publish: words.includes('--publish'),
        reports: 'internal/reports',
        reportsRef: said('--reports-ref'),
        listCasesCommand: said('--list-cases-command'),
        rerunAlone: said('--rerun-alone-command'),
        reread: said('--reread-command'),
        layerTimeout: 60,
        shortTimeout: 60,
        jobs: 8,
        compile: said('--compile-command'),
        cleanup: said('--cleanup'),
        publishCommand: said('--publish-command'),
        publishWorktree: said('--publish-worktree'),
        treeMaker: said('--tree-maker'),
        fetch: !words.includes('--no-fetch'),
    }
    createJob(work, id, { kind: 'promotion', tip: at.tip, phase: 'measure', worker: null, children: [], config, paths: { root: work, dir, tree, compileTree: path.join(work, 'tree-debug-info') }, compile: { exit: 0, seconds: 0 } })
    write(summaryFile, JSON.stringify({ tier: doc.tier ?? 'fast', build: doc.build ?? 'release', test_timings: doc.rows, ...(doc.record ? { reading_record: doc.record } : {}), ...(doc.checks ? { checks: doc.checks } : {}) }))
    let publishes = false
    try {
        const answer = await judgeAndRecord({
            config,
            repo: at.repo,
            tree,
            dir,
            tip: at.tip,
            children: new Children(dir),
            values: { worktree: tree, tip: at.tip, jobs: 8, repo: at.repo, remote: at.remote, develop: at.develop, sha: at.tip, backends: reading.text },
            setPhase: (phase) => updateJob(dir, { phase }),
            reading,
            backendsRead: { read: reading.text, why: reading.why, note: reading.note },
            layerPlanList: plans,
            layer: { code: doc.layerExit ?? (doc.rows.some((one) => one.status === 'fail') ? 1 : 0) },
            summaryFile,
            hostName: null,
            compiled: (needed) => (needed ? { exit: 0, seconds: 0 } : null),
        })
        publishes = answer.willPublish
        updateJob(dir, { phase: 'done' })
    } catch (error) {
        updateJob(dir, { phase: 'failed', failedPhase: readJob(dir).phase, error: error.message })
    }
    return { job: readJob(dir), publishes }
}

const ended = (job) => ['done', 'failed', 'cancelled', 'dead'].includes(job.phase)

function alive(pid) {
    try {
        process.kill(pid, 0)
        return true
    } catch (error) {
        return error.code === 'EPERM'
    }
}

function pidsOf(s) {
    let lines = []
    try {
        lines = fs.readFileSync(s.file('pids.jsonl'), 'utf8').split('\n').filter(Boolean).map((l) => JSON.parse(l))
    } catch {
        /* none yet */
    }
    return lines.flatMap((l) => [l.stub, l.grandchild])
}

async function waitForPids(s) {
    for (let i = 0; i < 100 && pidsOf(s).length === 0; i += 1) await sleep(200)
    // The worker has recorded the stub's own process by the time the stub has been running a moment.
    for (let i = 0; i < 50 && !(status(s).children || []).length; i += 1) await sleep(200)
    return pidsOf(s)
}

// A worker writes its own pid into `job.json` a moment after `start` returns. A test that kills the
// worker has to wait for that record, not for the stub the worker started: both are written by the
// same process, and which lands first is the worker's business, not the test's.
async function waitForWorker(s, ms = 30000) {
    const stop = Date.now() + ms
    let job = status(s)
    while (Date.now() < stop && !job.worker?.pid) {
        await sleep(200)
        job = status(s)
    }
    return job
}

async function gone(pids) {
    for (let i = 0; i < 25 && pids.some(alive); i += 1) await sleep(200)
    return pids.every((pid) => !alive(pid))
}

function hardKill(pid) {
    if (IS_WINDOWS) spawnSync('taskkill', ['/PID', String(pid), '/F'], { stdio: 'ignore', windowsHide: true })
    else process.kill(pid, 'SIGKILL')
}

const reportsOf = (job) => Object.fromEntries((job.files || []).map((file) => [path.basename(file).replace(/^\d{4}-\d{2}-\d{2}-/, ''), file]))

// ---- 1. a run whose only new red is a timeout that passes alone
if (want('worker')) {
{
    // Two cases taken in as known, listed out of order: the record names both, sorted.
    const twoKnown = [row('q', 'zeta', 'xfail'), row('p', 'ok', 'pass'), row('p', 'old_red', 'fail'), row('p', 'alpha', 'xfail'), row('q', 'skipped', 'skip'), row('q', 'slow', 'pass')]
    const s = scenario({ rows: twoKnown })
    promote('start', s.args)
    const { job } = await until(s, ended)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    check('two cases taken in as known are both named in the record, sorted, and the count agrees', JSON.stringify(record.readings?.known_names) === JSON.stringify(['p alpha', 'q zeta']) && record.readings.known === 2, JSON.stringify(record.readings))
}
{
    // The machine the host named is in the record's readings; a run whose host named none says null.
    const named = scenario({ hostName: 'build-host-7' })
    promote('start', named.args)
    const namedEnd = await until(named, ended)
    const namedFiles = reportsOf(namedEnd.job)
    const namedRecord = namedFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(namedFiles['promotion-5.record.json'], 'utf8')) : {}
    check('the host name the run printed is in the readings of the record and in the worker log', namedRecord.readings?.host === 'build-host-7' && fs.readFileSync(path.join(named.state, 'promotion', namedEnd.job.id, 'worker.log'), 'utf8').includes('[layer] host: build-host-7'), JSON.stringify(namedRecord.readings))
    const silent = scenario({})
    promote('start', silent.args)
    const silentEnd = await until(silent, ended)
    const silentFiles = reportsOf(silentEnd.job)
    const silentRecord = silentFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(silentFiles['promotion-5.record.json'], 'utf8')) : {}
    check('a run that printed no host name has host null in the readings', silentRecord.readings && Object.hasOwn(silentRecord.readings, 'host') && silentRecord.readings.host === null, JSON.stringify(silentRecord.readings))
}
{
    // Long enough for a status call to see the job running on a machine that is busy.
    const release = slash(path.join(root, 'in-flight.release'))
    const s = scenario({ layerMs: 10, layerUntil: release })
    const begun = promote('start', s.args)
    check('start prints the job id and the status command', /promotion job \S+ started/.test(begun.out) && /promote\.mjs status \S+/.test(begun.out), begun.out)
    const early = status(s)
    check('start returns before the worker finishes, and the worker keeps running', ['queued', 'tree', 'measure'].includes(early.phase) && early.worker && alive(early.worker.pid), JSON.stringify(early.phase))
    const second = promote('start', s.args)
    check('a second start while one runs is refused with exit 3', second.code === 3, `${second.code}: ${second.err}`)
    fs.writeFileSync(release, '')
    const { job, seen } = await until(s, ended)
    const walked = Object.keys(job.phases || {})
    check('status shows the job in flight and ends at done, and job.json lists the phases in order', early.phase !== 'done' && seen[seen.length - 1] === 'done' && walked.join() === 'tree,measure,compare,records', `${seen.join(' > ')} | ${walked.join()}`)
    check('the verdict is "no new red" when the only new red timed out and passes on re-run', job.phase === 'done' && job.verdict === 'no new red' && job.newReds.length === 0, `${job.phase} ${job.verdict} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`)
    check('the promotion re-runs nothing: the layer stub ran once', pidsOf(s).length === 2, JSON.stringify(pidsOf(s)))
    const files = reportsOf(job)
    check('the three records are written under promotion 5', ['promotion-5-reds.tsv', 'promotion-5-durations.tsv', 'promotion-5.record.json'].every((n) => files[n] && fs.existsSync(files[n])), Object.keys(files).join(', '))
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    check('the record names promotion 4\'s table, the measured tip, and a baseline red this reading holds no row for is unread, not vanished', record.comparison?.against === '2026-11-24-promotion-4-reds.tsv' && record.tip === tip && record.comparison.new_reds === 0 && record.comparison.vanished_reds === 0 && record.comparison.unread_reds === 1 && record.comparison.unread_red_names.join() === 'q other_old_red' && /1 red copies of the baseline were not read here/.test(record.comparison.unread_note || ''), JSON.stringify(record.comparison))
    check('the record accounts for the timeout: one green, none still red, counts add up', record.timeouts_rerun?.count === 1 && record.timeouts_rerun.green.join() === 'q/slow' && record.timeouts_rerun.still_red_not_timeout.length === 0 && record.timeouts_rerun.run_alone === true && record.timeouts_rerun.promotion_reran_plans === false && /plan runner/.test(record.timeouts_rerun.rerun_by), JSON.stringify(record.timeouts_rerun))
    check('the readings count the final verdicts of the layer', record.readings?.total === 5 && record.readings.pass === 2 && record.readings.fail === 1 && record.readings.skip === 1 && record.readings.known === 1, JSON.stringify(record.readings))
    const reds = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8') : ''
    const durations = files['promotion-5-durations.tsv'] ? fs.readFileSync(files['promotion-5-durations.tsv'], 'utf8') : ''
    check('the red table holds plan id and case, and the durations hold every case', reds === '# 2 failed in this layer; 1 taken in as known; 2 left in this table, 1 not read here and carried from the baseline\n# plan\ttest\tclass\tevidence\np\told_red\tassertion\tverification exited 1\nq\tother_old_red\tunread\tthe baseline held this as a red; this reading did not read it, so it stays a red until a reading finds it green\n' && durations.split('\n').filter((l) => l && !l.startsWith('#')).length === 5, `${JSON.stringify(reds)} / ${durations.split('\n').length} lines`)
    check('the lock is free and no publish happened', !fs.existsSync(path.join(s.state, 'promotion', 'lock')) && !fs.existsSync(s.file('published.json')))
}

// ---- 1a. a baseline red this reading read as a third state: kept, named, and not a fixed red
if (want('worker')) {
{
    // `p/old_red` is a red of the baseline table (`q/other_old_red` is the copy this reading does not
    // hold). Here the same copy comes back `notcomparable`: read, and judged neither way.
    const thirdState = [
        row('p', 'ok', 'pass'),
        row('p', 'old_red', 'notcomparable'),
        row('p', 'known', 'xfail'),
        row('q', 'skipped', 'skip'),
        row('q', 'slow', 'pass', { rerun: { first_timed_out: true, status: 'pass' } }),
    ]
    const s = scenario({ rows: thirdState })
    // The publish is asked for, so the reading below is the one a publish gate sees: the third state
    // has to leave the count of new reds where it was, and the promotion has to publish the record.
    const begun = promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    const comparison = record.comparison || {}
    check(
        'a baseline red this reading read as not comparable is neither vanished nor unread, and its name is in the record',
        comparison.unjudgeable_reds === 1 &&
            (comparison.unjudgeable_red_names || []).join() === 'p old_red' &&
            comparison.vanished_reds === 0 &&
            comparison.unread_reds === 1,
        JSON.stringify(comparison),
    )
    check(
        'and it is not a new red: the verdict stays "no new red"',
        comparison.new_reds === 0 && job.verdict === 'no new red',
        `${job.phase} ${job.verdict} ${JSON.stringify(comparison.new_reds)} ${job.error ?? ''}`,
    )
    const reds = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8') : ''
    check(
        'the red table keeps its row, marked with the verdict the runner gave it',
        /^p\told_red\tnotcomparable\t/m.test(reds) && /2 left in this table, 1 read as not comparable, 1 not read here and carried from the baseline/.test(reds),
        JSON.stringify(reds),
    )
    // The gate itself, on this one-off fixture: the same promotion that names an unjudgeable red
    // publishes, with the same exit code a reading without one gets. The list is on the record; it
    // does not decide anything.
    check(
        'an unjudgeable red does not hold the publish: the job ends by publishing, as it does without one',
        begun.code === 0 &&
            job.phase === 'done' &&
            job.verdict === 'no new red' &&
            fs.existsSync(s.file('published.json')) &&
            !fs.existsSync(path.join(s.state, 'promotion', 'lock')),
        `${begun.code} ${job.phase} ${job.verdict} published=${fs.existsSync(s.file('published.json'))} ${job.error ?? ''}`,
    )
}
}

}
// ---- 1b. the trees come from the tree-maker, with the hooks only where something is pushed from
if (want('worker')) {
{
    const s = scenario({})
    promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    const made = fs.existsSync(s.file('trees.jsonl')) ? fs.readFileSync(s.file('trees.jsonl'), 'utf8').split(/\r?\n/).filter(Boolean).map((l) => JSON.parse(l)) : []
    check('a layer that needs the settings file in its tree runs, because the tree-maker wrote it', job.phase === 'done' && job.verdict === 'no new red', `${job.phase} ${job.verdict} ${job.error ?? ''}`)
    check('the measuring, compile and publish trees are made with their hooks, all at the tip', made.length === 3 && made.every((m) => m.hooks.length === 0) && made.every((m) => m.sha === tip), JSON.stringify(made))
}
{
    const s = scenario({ treeFails: "the local settings file has no 'sshHost'" })
    promote('start', s.args)
    const { job } = await until(s, ended)
    check('a tree-maker that fails ends the job in the tree phase with its message, not as a layer failure', job.phase === 'failed' && job.failedPhase === 'tree' && /sshHost/.test(job.error || '') && /measuring tree/.test(job.error || ''), `${job.phase} ${job.failedPhase} ${job.error}`)
    check('and nothing ran after it, the lock is free and the remote run is cleaned', !fs.existsSync(s.file('pids.jsonl')) && !job.phases?.measure && !fs.existsSync(path.join(s.state, 'promotion', 'lock')) && fs.existsSync(s.file('cleanup.log')))
}

}
// ---- 2. new reds: a timeout that fails again, and a plain new red
if (want('compare')) {
{
    const s = scenario({ rows: [...TWICE, row('p', 'brand_new', 'fail')] })
    const { job } = await judged(s)
    check('a case that timed out twice (the runner re-ran it) and a plain new red are both new reds', job.verdict === 'new red' && job.newReds.includes('p brand_new') && job.newReds.includes('q slow'), `${job.verdict} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`)
    check('new reds list the merges in range for bisecting', (job.mergesInRange || []).some((line) => line.includes('merge feature')), JSON.stringify(job.mergesInRange))
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : { comparison: {}, timeouts_rerun: { still_red_not_timeout: [] } }
    check('the record of a promotion with new reds says so and its timeout is still red', record.comparison.new_reds === 2 && record.timeouts_rerun.still_red_not_timeout[0]?.case === 'q/slow' && /timed out again/.test(record.timeouts_rerun.still_red_not_timeout[0].reason), JSON.stringify(record.comparison))
}

}
// ---- 2b. the record names the tier the summary says it measured, and a reading of another tier
if (want('compare')) {
// than the previous promotion's is not compared against it
{
    const s = scenario({ tier: 'all' })
    const { job } = await judged(s)
    check('a reading of the all tier against a fast promotion is refused, naming both tiers', job.phase === 'failed' && /measured the all tier and promotion 4 the fast tier/.test(job.error || ''), `${job.phase} ${job.error ?? ''}`)
}
// A layer run may hold more layers than the promotion before it (a merge reading of `fast,slow` after
// a promotion of `fast`). Its extra layer was never measured, so a red there is a first reading of it,
// not a case this promotion made red: refused as another tier, a legal reading is thrown away and the
// promotion is not published at all.
{
    const s = scenario({
        tier: 'fast,slow',
        rows: [...BASE_ROWS, row('q', 'only_read_now', 'fail', { tier: 'slow' })],
    })
    const { job } = await judged(s)
    check('a reading that adds a layer is compared over the layers both readings hold, not refused', job.phase === 'done' && job.verdict === 'no new red', `${job.phase} ${job.verdict} ${job.error ?? ''}`)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : { comparison: {} }
    check(
        'a red of the added layer is recorded as a first reading of it: neither new nor known, and named',
        record.comparison?.new_reds === 0 &&
            record.comparison.first_read_reds === 1 &&
            record.comparison.first_read_names?.join() === 'q only_read_now' &&
            record.comparison.tier_previous === 'fast' &&
            record.comparison.tier_this_reading === 'fast,slow' &&
            record.comparison.layers_added?.join() === 'slow' &&
            record.comparison.layers_compared?.join() === 'fast',
        JSON.stringify(record.comparison),
    )
}
{
    // The same widened reading, with a red the layer both readings hold: that one is new and stops it.
    const s = scenario({
        tier: 'fast,slow',
        rows: [...BASE_ROWS, row('q', 'only_read_now', 'fail', { tier: 'slow' }), row('p', 'brand_new', 'fail')],
    })
    const { job } = await judged(s)
    check(
        'in a reading that adds a layer, a red of a layer both readings hold is still new',
        job.verdict === 'new red' && job.newReds?.join() === 'p brand_new' && !job.newReds.includes('q only_read_now'),
        `${job.verdict} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`,
    )
}
{
    const s = scenario({})
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    check('the record names the tier its summary measured', record.tier === 'fast', JSON.stringify(record.tier))
}

// ---- a red is known by the case it belongs to and the card that owns it, not by the back end
// An entry measured over several back ends is one case per back end, and one defect makes all of them
// red. A card is written in one place -- the card table in the reports directory, read from the measured
// tip -- and a claim cannot be handed to a run: there is no argument that passes one. The rule never
// widens past the case, and never without a card.
const CARD_READING_ROWS = [...BASE_ROWS, row('p', 'old_red.jit', 'fail'), row('p', 'other_case.jit', 'fail')]
const byCard = (job, files) => {
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : { comparison: {} }
    return { record, known: record.comparison?.known_by_card || [] }
}
{
    // A run cannot be handed a claim: the card table is the one place a claim is written, so the old
    // argument is not an argument at all and the start refuses it before anything is measured.
    const s = scenario({})
    const refused = promote('start', [...s.args, '--reds', 'p\told_red\tC-1204-214', '--reason', 'fixture'])
    check(
        'a claim cannot be passed to a run',
        refused.code === 2 && /unknown argument '--reds'/.test(refused.err),
        `exit ${refused.code} ${refused.err.trim()}`,
    )
}
{
    // One row for a case whose entry is measured over two back ends: the row names the case, not the
    // copies, and both copies are known by it. A card that covered one back end only would leave the
    // other counted as a new red, which is one defect counted twice.
    const s = scenario({
        repo: tableRepo,
        tip: tableTip,
        rows: [
            ...BASE_ROWS,
            row('modules.autodiff_library_reverse', 'autodiff.scalar_weight_in_tensor_loop.fvm', 'fail'),
            row('modules.autodiff_library_reverse', 'autodiff.scalar_weight_in_tensor_loop.nvm', 'fail'),
        ],
    })
    const { job } = await judged(s)
    const { known } = byCard(job, reportsOf(job))
    check(
        'one card row, without a back end, answers for every copy of its case',
        job.verdict === 'no new red' &&
            (job.newReds || []).length === 0 &&
            known.length === 2 &&
            known.every((one) => one.card === 'C-1206-491'),
        `${job.verdict} ${JSON.stringify(job.newReds)} ${JSON.stringify(known)} ${job.error ?? ''}`,
    )
}
{
    // The same reading with no card anywhere: the copy the table does not hold is a new red, and so is
    // any copy of a case no card names -- the rule is not "a plan with one known red is exempt".
    const s = scenario({ rows: CARD_READING_ROWS })
    const { job } = await judged(s)
    const { known } = byCard(job, reportsOf(job))
    check(
        'without a card the other back end copy is still a new red',
        job.verdict === 'new red' &&
            (job.newReds || []).join() === 'p old_red.jit,p other_case.jit' &&
            known.length === 0,
        `${job.verdict} ${JSON.stringify(job.newReds)} ${JSON.stringify(known)}`,
    )
}
{
    // The card table names a card for a case no other statement covers.
    const s = scenario({ repo: tableRepo, tip: tableTip, rows: CARD_READING_ROWS })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : { comparison: {} }
    const known = record.comparison?.known_by_card || []
    check(
        'the card table answers for a case no other statement names',
        job.verdict === 'new red' && (job.newReds || []).join() === 'p other_case.jit' && known.length === 1 && known[0].case === 'p old_red.jit',
        `${job.verdict} ${JSON.stringify(job.newReds)} ${JSON.stringify(known)} ${job.error ?? ''}`,
    )
}
{
    // A case the previous red table did not hold, red now, under a card: not new (the card answers for
    // it), but named in `turned_red_with_card`. A red the previous table already held stays out of it.
    const s = scenario({
        repo: tableRepo,
        tip: tableTip,
        rows: [
            ...BASE_ROWS,
            row('modules.autodiff_library_reverse', 'autodiff.scalar_weight_in_tensor_loop.fvm', 'fail'),
        ],
    })
    const { job } = await judged(s)
    const { record } = byCard(job, reportsOf(job))
    const turned = record.comparison?.turned_red_with_card
    check(
        'a red that turned red under a card is named, and a red the previous table held is not',
        job.verdict === 'no new red' &&
            record.comparison?.new_reds === 0 &&
            Array.isArray(turned) &&
            turned.length === 1 &&
            turned[0].card === 'C-1206-491' &&
            /autodiff.scalar_weight_in_tensor_loop/.test(turned[0].case) &&
            !turned.some((one) => one.case === 'p old_red'),
        `${job.verdict} ${JSON.stringify(turned)} ${job.error ?? ''}`,
    )
}
{
    const s = scenario({})
    const { job } = await judged(s)
    const { record } = byCard(job, reportsOf(job))
    check(
        'turned_red_with_card is always present, an empty list when nothing turned red under a card',
        Array.isArray(record.comparison?.turned_red_with_card) && record.comparison.turned_red_with_card.length === 0,
        JSON.stringify(record.comparison?.turned_red_with_card),
    )
}

// ---- the gpu observation is not this comparison's: one red is judged in one place
// The layer's reds are rows of `test_timings`; the gpu observation is a second plan run and its reds
// are rows of the run's own record. The run's own gate compares those with
// `internal/tools/gpu-plans.exceptions.txt` -- a gpu red is known or news there -- so a promotion that
// judged them too would decide one red twice: a case the layer measured would arrive once as a layer
// red and once as an observation, and a case the layer did not measure would be counted as new here
// as well. So the record's gpu rows change nothing: not the verdict, not the counts, not a row of the
// table.
{
    const plain = scenario({ rows: BASE_ROWS })
    const { job: plainJob } = await judged(plain)
    const plainFiles = reportsOf(plainJob)
    const plainReds = plainFiles['promotion-5-reds.tsv'] ? fs.readFileSync(plainFiles['promotion-5-reds.tsv'], 'utf8') : ''
    const s = scenario({ rows: BASE_ROWS, record: gpuReadingRecord(GPU_CASE_NAMES) })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : { comparison: {} }
    const reds = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8') : ''
    check(
        'a reading that carries six gpu reds is judged exactly as the same reading without them',
        job.phase === 'done' && job.verdict === plainJob.verdict && reds === plainReds,
        `${job.phase} ${job.verdict} / ${plainJob.verdict}\n${reds}\n---\n${plainReds}`,
    )
    check(
        'no gpu name is called a new red, and none is called a first reading',
        (job.newReds || []).every((name) => !name.startsWith('gpu ')) &&
            (record.comparison.first_read_reds ?? 0) === 0 &&
            record.comparison.new_reds === 0,
        `${JSON.stringify(job.newReds)} ${JSON.stringify(record.comparison)}`,
    )
    check(
        'the record names the gpu reds, and says there was no earlier reading to compare them with',
        record.gpu?.read === true && record.gpu.reds.join() === GPU_CASE_NAMES.join() && record.gpu.new_reds === null,
        JSON.stringify(record.gpu),
    )
    check(
        'the table holds no gpu row: the observation is not written into it',
        !reds.split('\n').some((line) => line.startsWith('gpu\t')) && !/gpu observation/.test(reds),
        reds,
    )
}
// A table an earlier promotion wrote with gpu rows is not a table of layer reds. Those rows are the
// observation's, judged by its own gate; read here they would make the layer's reading say it lost
// six reds that were never the layer's. A table written before this rule holds them, and they are
// skipped: the six are neither known nor vanished, and the seventh case the record names is not news.
{
    // A sweep that got no slot is not a sweep that found nothing.
    const s = scenario({ rows: BASE_ROWS, checks: [{ name: 'gpu-plans', plan: 'gpu', status: 'skipped', excerpt: ['not run (state=noslot)'] }] })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    check('a gpu sweep that did not run is recorded as not read, with its reason', record.gpu?.read === false && /noslot/.test(record.gpu.why), JSON.stringify(record.gpu))
}
{
    // A gpu red beside a layer red in one reading: the observation's row is skipped and the layer's red
    // is still refused -- skipping one is not a wider door for the other.
    const s = scenario({ rows: [...BASE_ROWS, row('p', 'brand_new', 'fail')], record: gpuReadingRecord(GPU_CASE_NAMES) })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const reds = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8') : ''
    check(
        'a gpu red beside a layer red: the observation is skipped and the layer red is still refused',
        job.verdict === 'new red' &&
            (job.newReds || []).join() === 'p brand_new' &&
            reds.split('\n').some((line) => line === 'p\tbrand_new\tassertion\tverification exited 1') &&
            !reds.split('\n').some((line) => line.startsWith('gpu\t')) &&
            !/gpu observation/.test(reds),
        `${job.verdict} ${JSON.stringify(job.newReds)} ${JSON.stringify(reds)} ${job.error ?? ''}`,
    )
}
{
    const s = scenario({
        repo: gpuRepo,
        tip: gpuTip,
        rows: BASE_ROWS,
        record: gpuReadingRecord([...GPU_CASE_NAMES, 'gpu_case_g']),
    })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-6.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-6.record.json'], 'utf8')) : { comparison: {} }
    check(
        'the gpu red the last promotion that read them did not have is named, with the one that is no longer red',
        record.gpu?.against === 5 && record.gpu.new_reds.join() === 'gpu_case_g' && record.gpu.no_longer_red.join() === 'gpu_gone',
        JSON.stringify(record.gpu),
    )
    check(
        'a gpu row of an older table is neither known nor vanished, and its cases are not news',
        job.verdict === 'no new red' &&
            (job.newReds || []).length === 0 &&
            record.comparison.new_reds === 0 &&
            (record.comparison.vanished_reds ?? 0) === 0,
        `${job.verdict} ${JSON.stringify(job.newReds)} ${JSON.stringify(record.comparison)}`,
    )
}

{
    // A sweep that skipped most of its cases names no red, and says nothing about the earlier ones.
    const s = scenario({
        repo: gpuRepo,
        tip: gpuTip,
        rows: BASE_ROWS,
        checks: [{ name: 'gpu-plans', plan: 'gpu', status: 'skipped', excerpt: ['total=187 pass=27 fail=0 skip=160 refused=0; not comparable: 0; red: 0'] }],
    })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-6.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-6.record.json'], 'utf8')) : {}
    check(
        'a gpu sweep that skipped cases without naming them keeps the earlier reds as not read, and calls none of them gone',
        record.gpu?.read === true && record.gpu.no_longer_red.length === 0 && record.gpu.unread.join() === [...GPU_CASE_NAMES, 'gpu_gone'].sort().join(),
        JSON.stringify(record.gpu),
    )
}

{
    // The row names what it skipped and what the machine refused: those two earlier reds are not read,
    // and the others ran and passed.
    const s = scenario({
        repo: gpuRepo,
        tip: gpuTip,
        rows: BASE_ROWS,
        checks: [
            {
                name: 'gpu-plans',
                plan: 'gpu',
                status: 'skipped',
                excerpt: [
                    'total=9 pass=6 fail=1 skip=2 refused=1; not comparable: 0; red: 0',
                    'not run, the machine refused its resources: gpu_case_b: out of memory',
                    'skipped: gpu_case_a, other.jit',
                    'red: none',
                ],
            },
        ],
    })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const record = files['promotion-6.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-6.record.json'], 'utf8')) : {}
    check(
        'an earlier gpu red is not read only when its case did not run, and is no longer red when it ran',
        record.gpu?.unread?.join() === 'gpu_case_a,gpu_case_b' &&
            record.gpu.no_longer_red.join() === [...GPU_CASE_NAMES.slice(2), 'gpu_gone'].sort().join(),
        JSON.stringify(record.gpu),
    )
}

}
// ---- 3. a --publish with a new red publishes nothing; with none, exactly the measured sha
if (want('publish')) {
{
    const s = scenario({ rows: TWICE })
    promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    check('--publish with a new red publishes nothing', job.verdict === 'new red' && !fs.existsSync(s.file('published.json')), `${job.verdict} ${job.error ?? ''}`)
}
{
    const s = scenario({})
    const begun = promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    const published = fs.existsSync(s.file('published.json')) ? JSON.parse(fs.readFileSync(s.file('published.json'), 'utf8')) : null
    check('--publish with no new red calls the publish command with exactly the measured sha', job.phase === 'done' && published?.sha === tip, `${job.phase} ${job.error ?? ''} ${JSON.stringify(published)} ${begun.err}`)
    const recordCommit = job.published?.recordCommit
    check('the publish tree carries the record above the tip, and the tip is what was published', recordCommit && recordCommit !== tip && git(repo, ['merge-base', '--is-ancestor', tip, recordCommit]) === '' && git(repo, ['show', '--name-only', '--format=', recordCommit]).includes('promotion-5.record.json'), `${recordCommit}`)
    // The per-case times are a reading, not a record: they are committed above the records commit, on
    // the record branch, so the records-only merge that reaches integration never carries them.
    const recordBranch = job.published?.recordBranch
    const landingFiles = recordCommit ? git(repo, ['show', '--name-only', '--format=', recordCommit]) : ''
    const branchFiles = recordBranch ? git(repo, ['ls-tree', '-r', '--name-only', recordBranch, '--', 'internal/reports']) : ''
    check(
        'the per-case times stay on the record branch, above the commit that lands',
        recordBranch &&
            branchFiles.includes('-promotion-5-durations.tsv') &&
            !landingFiles.includes('-promotion-5-durations.tsv') &&
            git(repo, ['merge-base', '--is-ancestor', recordCommit, recordBranch]) === '',
        `branch ${recordBranch}: [${branchFiles}]; landing commit: [${landingFiles}]`,
    )
    const publishedFiles = reportsOf(job)
    const publishedRecord = publishedFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(publishedFiles['promotion-5.record.json'], 'utf8')) : {}
    check(
        'the record says which branch the times are readable from, beside the path inside it',
        typeof publishedRecord.durations_file === 'string' &&
            publishedRecord.durations_file.endsWith('-promotion-5-durations.tsv') &&
            publishedRecord.durations_on === recordBranch,
        JSON.stringify({ durations_file: publishedRecord.durations_file, durations_on: publishedRecord.durations_on, recordBranch }),
    )
}

}
// ---- 4. cancel leaves no process of the job alive
if (want('cancel')) {
{
    const s = scenario({ layerMs: 120000 })
    promote('start', s.args)
    const pids = await waitForPids(s)
    const before = status(s)
    check('the stub layer is running with a grandchild', pids.length === 2 && pids.every(alive) && before.phase === 'measure', `${JSON.stringify(pids)} ${before.phase}`)
    const worker = before.worker?.pid
    const cancelled = promote('cancel', ['--repo', repo, '--state-dir', s.state])
    check('cancel ends the stub, its grandchild and the worker', cancelled.code === 0 && worker !== undefined && (await gone([...pids, worker])), `${cancelled.out}${cancelled.err}`)
    const after = status(s)
    check('a cancelled job is marked cancelled, its remote run is cleaned and its lock is free', after.phase === 'cancelled' && fs.existsSync(s.file('cleanup.log')) && !fs.existsSync(path.join(s.state, 'promotion', 'lock')), `${after.phase}`)
    await sleep(2500)
    check('a cancelled job stays cancelled (no late heartbeat revives it)', status(s).phase === 'cancelled')
    const again = promote('start', s.args)
    check('a new start works after the cancel', again.code === 0, again.err)
    promote('cancel', ['--repo', repo, '--state-dir', s.state])
}

}
// ---- 5. a worker killed with no chance to clean up
if (want('worker')) {
{
    const s = scenario({ layerMs: 120000 })
    promote('start', s.args)
    const pids = await waitForPids(s)
    const job = await waitForWorker(s)
    check('the worker is recorded before it is killed', Boolean(job.worker?.pid), `${job.phase} ${JSON.stringify(job.worker ?? null)}`)
    if (job.worker?.pid) hardKill(job.worker.pid)
    await sleep(500)
    // Where a child dies with the parent that started it (Windows puts children in a job object that
    // ends them), the hard kill leaves nothing to clean up; elsewhere the stub and its grandchild
    // are orphans, which is the case the recorded pids are for.
    if (!IS_WINDOWS) check('after a hard kill the stub and its grandchild are still running (the worker could not clean up)', pids.every(alive), `alive=${pids.filter(alive)} of ${pids}`)
    check('the lock is still on disk until status looks', fs.existsSync(path.join(s.state, 'promotion', 'lock')))
    const seen = status(s)
    check('status reports the worker dead and says why', seen.phase === 'dead' && /gone/.test(seen.endedBecause || ''), `${seen.phase} ${seen.endedBecause}`)
    const goneNow = await gone(pids)
    check('status ended the processes the dead worker left and freed the lock', goneNow && !fs.existsSync(path.join(s.state, 'promotion', 'lock')) && fs.existsSync(s.file('cleanup.log')), `gone=${goneNow} lock=${fs.existsSync(path.join(s.state, 'promotion', 'lock'))} cleanup=${fs.existsSync(s.file('cleanup.log'))} children=${JSON.stringify(job.children)} alive=${pids.filter(alive)} pids=${pids}`)
    const again = promote('start', s.args)
    check('a new start works after a dead job', again.code === 0, `${again.out}${again.err}`)
    promote('cancel', ['--repo', repo, '--state-dir', s.state])
}

}
// ---- 6. a start does not wait for a dead holder of the lock
if (want('worker')) {
{
    const s = scenario({ layerMs: 120000 })
    promote('start', s.args)
    const pids = await waitForPids(s)
    hardKill(status(s).worker.pid)
    await sleep(500)
    const again = promote('start', s.args)
    check('start reclaims the lock of a dead worker without being asked to look first', again.code === 0, `${again.out}${again.err}`)
    promote('cancel', ['--repo', repo, '--state-dir', s.state])
    await gone(pidsOf(s))
    void pids
}

}
// ---- 7. a worker that stops beating is dead even though its process is alive
if (want('worker')) {
{
    const s = scenario({ layerMs: 120000 })
    const args = s.args.map((a, i, all) => (all[i - 1] === '--heartbeat-interval' ? '60' : a))
    promote('start', [...args, '--heartbeat-limit', '3'])
    const pids = await waitForPids(s)
    await sleep(4500)
    const seen = status(s)
    check('a live worker that has not beaten within the limit is reported dead', seen.phase === 'dead' && /heartbeat/.test(seen.endedBecause || ''), `${seen.phase} ${seen.endedBecause}`)
    check('and its processes are ended', await gone(pids))
}

}
// ---- 7b. what a dead worker leaves is ended by the recorded pids, whatever started it
if (want('worker')) {
{
    const lonely = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 600000)'], { detached: true, stdio: 'ignore' })
    lonely.unref()
    await sleep(500)
    const left = { worker: null, children: [{ pid: lonely.pid, start: startTimeOf(lonely.pid), label: 'layer' }] }
    check('the recorded pid of an orphan is ended with its tree', alive(lonely.pid) && killJobProcesses(left).ended.includes(lonely.pid) && (await gone([lonely.pid])))
    const reused = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 600000)'], { detached: true, stdio: 'ignore' })
    reused.unref()
    await sleep(500)
    const stale = { worker: null, children: [{ pid: reused.pid, start: '1999-01-01T00:00:00.0000000Z', label: 'layer' }] }
    check('a pid whose start time is not the recorded one is a different process and is left alone', killJobProcesses(stale).ended.length === 0 && alive(reused.pid))
    killProcessTree(reused)
}

}
// ---- 2b. every status but pass, skip and known is red
if (want('compare-reads')) {
{
    const s = scenario({ rows: [...BASE_ROWS, row('p', 'odd', 'error'), row('p', 'crashed', 'crash')] })
    const { job } = await judged(s)
    check('a status other than pass, skip and known counts as red', job.verdict === 'new red' && job.newReds.includes('p odd') && job.newReds.includes('p crashed'), `${job.verdict} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`)
}

}
// ---- 2c. a reading that is not complete publishes nothing and names what is missing
if (want('compare-reads')) {
{
    // The layer is cut short (exit 2: nothing started or the transcript is short) after two rows.
    const s = scenario({ rows: BASE_ROWS.slice(0, 2), layerExit: 2 })
    promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    check('a layer that exits as cut short fails the job in the measure phase, with its exit code', job.phase === 'failed' && job.failedPhase === 'measure' && /exited 2/.test(job.error || ''), `${job.phase} ${job.failedPhase} ${job.error}`)
    check('and names every case of the previous reading that the partial summary lacks', ['p/known', 'q/skipped', 'q/slow'].every((name) => (job.error || '').includes(name)) && !(job.error || '').includes('p/ok,'), job.error)
    check('and records and publishes nothing, frees the lock and cleans the remote run', !job.files && !job.verdict && !fs.existsSync(s.file('published.json')) && !fs.existsSync(path.join(s.state, 'promotion', 'lock')) && fs.existsSync(s.file('cleanup.log')))
}
{
    // The layer exits 11: the plan run finished, and a check that decides came back red. The reading
    // is complete -- which check is red is in that run's `checks` rows -- so 11 is not "cut short".
    const s = scenario({ layerExit: 11 })
    const { job } = await judged(s, ['--publish'])
    check('a layer that exits 11 for a red deciding check is a finished run, not a cut-short one', job.phase === 'done' && !/cut short/.test(job.error || ''), `${job.phase} ${job.error}`)
}
{
    // The layer exits 0 or 1 like a finished run, but a case of the previous reading is not in it.
    const s = scenario({ rows: BASE_ROWS.filter((r) => r.test !== 'skipped') })
    const { job, publishes } = await judged(s, ['--publish'])
    const files = reportsOf(job)
    const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    check('a finished layer whose reading lacks a case of the previous reading is recorded and may be published, and the record names the case', job.phase === 'done' && (record.missing_cases || []).join() === 'q/skipped' && publishes, `${job.phase} ${job.error}`)
    check('and the log lists the missing case by name', fs.readFileSync(path.join(s.state, 'promotion', job.id, 'worker.log'), 'utf8').includes('[absent] missing: q/skipped'), job.id)
}

}
// ---- 2c'. three kinds of absence from a reading
if (want('compare-reads')) {
{
    const without = (...names) => BASE_ROWS.filter((r) => !names.includes(r.test))
    const read = (job) => {
        const files = reportsOf(job)
        return files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
    }
    const logOf = (s, job) => {
        const file = job?.id ? path.join(s.state, 'promotion', job.id, 'worker.log') : null
        return file && fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }
    // 1. a case the moved-entries table maps to a name the reading holds is not absent
    const a = scenario({ rows: [...without('slow'), row('q', 'slow_renamed', 'pass')] })
    const renamed = await judged(a)
    check('a case that moved to a name this reading holds is not absent, and the record names the move', renamed.job.phase === 'done' && read(renamed.job).renamed_cases?.join() === 'q/slow -> q/slow_renamed', `${renamed.job.phase} ${renamed.job.error}`)
    // an entry whose plan now names its back ends is read under one name per back end, and is not absent
    const spread = await judged(scenario({ rows: [...without('slow'), row('q', 'slow.nvm', 'pass'), row('q', 'slow.fvm', 'pass')] }))
    check('an entry that now names its back ends is not absent, and the record names its copies', spread.job.phase === 'done' && read(spread.job).renamed_cases?.join() === 'q/slow -> q/slow.fvm, q/slow.nvm' && !read(spread.job).missing_cases, `${spread.job.phase} ${spread.job.error} ${JSON.stringify(read(spread.job).renamed_cases)}`)
    // 2. a case still in the plan tree under another tier has left the layer: listed, not judged
    const b = scenario({ rows: without('skipped'), treeCases: [{ name: 'q/skipped', tier: 'slow' }] })
    const left = await judged(b)
    const leftRecord = read(left.job)
    check('a case the plan tree still holds under another tier left the layer: the job is not failed and the record lists it', left.job.phase === 'done' && leftRecord.left_this_layer_cases?.length === 1 && leftRecord.left_this_layer_cases[0].case === 'q/skipped' && leftRecord.left_this_layer_cases[0].tier === 'slow' && !leftRecord.accepted_missing_cases, `${left.job.phase} ${left.job.error} ${JSON.stringify(leftRecord.left_this_layer_cases)}`)
    // 3. a case the tree no longer has and nothing maps is gone: recorded as missing, not refused
    const c = scenario({ rows: without('known'), treeCases: [{ name: 'q/skipped', tier: 'slow' }] })
    const gone = await judged(c)
    check('a case neither mapped nor in the plan tree is gone: the job is recorded and the record names it', gone.job.phase === 'done' && read(gone.job).missing_cases?.join() === 'p/known', `${gone.job.phase} ${gone.job.error}`)
    // all three at once: only the third is listed as missing
    const d = scenario({ rows: [...without('slow', 'skipped', 'known'), row('q', 'slow_renamed', 'pass')], treeCases: [{ name: 'q/skipped', tier: 'perf' }] })
    const mixed = await judged(d)
    check('with the three kinds together only the lost case is listed as missing', mixed.job.phase === 'done' && read(mixed.job).missing_cases?.join() === 'p/known' && read(mixed.job).renamed_cases?.length === 1 && read(mixed.job).left_this_layer_cases?.length === 1, `${mixed.job.phase} ${mixed.job.error}`)
    const e = scenario({ rows: [...without('slow', 'skipped'), row('q', 'slow_renamed', 'pass')], treeCases: [{ name: 'q/skipped', tier: 'perf' }] })
    const mixedOk = await judged(e)
    const mixedRecord = read(mixedOk.job)
    check('and without the lost case the mixed reading is recorded with both lists and no missing case', mixedOk.job.phase === 'done' && mixedRecord.renamed_cases?.length === 1 && mixedRecord.left_this_layer_cases?.length === 1 && !mixedRecord.missing_cases, `${mixedOk.job.phase} ${mixedOk.job.error}`)
    // a listing that fails leaves the cases absent and the log says why
    const f = scenario({ rows: without('skipped'), listFails: true })
    const unlisted = await judged(f)
    check('when the plan tree cannot be listed the case stays missing and the log says so', unlisted.job.phase === 'done' && read(unlisted.job).missing_cases?.join() === 'q/skipped' && /could not be listed/.test(logOf(f, unlisted.job)), `${unlisted.job.phase} ${unlisted.job.error}`)
}

}
// ---- 2c'''. a removal the tree's own table declares is listed with its reason
if (want('compare-reads')) {
{
    // One declaration, one reading: the table already names a removal with its reason, so a promotion
    // that reads its rename half reads this half too.
    const declaring = path.join(root, 'repo-declared-removed')
    fs.cpSync(repo, declaring, { recursive: true })
    write(
        path.join(declaring, 'test/selection/moved-entries.json'),
        JSON.stringify({
            entries: [
                { old: 'q/slow', new: 'q/slow_renamed', plan: 'test/plans/q.plan.toml', split: false },
                { old: 'q/skipped', removed: true, why: 'the entry it ran left the tree and has no successor' },
            ],
        }),
    )
    const declaringTip = commitAll(declaring, 'declare an entry removed')
    const s = scenario({ repo: declaring, tip: declaringTip, rows: BASE_ROWS.filter((r) => r.test !== 'skipped') })
    const { job } = await judged(s)
    const declaredFiles = reportsOf(job)
    const declaredRecord = declaredFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(declaredFiles['promotion-5.record.json'], 'utf8')) : {}
    const declaredList = declaredRecord.declared_removed_cases || []
    check(
        'a case the moved-entries table declares removed is listed with its reason, not as missing',
        job.phase === 'done' && declaredList.length === 1 && declaredList[0].case === 'q/skipped',
        `${job.phase} ${job.error} ${JSON.stringify(declaredList)}`,
    )
    check(
        'and the record carries the reason the table gives for it',
        /has no successor/.test(declaredList[0]?.why || ''),
        JSON.stringify(declaredList),
    )
    // The other half of the pair: the same reading against a tree that declares nothing is recorded
    // with the case listed as missing.
    const plain = scenario({ rows: BASE_ROWS.filter((r) => r.test !== 'skipped') })
    const listedPlain = await judged(plain)
    const plainFiles = reportsOf(listedPlain.job)
    const plainRecord = plainFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(plainFiles['promotion-5.record.json'], 'utf8')) : {}
    check(
        'a case nothing declares removed is recorded as missing, by name, and the job is not refused',
        listedPlain.job.phase === 'done' && (plainRecord.missing_cases || []).join() === 'q/skipped',
        `${listedPlain.job.phase} ${listedPlain.job.error}`,
    )
}
}

// ---- 2c''. every red line says why it is red, and the table says what it is a part of
if (want('compare-reads')) {
{
    // The margin rule's own sentence, as the runner prints it, and the first line a failed
    // verification arrives with (`verifyFailureLines`: `verification exited <code>`, then its
    // output on the next line). Both are the runner's shapes, quoted, not composed here: the table's
    // evidence cell is the run's own first line, so a fixture with a line invented here would not be
    // testing the copy.
    const MARGIN_SENTENCE =
        'used 1585 ms of CPU against a 6000 ms timeout, below the 4x margin: the bound is the work\'s own time, ' +
        'not a bound (raise it with a stated reason, or make the test do less). The wall clock read 1674 ms, ' +
        'which on a shared host is the neighbours\''
    const ASSERTION_SENTENCE = 'verification exited 1'
    // The five numbers below are one real row from the 158-case reading: `cpu_ms 1584.884` against
    // `timeout_ms 6000` is `cpu_ms * 4 > timeout_ms`, so arithmetic on the row alone calls it a
    // margin -- and the runner that made the verdict called it an assertion. Reading the class out of
    // the numbers is how the same red came to have two names.
    const onTheLine = { verify_ms: 54, cpu_ms: 1584.884, timeout_ms: 6000, cpu_limit_ms: 1500, cpu_margin_x: 0.946, cpu_margin_basis: 'timeout_margin' }
    const rows = [
        ...BASE_ROWS.slice(0, 4),
        row('q', 'slow', 'pass'),
        rowOfOldRecord('r', 'old_record'),
        row('r', 'late', 'fail', { timed_out: true, child_ms: 400, cpu_ms: 3, timeout_ms: 30000 }),
        row('r', 'killed', 'fail', { signal: 'SIGSEGV' }),
        row('r', 'asserted', 'fail', { verify_ms: 12, red_reason: 'assertion', first_failure: ASSERTION_SENTENCE }),
        row('r', 'on_the_line', 'fail', { ...onTheLine, red_reason: 'assertion', first_failure: ASSERTION_SENTENCE }),
        row('r', 'margin', 'fail', { ...onTheLine, red_reason: 'cpu-margin', first_failure: MARGIN_SENTENCE }),
        row('r', 'plain', 'fail', { red_reason: 'exit', first_failure: 'exited exit 1, and this entry says nothing about the exit code: an entry expects the ordinary end of a process unless it writes `expect_exit`' }),
    ]
    const s = scenario({ rows })
    const { job } = await judged(s)
    const files = reportsOf(job)
    const table = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8').split('\n') : []
    // plan/case -> { class, evidence }: the two cells, in the order the table writes them. The
    // evidence cell may itself hold a tab (a failure line can), so the rest of the line is one cell.
    const cells = new Map(
        table
            .filter((line) => line && !line.startsWith('#') && line.split('\t').length >= 3)
            .map((line) => {
                const [plan, test, cls, ...rest] = line.split('\t')
                return [`${plan}/${test}`, { cls, evidence: rest.join('\t') }]
            }),
    )
    check(
        'each red line takes its class and its evidence from the run\'s own two cells',
        cells.get('r/late')?.cls === 'timeout' &&
            cells.get('r/late')?.evidence === 'expected exit 0, got timeout after 30000 ms' &&
            cells.get('r/killed')?.cls === 'signal' &&
            cells.get('r/killed')?.evidence === 'exited signal SIGSEGV, and this entry says nothing about the exit code: an entry expects the ordinary end of a process unless it writes `expect_exit`' &&
            cells.get('r/plain')?.cls === 'exit' &&
            cells.get('r/plain')?.evidence === 'exited exit 1, and this entry says nothing about the exit code: an entry expects the ordinary end of a process unless it writes `expect_exit`',
        JSON.stringify([...cells]),
    )
    check(
        'a real assertion is an assertion, and its line is the sentence the run printed',
        cells.get('r/asserted')?.cls === 'assertion' && cells.get('r/asserted')?.evidence === ASSERTION_SENTENCE,
        JSON.stringify(cells.get('r/asserted')),
    )
    check(
        'a case the margin rule made red is a cpu-margin, quoting its sentence',
        cells.get('r/margin')?.cls === 'cpu-margin' && cells.get('r/margin')?.evidence === MARGIN_SENTENCE,
        JSON.stringify(cells.get('r/margin')),
    )
    check(
        // The case the arithmetic could not separate: 1584.884 ms of CPU against a 6000 ms timeout.
        // It is an assertion, because the run that judged it said so, and the row's numbers say
        // nothing about which rule the failure came from.
        'an assertion that also sits inside the margin line stays an assertion: the class is the run\'s word, not arithmetic',
        cells.get('r/on_the_line')?.cls === 'assertion' &&
            cells.get('r/on_the_line')?.evidence === ASSERTION_SENTENCE &&
            cells.get('r/on_the_line')?.cls !== 'cpu-margin',
        JSON.stringify(cells.get('r/on_the_line')),
    )
    check(
        'a record written before the reason cells says so, in words, instead of being worked out',
        cells.get('r/old_record')?.cls === 'not-recorded' && cells.get('r/old_record')?.evidence === 'the record predates the reason column',
        JSON.stringify(cells.get('r/old_record')),
    )
    // A record older than the reason column has no such column, and it answers `not-recorded`.
    check(
        'and the fields it does carry are not read as a substitute for the cells',
        !['assertion', 'cpu-margin', 'timeout', 'signal', 'exit'].includes(cells.get('r/old_record')?.cls || ''),
        JSON.stringify(cells.get('r/old_record')),
    )
    check('the table opens with the denominator: failed in the layer, taken in as known, left', table[0] === '# 9 failed in this layer; 1 taken in as known; 9 left in this table, 1 not read here and carried from the baseline', table[0])
}

}
// ---- 2d. a child that hangs past its limit ends the job in that phase, with no process left
if (want('worker')) {
{
    const s = scenario({ layerMs: 120000 })
    promote('start', [...s.args, '--layer-timeout', '3'])
    const pids = await waitForPids(s)
    const { job } = await until(s, ended)
    check('a layer past its limit fails the job in the measure phase, naming the limit', job.phase === 'failed' && job.failedPhase === 'measure' && /layer step ran past its limit of 3 s/.test(job.error || ''), `${job.phase} ${job.failedPhase} ${job.error}`)
    check('and the layer, its grandchild and the worker are gone, the lock is free', pids.length === 2 && (await gone([...pids, job.worker.pid])) && !fs.existsSync(path.join(s.state, 'promotion', 'lock')), `${JSON.stringify(pids)}`)
}
{
    const s = scenario({ treeHangs: true })
    promote('start', [...s.args, '--short-timeout', '3'])
    const { job } = await until(s, ended)
    check('a tree-maker past its limit fails the job in the tree phase, naming the limit', job.phase === 'failed' && job.failedPhase === 'tree' && /tree step ran past its limit of 3 s/.test(job.error || ''), `${job.phase} ${job.failedPhase} ${job.error}`)
    check('and nothing ran after it and the lock is free', !job.phases?.measure && !fs.existsSync(path.join(s.state, 'promotion', 'lock')))
}

}
// ---- 2e. a process whose start time was never recorded is not killed
if (want('worker')) {
{
    const lonely = spawn(process.execPath, ['-e', 'setTimeout(() => {}, 600000)'], { detached: true, stdio: 'ignore' })
    lonely.unref()
    await sleep(500)
    const unrecorded = { worker: null, children: [{ pid: lonely.pid, start: null, label: 'layer' }] }
    const outcome = killJobProcesses(unrecorded)
    check('a recorded pid with no start time is reported and left running', outcome.ended.length === 0 && outcome.unknown.includes(lonely.pid) && alive(lonely.pid), JSON.stringify(outcome))
    killProcessTree(lonely)
}

}
// ---- 2f. two contenders that both saw the same dead holder: exactly one takes the lock
if (want('cancel')) {
{
    const lockDir = path.join(root, 'race-lock')
    fs.mkdirSync(lockDir, { recursive: true })
    fs.writeFileSync(path.join(lockDir, 'owner.json'), JSON.stringify({ jobId: 'dead', pid: 1 }))
    const holds = (holder) => holder.jobId !== 'dead'
    let second = null
    let nested = false
    // The first contender has read the dead holder; before it removes anything, the second
    // contender runs through its whole acquisition.
    const first = acquireLock(lockDir, { jobId: 'a', pid: 2 }, (holder) => {
        if (!nested) {
            nested = true
            second = acquireLock(lockDir, { jobId: 'b', pid: 3 }, holds)
        }
        return holds(holder)
    })
    const holder = JSON.parse(fs.readFileSync(path.join(lockDir, 'owner.json'), 'utf8'))
    check("of two contenders for a dead holder's lock only the one that removed it first holds it", second?.ok === true && first.ok === false && holder.jobId === 'b', `${JSON.stringify(first)} ${JSON.stringify(second)} ${JSON.stringify(holder)}`)
}

}
// ---- 8. the comparison is against the immediately previous promotion
if (want('compare-reads')) {
{
    // Promotion 5 has a record but no red table: promotion 4's table is not the previous promotion's.
    git(repo, ['checkout', '--quiet', '-b', 'gap'])
    write(path.join(repo, 'internal/reports/2026-11-26-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip: first, pushed_develop_sha: first }))
    const gapTip = commitAll(repo, 'a promotion with a record and no table')
    git(repo, ['checkout', '--quiet', 'main'])
    const s = scenario({})
    const gapArgs = s.args.map((a, i, all) => (all[i - 1] === '--tip' ? gapTip : a))
    promote('start', gapArgs)
    const { job } = await until(s, ended)
    check('a previous promotion with a record and no red table is an error, not a comparison with an older table', job.phase === 'failed' && /promotion 5 has a record but no red table/.test(job.error || ''), `${job.phase} ${job.error}`)
    check('a failed job frees the lock and cleans the remote run', !fs.existsSync(path.join(s.state, 'promotion', 'lock')) && fs.existsSync(s.file('cleanup.log')))
}
{
    // Promotion 5 was refused: its table and record are in the tree, and its record names no develop
    // it pushed. The baseline is what develop holds -- promotion 4 -- and 5's number stays taken.
    git(repo, ['checkout', '--quiet', '-b', 'refused'])
    write(path.join(repo, 'internal/reports/2026-11-26-promotion-5-reds.tsv'), 'p\told_red\np\tonly_in_refused\n')
    write(path.join(repo, 'internal/reports/2026-11-26-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip: first }))
    const refusedTip = commitAll(repo, 'a refused promotion filed in the tree')
    git(repo, ['checkout', '--quiet', 'main'])
    const s = scenario({})
    const { job } = await judged(s, ['--tip', refusedTip])
    check(
        'a promotion that did not publish is not the baseline: the comparison is with the last one develop holds, and the number after the refused one is used',
        job.phase === 'done' && /promotion-4-reds\.tsv$/.test(job.comparedWith || '') && job.promotion === 6,
        `${job.phase} ${job.comparedWith} ${job.promotion} ${job.error ?? ''}`,
    )
}

}
if (want('compare-reads')) {
{
    // This reading reads every back end. Promotion 5 read fvm alone, so the baseline is promotion 4, which read all.
    const s = scenario({ repo: coveredRepo.dir, tip: coveredRepo.tip })
    const { job } = await judged(s)
    const recordFile = reportsOf(job)['promotion-6.record.json']
    const record = recordFile ? JSON.parse(fs.readFileSync(recordFile, 'utf8')) : { comparison: {} }
    check(
        'the baseline is the newest promotion that read every back end this reading reads, not the newest one',
        job.phase === 'done' && /promotion-4-reds\.tsv$/.test(job.comparedWith || '') && /promotion 4: promotion 5 read fvm/.test(job.baselineNote || '') && record.comparison.against === job.comparedWith,
        job.phase + ' ' + job.comparedWith + ' ' + job.baselineNote + ' ' + (job.error ?? ''),
    )
}
{
    // Neither earlier promotion read every back end: the newest is used, and the note says what it lacks.
    const s = scenario({ repo: narrowRepo.dir, tip: narrowRepo.tip })
    const { job } = await judged(s)
    check(
        'with no promotion reading every back end, the newest is the baseline and the note says what it lacks',
        job.phase === 'done' && /promotion-5-reds\.tsv$/.test(job.comparedWith || '') && /baseline only read fvm, which does not cover every back end it did not read/.test(job.baselineNote || ''),
        job.phase + ' ' + job.comparedWith + ' ' + job.baselineNote + ' ' + (job.error ?? ''),
    )
}
}
// ---- 9. a start reads the layer itself, on the tip, and says so
if (want('cancel')) {
{
    // A normal start records the layer run as the source.
    const u = scenario({})
    promote('start', u.args)
    const ran = await until(u, ended)
    const ranFiles = reportsOf(ran.job)
    const ranRecord = ranFiles['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(ranFiles['promotion-5.record.json'], 'utf8')) : {}
    check('a start runs the layer and records it as the reading source', ranRecord.reading_source === 'layer run' && fs.existsSync(u.file('pids.jsonl')), JSON.stringify(ranRecord.reading_source))
}

}
// ---- 10. `publish --job` publishes a finished job on the reading it already has
if (want('publish')) {
{
    const finished = async (overrides = {}, extra = []) => {
        const s = scenario(overrides)
        const { job } = await judged(s, extra)
        return { s, job }
    }
    const publishJob = (s, job, extra = []) => promote('publish', ['--repo', repo, '--state-dir', s.state, '--job', job.id, ...extra])
    const readRecord = (job) => JSON.parse(fs.readFileSync(reportsOf(job)['promotion-5.record.json'], 'utf8'))
    const refusedWith = (run, pattern) => run.code === 2 && pattern.test(run.err) && run.err.trim().split('\n').length === 1
    const lockFree = (s) => !fs.existsSync(path.join(s.state, 'promotion', 'lock'))
    // The card table the publish reads: on the integration tip, as it is in this tree -- written after
    // the reds it names were found, which is why the publish reads it there and not on the measured
    // tree. The commit is made on this repository and the branch leaves the measured tip where it was.
    const integrationCards = (() => {
        const at = git(repo, ['rev-parse', 'HEAD'])
        write(path.join(repo, 'internal/reports/2026-11-27-promotion-reds-cards.tsv'), '# plan\tentry\titem\np\told_red\tC-1204-214\n')
        const sha = commitAll(repo, 'the card table of the reds that are known')
        git(repo, ['reset', '--quiet', '--hard', at])
        git(repo, ['update-ref', 'refs/remotes/origin/integration', sha])
        return sha
    })()

    {
        const s = scenario()
        promote('start', s.args)
        const { job } = await until(s, ended)
        check('a job started without --publish published nothing', job.phase === 'done' && !fs.existsSync(s.file('published.json')) && !job.published, `${job.phase}`)
        // The job says which plans the whole fast layer holds (`list`, `count`, `hash`) and whether that
        // count agreed with what the run itself printed. The stub tree has no plan tree, so the honest
        // reading is zero with the reason -- and both steps must be there, each with its own record: the
        // measure step writes `steps.measure`, the records step `steps.records`, and a step that replaced
        // the `steps` object (instead of its own key) would leave only itself.
        const jobFile = JSON.parse(fs.readFileSync(path.join(s.state, 'promotion', job.id, 'job.json'), 'utf8'))
        check(
            'the job records the plan list, its count and a digest of the plans it read',
            Boolean(jobFile.plans) &&
                Array.isArray(jobFile.plans.list) &&
                jobFile.plans.count === 0 &&
                /^[0-9a-f]{64}$/.test(jobFile.plans.hash || '') &&
                /no test\/plans/.test(jobFile.plans.note || ''),
            JSON.stringify(jobFile.plans || null),
        )
        check(
            'the measure step and the records step each keep their own record, and their plan digests agree',
            Boolean(jobFile.steps?.measure) &&
                Boolean(jobFile.steps?.records) &&
                jobFile.steps.records.plans?.hash === jobFile.steps.measure.plans?.hash &&
                jobFile.steps.records.promotion === 5,
            JSON.stringify(Object.keys(jobFile.steps || {})),
        )
        const run = publishJob(s, job)
        const published = fs.existsSync(s.file('published.json')) ? JSON.parse(fs.readFileSync(s.file('published.json'), 'utf8')) : null
        const after = status(s)
        const record = readRecord(after)
        check('publish --job calls the job\'s publish command with exactly the measured sha, and exits 0', run.code === 0 && published?.sha === tip, `${run.code} ${run.out}${run.err} ${JSON.stringify(published)}`)
        check('the job records that the publish came later and by this subcommand, and stays done', after.phase === 'done' && after.published?.sha === tip && after.published.later === true && /promote\.mjs publish/.test(after.published.by), JSON.stringify(after.published))
        check('the promotion record carries what a publish writes, and says it came after the measurement', record.pushed_develop_sha === tip && record.pushed_as === 'develop' && /after the measurement/.test(record.published_by || ''), JSON.stringify(record))
        const recordCommit = after.published?.recordCommit
        check('the publish tree carries the record above the tip', recordCommit && git(repo, ['show', '--name-only', '--format=', recordCommit]).includes('promotion-5.record.json'), `${recordCommit}`)
        check('the lock is free afterwards', lockFree(s))
        fs.rmSync(s.file('published.json'))
        const again = publishJob(s, after)
        check('a job that already published is refused, in one sentence, and nothing is published again', refusedWith(again, /already published/) && !fs.existsSync(s.file('published.json')), `${again.code} ${again.err}`)
    }
    {
        // A publish that fails after the measurement leaves the measurement standing and says what failed.
        const s = scenario()
        fs.writeFileSync(s.file('published.json.down'), '')
        promote('start', [...s.args, '--publish'])
        const { job } = await until(s, ended)
        check(
            'a publish that fails after the measurement leaves the job done with the verdict, and records the failure and when',
            job.phase === 'done' && job.verdict && !job.published && !job.error && /128/.test(job.publishError?.message || '') && !Number.isNaN(Date.parse(job.publishError?.at)) && !fs.existsSync(s.file('published.json')) && lockFree(s),
            JSON.stringify({ phase: job.phase, verdict: job.verdict, error: job.error, publishError: job.publishError }),
        )
        const shown = promote('status', ['--repo', repo, '--state-dir', s.state, job.id])
        check('status says the measurement is complete and the publish failed, with the reason', /publish failed at .*128/.test(shown.out), shown.out)
        fs.rmSync(s.file('published.json.down'))
        const run = publishJob(s, job)
        const after = recorded(s)
        check('publish --job then publishes that job, and the recorded failure is cleared', run.code === 0 && after.phase === 'done' && after.published?.sha === tip && !after.publishError && fs.existsSync(s.file('published.json')), `${run.code} ${run.out}${run.err} ${JSON.stringify(after.publishError)}`)
        fs.rmSync(s.file('published.json'))
        const again = publishJob(s, after)
        check('and publishing it again is refused as already published', refusedWith(again, /already published/) && !fs.existsSync(s.file('published.json')), `${again.code} ${again.err}`)
    }
    {
        // A publish command that answers success but does not move the remote's develop. The record
        // would say a promotion was published and the remote would say otherwise, so the publish is
        // refused at the read-back and the job stays unpublished. The remote is put where the measured
        // commit is not first: a develop that happened to be at the tip would let a publish that never
        // pushed through, and the check would be measuring the fixture rather than the tool.
        const s = scenario()
        git(originRemote, ['update-ref', 'refs/heads/develop', first])
        const { job } = await judged(s)
        write(s.file('published.json.stay'), '')
        const refused = publishJob(s, job)
        const stayed = git(repo, ['ls-remote', 'origin', 'refs/heads/develop']).split(/\s+/)[0]
        check(
            'a publish that answers success without moving develop is refused, exit 2, naming the branch and the commit it measured',
            refused.code === 2 && /after the publish \S+\/\S+ is [0-9a-f]{40}, not the measured [0-9a-f]{40}/.test(refused.err) && stayed === first,
            `${refused.code} ${refused.err} remote=${stayed} first=${first}`,
        )
        const stopped = status(s)
        check(
            'and the job stays unpublished with that reason, so a later attempt may still publish it',
            stopped.phase === 'done' && !stopped.published && /after the publish /.test(stopped.publishError?.message || ''),
            JSON.stringify({ phase: stopped.phase, published: stopped.published ?? null, publishError: stopped.publishError ?? null }),
        )
        fs.rmSync(s.file('published.json.stay'))
        const run = publishJob(s, job)
        const after = recorded(s)
        check(
            'and once the publish moves develop, the same job publishes: the refusal was the read-back',
            run.code === 0 && after.phase === 'done' && after.published?.sha === tip && !after.publishError,
            `${run.code} ${run.out}${run.err} ${JSON.stringify(after.published ?? null)}`,
        )
    }
    {
        // A job recorded the old way (failed in the publish, no publishError) is accepted too.
        const s = scenario()
        const { job } = await judged(s)
        const file = path.join(s.state, 'promotion', job.id, 'job.json')
        const old = JSON.parse(fs.readFileSync(file, 'utf8'))
        fs.writeFileSync(file, JSON.stringify({ ...old, phase: 'failed', failedPhase: 'publish', error: 'git exited 128' }, null, 2))
        const run = publishJob(s, job)
        const after = recorded(s)
        check('a job recorded as failed in its publish, with a complete reading, is published by publish --job and becomes done', run.code === 0 && after.phase === 'done' && !after.error && !after.failedPhase && after.published?.sha === tip, `${run.code} ${run.out}${run.err} ${after.phase}`)
    }
    {
        const s = scenario({ layerMs: 120000 })
        promote('start', s.args)
        await waitForPids(s)
        const running = status(s)
        const run = publishJob(s, running)
        check('a job that is still running is refused as not finished, and keeps its lock', refusedWith(run, /not finished/) && !fs.existsSync(s.file('published.json')) && !lockFree(s), `${run.code} ${run.err}`)
        promote('cancel', ['--repo', repo, '--state-dir', s.state])
        const cancelled = status(s)
        const again = publishJob(s, cancelled)
        check('a cancelled job is refused as not finished', refusedWith(again, /not finished \(phase cancelled\)/), `${again.err}`)
        await gone(pidsOf(s))
    }
    {
        const { s, job } = await finished({ rows: BASE_ROWS.slice(0, 2), layerExit: 2 })
        const run = publishJob(s, job)
        check('a job whose layer was cut short (no complete reading) is refused', job.phase === 'failed' && refusedWith(run, /not finished \(phase failed\)/) && !fs.existsSync(s.file('published.json')), `${run.err}`)
    }
    {
        const { s, job } = await finished({ rows: TWICE })
        const run = publishJob(s, job)
        check('a job that found a new red is refused', job.verdict === 'new red' && refusedWith(run, /new red/) && !fs.existsSync(s.file('published.json')) && lockFree(s), `${run.err}`)
    }
    {
        const { s, job } = await finished()
        const file = reportsOf(job)['promotion-5.record.json']
        const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
        fs.writeFileSync(file, JSON.stringify({ ...doc, scope: 'test/plans/smoke' }))
        const narrow = publishJob(s, job)
        check('a reading that is not of the whole plan tree is refused', refusedWith(narrow, /whole fast layer/) && !fs.existsSync(s.file('published.json')), `${narrow.err}`)
        fs.rmSync(file)
        const gone1 = publishJob(s, job)
        check('a job with no readable record is refused as not a complete reading', refusedWith(gone1, /complete reading/) && lockFree(s), `${gone1.err}`)
    }
    {
        const { s, job } = await finished()
        const file = reportsOf(job)['promotion-5.record.json']
        const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
        fs.writeFileSync(file, JSON.stringify({ ...doc, tier: 'all' }))
        const run = publishJob(s, job)
        check('a reading of another tier than the previous promotion\'s is refused, naming both', refusedWith(run, /measured the all tier and promotion 4 the fast tier/) && !fs.existsSync(s.file('published.json')), `${run.err}`)
    }
    {
        // A real remote: develop is fetched, the push goes to it and is read back.
        const bare = path.join(root, 'remote.git')
        git(root, ['init', '--quiet', '--bare', '-b', 'develop', bare])
        git(repo, ['remote', 'add', 'up', bare])
        git(repo, ['push', '--quiet', 'up', `${first}:refs/heads/develop`])
        const real = (s) => s.args.filter((arg, i, all) => !['--no-fetch', '--publish-command'].includes(arg) && all[i - 1] !== '--publish-command')
        const s = scenario({})
        promote('start', [...real(s), '--remote', 'up'])
        const { job } = await until(s, ended)
        const run = publishJob(s, job)
        const there = git(repo, ['ls-remote', 'up', 'refs/heads/develop']).split(/\s+/)[0]
        check('with a real remote the publish fast-forwards develop to the measured commit and reads it back', run.code === 0 && there === tip, `${run.code} ${run.out}${run.err} remote=${there}`)
        const t = scenario({})
        git(repo, ['checkout', '--quiet', '-b', 'sideways', first])
        write(path.join(repo, 'side.txt'), 'side\n')
        const side = commitAll(repo, 'a commit that is not in the tip')
        git(repo, ['checkout', '--quiet', 'main'])
        git(repo, ['push', '--quiet', '--force', 'up', `${side}:refs/heads/develop`])
        const second = await judged({ ...t, args: real(t) }, ['--remote', 'up'])
        const refused = publishJob(t, second.job)
        const unmoved = git(repo, ['ls-remote', 'up', 'refs/heads/develop']).split(/\s+/)[0]
        check('a develop that is not an ancestor of the measured commit is refused, and the remote is left alone', refusedWith(refused, /not an ancestor/) && unmoved === side && lockFree(t), `${refused.err} remote=${unmoved}`)
    }
    {
        // The daily hook after a successful publish. The command is the real script in `--dry-run` mode,
        // so the start decision is the script's own reading of the landed record's name and time, not a
        // marker this fixture writes. The two refs differ only in that time.
        const realRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
        const dailyTool = path.join(realRoot, 'scripts', 'daily-all.mjs')
        const addRecordsRef = (ref, name, measuredAt) => {
            const at = git(repo, ['rev-parse', 'HEAD'])
            write(path.join(repo, 'internal/reports', name), JSON.stringify({ kind: 'daily-all', date: name.slice(0, 10), measured_at: measuredAt, tip: first }))
            const sha = commitAll(repo, `the landed record ${ref}`)
            git(repo, ['update-ref', `refs/heads/${ref}`, sha])
            git(repo, ['reset', '--quiet', '--hard', at])
            return sha
        }
        addRecordsRef('records-due', '2026-12-28-daily-all-d0e0000000.record.json', new Date(Date.now() - 21 * 3600 * 1000).toISOString())
        addRecordsRef('records-not-due', '2026-12-29-daily-all-f5e0000000.record.json', new Date(Date.now() - 2 * 3600 * 1000).toISOString())
        const dailyCommand = (ref) => `node "${dailyTool}" --worktree "{readingTree}" --tip "{sha}" --records-ref refs/heads/${ref} --no-fetch --dry-run --log-dir "{dir}/daily-all"`
        const jobDirOf = (s, job) => path.join(s.state, 'promotion', job.id)
        const readJobLog = (s, job, name) => {
            const file = path.join(jobDirOf(s, job), name)
            return fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
        }
        const waitForJobLog = async (s, job, name, pattern, ms = 20000) => {
            const stop = Date.now() + ms
            while (Date.now() < stop) {
                const text = readJobLog(s, job, name)
                if (pattern.test(text)) return text
                await sleep(100)
            }
            return readJobLog(s, job, name)
        }

        const due = scenario()
        promote('start', [...due.args, '--daily-all-command', dailyCommand('records-due'), '--publish'])
        const dueJob = (await until(due, ended)).job
        const dueLog = await waitForJobLog(due, dueJob, 'daily-all.log', /^\[daily-all\] due:/m)
        check(
            'a successful publish starts the daily script, and a landed record 21 hours old is due',
            dueJob.phase === 'done' && dueJob.published?.sha === tip && /^\[daily-all\] due:/m.test(dueLog) && /not due/.test(dueLog) === false,
            `${dueJob.phase} published=${JSON.stringify(dueJob.published ?? null)} log=${dueLog}`,
        )

        const dailyTree = path.join(due.state, 'promotion', 'tree-daily')
        check(
            'the daily reading runs in a tree of its own at the published commit, not in the measuring tree',
            fs.existsSync(path.join(dailyTree, '.git')) && git(dailyTree, ['rev-parse', 'HEAD']) === tip && dueJob.paths.tree !== dailyTree,
            dailyTree,
        )

        // The same script behind a PowerShell one on Windows, the shape the workstation's own hook has:
        // a PowerShell started without a console ends without running its script.
        const wrapper = path.join(path.dirname(repo), 'daily-hook.ps1')
        write(wrapper, '& node @args\nexit $LASTEXITCODE\n')
        const throughShell = (command) => process.platform === 'win32'
            ? command.replace(/^node /, `powershell -NoProfile -ExecutionPolicy Bypass -File "${wrapper}" `)
            : command
        const fresh = scenario()
        promote('start', [...fresh.args, '--daily-all-command', throughShell(dailyCommand('records-not-due')), '--publish'])
        const freshJob = (await until(fresh, ended)).job
        const freshLog = await waitForJobLog(fresh, freshJob, 'daily-all.log', /ended with exit/)
        check(
            'the same hook runs after a publish, and a landed record 2 hours old is not due',
            freshJob.phase === 'done' && freshJob.published?.sha === tip && /not due/.test(freshLog) && /\[daily-all\] ended with exit 0/.test(freshLog) && /^\[daily-all\] due:/m.test(freshLog) === false,
            `${freshJob.phase} published=${JSON.stringify(freshJob.published ?? null)} log=${freshLog}`,
        )

        const broken = scenario()
        promote('start', [...broken.args, '--daily-all-command', '   ', '--publish'])
        const brokenJob = (await until(broken, ended)).job
        const brokenLog = readJobLog(broken, brokenJob, 'worker.log')
        const brokenLines = brokenLog.split('\n').filter((line) => line.includes('[daily-all]'))
        check(
            'a daily command that cannot start costs the publish one log line and leaves it published',
            brokenJob.phase === 'done' && brokenJob.published?.sha === tip &&
                brokenLines.length === 1 && /could not start: the daily-all command is empty/.test(brokenLines[0]) &&
                !fs.existsSync(path.join(jobDirOf(broken, brokenJob), 'daily-all.log')),
            `${brokenJob.phase} published=${JSON.stringify(brokenJob.published ?? null)} lines=${JSON.stringify(brokenLines)}`,
        )
    }
}

}
// ---- 10b. a tag push that hangs after develop has moved does not undo the publish
if (want('publish-tag')) {
{
    const publishJob = (s, job, extra = []) => promote('publish', ['--repo', repo, '--state-dir', s.state, '--job', job.id, ...extra])
    const real = (s) => s.args.filter((arg, i, all) => !['--no-fetch', '--publish-command'].includes(arg) && all[i - 1] !== '--publish-command')
    // A remote that hangs on the tag push, as one that closes the connection mid-push does: develop
    // has already moved, so the job reads published, says the tag did not arrive, and the steps
    // after the tag still run.
    const slow = path.join(root, 'slow.git')
    git(root, ['init', '--quiet', '--bare', '-b', 'develop', slow])
    fs.writeFileSync(path.join(slow, 'hooks', 'pre-receive'), '#!/bin/sh\nwhile read old new ref; do case "$ref" in refs/tags/*) sleep 30 ;; esac; done\nexit 0\n')
    fs.chmodSync(path.join(slow, 'hooks', 'pre-receive'), 0o755)
    git(repo, ['remote', 'add', 'slow', slow])
    git(repo, ['push', '--quiet', 'slow', `${first}:refs/heads/develop`])
    const h = scenario({})
    promote('start', [...real(h), '--remote', 'slow', '--short-timeout', '4'])
    const hung = await until(h, ended)
    const tagRun = publishJob(h, hung.job)
    const afterTag = status(h)
    const slowTip = git(repo, ['ls-remote', 'slow', 'refs/heads/develop']).split(/\s+/)[0]
    const slowTag = git(repo, ['ls-remote', 'slow', 'refs/tags/*']).trim()
    const tagLog = fs.readFileSync(path.join(h.state, 'promotion', hung.job.id, 'worker.log'), 'utf8')
    check(
        'a tag push that hangs past its limit leaves the job published, without the tag, and says so',
        tagRun.code === 0 &&
            slowTip === tip &&
            slowTag === '' &&
            afterTag.published?.sha === tip &&
            afterTag.published?.promotionTag === null &&
            (tagLog.match(/the tag push, try \d of 3/g) || []).length === 3 &&
            /but the tag promotion\/\d+ did not reach/.test(tagLog) &&
            /record branch .* pushed/.test(tagLog),
        `${hung.job.phase} ${hung.job.error ?? ""} ${tagRun.code} ${tagRun.err} remote=${slowTip} tags=[${slowTag}] published=${JSON.stringify(afterTag.published)}`,
    )
}

}
// ---- 11. `start` refuses when the orchestrating tree's verdict tools differ from the measured commit's
if (want('publish')) {
{
    check('the promote script lists the files that decide its verdict', names.includes('scripts/promote.mjs') && names.length >= 4, names.join(','))
    const withTools = (name, edit) => {
        git(repo, ['checkout', '--quiet', '-b', name, tip])
        if (edit) edit()
        const sha = commitAll(repo, name)
        git(repo, ['checkout', '--quiet', 'main'])
        return sha
    }
    const checked = (s, sha) => s.args.map((a, i, all) => (all[i - 1] === '--tip' ? sha : a))
    const same = tip
    const a = scenario({})
    const ran = promote('start', checked(a, same))
    const done = await until(a, ended)
    check('a tree whose verdict tools equal the measured commit\'s starts as usual', ran.code === 0 && done.job.phase === 'done', `${ran.err} ${done.job.phase} ${done.job.error ?? ''}`)
    const script = withTools('tools-script', () => fs.appendFileSync(path.join(repo, 'scripts/promote.mjs'), '// newer\n'))
    const b = scenario({})
    const refusedScript = promote('start', checked(b, script))
    const scriptRefusal = refusalOf(refusedScript)
    check(
        'a differing scripts/promote.mjs refuses the start, names the file and the measured commit, and starts nothing',
        refusedScript.code === 2 &&
            scriptRefusal?.reason === 'verdict-tools-differ' &&
            scriptRefusal.files.includes('scripts/promote.mjs') &&
            scriptRefusal.measured === script &&
            !fs.existsSync(path.join(b.state, 'promotion', 'lock')) &&
            !fs.existsSync(b.file('pids.jsonl')),
        `${refusedScript.code} ${refusedScript.err}`,
    )
    const lib = names.find((n) => n.startsWith('scripts/lib/'))
    const libTip = withTools('tools-lib', () => fs.appendFileSync(path.join(repo, lib), '// newer\n'))
    const c = scenario({})
    const refusedLib = promote('start', checked(c, libTip))
    const libRefusal = refusalOf(refusedLib)
    check(
        'a differing imported library refuses the start and names it, not the files that agree',
        refusedLib.code === 2 && libRefusal?.reason === 'verdict-tools-differ' && libRefusal.files.length === 1 && libRefusal.files[0] === lib && !fs.existsSync(c.file('pids.jsonl')),
        `${refusedLib.code} ${refusedLib.err}`,
    )
}

}
// ---- the profile compile check: develop moves only when the measured commit passes it
if (want('compile')) {
    const s = scenario({ compileExit: 1, progress: [{ plan: 'p', plan_path: 'test/plans/p.plan.toml', cases: ['ok'], ms: 10 }] })
    promote('start', s.args, ['--publish'])
    const { job } = await until(s, ended)
    check(
        'a commit that fails the profile compile check keeps its reading and is not published',
        job.phase === 'done' && job.verdict === 'no new red' && job.compile?.exit === 1 && !job.published && /profile compile check of the measured commit exited 1/.test(job.publishError?.message ?? '') && !fs.existsSync(s.file('published.json')),
        JSON.stringify({ phase: job.phase, verdict: job.verdict, compile: job.compile, publishError: job.publishError, error: job.error }),
    )
    check("the reading is still the layer's own run, not the compile's", job.layer?.run === '20261129_000000_1_test' && job.phases?.measure && fs.readFileSync(path.join(s.state, 'promotion', job.id, 'compile.log'), 'utf8').includes('the-compile-run'), JSON.stringify(job.layer))
    const compiledIn = fs.readFileSync(s.file('scenario.json.compiled'), 'utf8').trim().split('\n')
    check('it is compiled once, in a tree that is not the measuring one', compiledIn.length === 1 && path.basename(compiledIn[0]) === 'tree-debug-info', compiledIn.join(' '))
    const publishJob = () => promote('publish', ['--repo', repo, '--state-dir', s.state, '--job', job.id])
    const still = publishJob()
    check('a later publish compiles again and refuses while it fails', still.code === 2 && /profile compile check of the measured commit exited 1/.test(still.err) && !fs.existsSync(s.file('published.json')), `${still.code} ${still.err}`)
    fs.writeFileSync(s.file('scenario.json.exit'), '0')
    const later = publishJob()
    const after = status(s)
    check('and publishes once it compiles, with the compile in the job', later.code === 0 && after.published?.sha === tip && after.compile?.exit === 0, `${later.code} ${later.err} ${JSON.stringify(after.compile)}`)
}

// ---- 12. the layer template: the switches it leaves out are inherited, the ones it names win
// A `--layer` template that writes only part of the switches has two wrong answers: run against
// `camel-remote`'s own default build (`RelWithDebInfo`) with a header that names no build, the reading
// answers another build than the promotion it is compared with; refused for the missing switch, it
// leaves a caller rewriting a command line it copied from documentation. The switches a template
// leaves out now come from the default layer, and a template that names another build is refused by
// name instead of being completed into silence.
if (want('layer')) {
{
    const layerAt = (s) => s.args.indexOf('--layer')
    const withLayer = (s, extra) => {
        s.args[layerAt(s) + 1] = `${s.args[layerAt(s) + 1]} ${extra}`
        return s
    }
    const jobConfigOf = (s, id) => JSON.parse(fs.readFileSync(path.join(s.state, 'promotion', id, 'job.json'), 'utf8')).config
    // The words after the stub the template runs (its program, worktree and scenario are positional):
    // the two spellings must leave the same switch set, which is what makes their headers identical.
    const switchWordsOf = (command) => command.split(/\s+/).slice(4).sort().join(' ')
    const buildSwitches = (command) => (command.match(/(?:^|\s)-Build\s+\S+/g) || []).length

    const a = scenario({ layerMs: 10 })
    const startedA = promote('start', a.args)
    const doneA = await until(a, ended)
    const configA = jobConfigOf(a, doneA.job.id)
    check(
        'a layer template that leaves the build out runs the build the default layer carries',
        startedA.code === 0 && doneA.job.phase === 'done' && /-Build release\b/.test(configA.layer),
        `${startedA.code} ${startedA.err} ${doneA.job.phase} ${doneA.job.error ?? ''} ${configA.layer}`,
    )
    check(
        'and the start says which switches the template left out, before any child runs',
        /promote: switches the template left out, taken from the default layer: .*-Build release\b/.test(startedA.out),
        startedA.out,
    )
    check('a switch the template writes itself is not repeated from the default', (configA.layer.match(/--tier fast/g) || []).length === 1, configA.layer)
    const workerLog = (s, id) => fs.readFileSync(path.join(s.state, 'promotion', id, 'worker.log'), 'utf8')
    check(
        'the default layer passes the promotion width to the layer command',
        /\[layer\][^\n]*\s-Jobs 16(?=\s|$)/.test(workerLog(a, doneA.job.id)),
        workerLog(a, doneA.job.id),
    )

    const w = scenario({ layerMs: 10 })
    w.args.push('--jobs', '12')
    const startedW = promote('start', w.args)
    const doneW = await until(w, ended)
    const configW = jobConfigOf(w, doneW.job.id)
    check(
        'a width given with --jobs reaches the layer command',
        startedW.code === 0 && doneW.job.phase === 'done' && configW.jobs === 12 && /\[layer\][^\n]*\s-Jobs 12(?=\s|$)/.test(workerLog(w, doneW.job.id)),
        `${startedW.code} ${startedW.err} ${doneW.job.phase} ${configW.jobs} ${workerLog(w, doneW.job.id)}`,
    )

    const b = withLayer(scenario({}), '-Build profile')
    const refused = promote('start', b.args)
    const buildRefusal = refusalOf(refused)
    check(
        'a template that names the profile build is refused by name, naming the template, and starts nothing',
        refused.code === 2 && buildRefusal?.reason === 'layer-names-build' && buildRefusal.build === 'profile' && !fs.existsSync(b.file('pids.jsonl')),
        `${refused.code} ${refused.err}`,
    )

    const c = withLayer(scenario({ layerMs: 10 }), '-Build release')
    const startedC = promote('start', c.args)
    const doneC = await until(c, ended)
    const configC = jobConfigOf(c, doneC.job.id)
    check(
        'a template that writes `-Build release` itself inherits no second copy of it',
        startedC.code === 0 && doneC.job.phase === 'done' && buildSwitches(configC.layer) === 1 && /-Build release\b/.test(configC.layer),
        `${startedC.code} ${startedC.err} ${configC.layer}`,
    )
    check(
        'the two spellings leave one switch set, so their readings are of one build',
        switchWordsOf(configA.layer) === switchWordsOf(configC.layer),
        `${switchWordsOf(configA.layer)}\n    vs\n    ${switchWordsOf(configC.layer)}`,
    )
}

}
// ---- 9. the previous promotion's per-case times are read from its record branch, and a promotion
// whose times cannot be found anywhere is compared without them rather than refused.
if (want('durations')) {
{
    const times = '2026-11-24-promotion-4-durations.tsv'
    const branch4 = `record/promotion-4-${first.slice(0, 12)}`
    // Promotion 4's times live on its record branch and not in the tree the comparison reads: what a
    // checkout after the move looks like.
    git(repo, ['branch', '-f', branch4, tip])
    git(repo, ['checkout', '--quiet', '-b', 'no-times', tip])
    git(repo, ['rm', '--quiet', `internal/reports/${times}`])
    git(repo, ['-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', 'commit', '--quiet', '-m', 'the times moved to the record branch'])
    git(repo, ['checkout', '--quiet', 'main'])
    const workerLogOf = (s, job) => {
        const file = job?.id ? path.join(s.state, 'promotion', job.id, 'worker.log') : null
        return file && fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }
    const s = scenario({})
    const { job } = await judged(s, ['--reports-ref', 'no-times'])
    check(
        "the previous promotion's times are read from its record branch when the tree does not hold them",
        job.phase === 'done' && job.verdict === 'no new red' && String(job.comparedWith || '').includes('promotion-4-reds.tsv'),
        `${job.phase} ${job.verdict} ${job.comparedWith} ${job.error ?? ''}`,
    )
    check(
        'and no line says the times could not be found',
        !/\[durations\]/.test(workerLogOf(s, job)),
        workerLogOf(s, job).split('\n').filter((line) => line.includes('[durations]')).join(' / '),
    )
    // Without the branch there is nothing to read: one line, and the reading is judged without the
    // case list -- not refused, and not called a promotion with no case went missing.
    git(repo, ['branch', '-D', branch4])
    const s2 = scenario({})
    const { job: job2 } = await judged(s2, ['--reports-ref', 'no-times'])
    const log2 = workerLogOf(s2, job2)
    check(
        'a promotion whose times are on no branch is said once and judged without them, not refused',
        job2.phase === 'done' &&
            /\[durations\] promotion 4's per-case times are not in no-times and it has no record branch that could be found: the cases it measured are not compared/.test(log2),
        `${job2.phase} ${job2.error ?? ''} ${log2.split('\n').filter((line) => line.includes('[durations]')).join(' / ')}`,
    )
}

}
// ---- reading: the layer's reading is this run's, by the name the tool printed ---------------
// A promotion's layer is one run of the plan runner in a tree, and the tree keeps one fetched
// directory per run. "The newest file there" is not "this job's reading": a post-stage runner in
// the same tree writes a later, shorter one, and a run directory can be swept away. So the job
// reads the run its own log names, says so when that reading is not there, and never replaces it
// with another run's file.
if (want('reading')) {
{
    // Two runs in the tree; the one this job started is the older of the two and is the one with
    // the new red. If the newest file were taken, the verdict would be "no new red".
    const named = '20261129_000000_1_named'
    const s = scenario({ runName: named, rows: TWICE, extraRun: { name: '20261129_000500_2_later', rows: BASE_ROWS } })
    promote('start', s.args)
    const { job } = await until(s, ended)
    check(
        'two runs in one tree: the layer reading is the run this job named, not the newest file',
        job.phase === 'done' && job.verdict === 'new red' && (job.newReds || []).includes('q slow'),
        `${job.phase} ${job.verdict} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`,
    )
    check(
        'and the job record names that run, so a sweep of the fetched directory can keep it',
        job.layer && job.layer.run === named,
        JSON.stringify(job.layer),
    )
    // The run printed its name and the tree has no summary under it, while a newer run's file is
    // right there: the job must stop and say "this run's reading was not sent back".
    const missing = scenario({ runName: '20261129_000000_3_missing', rows: TWICE, noSummary: true, extraRun: { name: '20261129_000600_4_later', rows: TWICE } })
    promote('start', missing.args)
    const m = await until(missing, ended)
    check(
        "a reading that was not sent back is reported as that, not as a missing record",
        m.job.phase === 'failed' && /was not sent back/.test(m.job.error || '') && /20261129_000000_3_missing/.test(m.job.error || ''),
        `${m.job.phase} ${m.job.failedPhase} ${m.job.error}`,
    )
    check(
        "and another run's reading in the same tree is not used in its place",
        !/no readable summary\.json/.test(m.job.error || '') && !fs.existsSync(missing.file('published.json')) && m.job.verdict === undefined,
        `${m.job.verdict} ${m.job.error} ${fs.existsSync(missing.file('published.json'))}`,
    )
    // The run wrote its directory and a later stage took it away: the same failure, and it names
    // the run whose reading is gone rather than the directory a person could not guess.
    const swept = scenario({ runName: '20261129_000000_5_swept', rows: TWICE, dropNamed: true, extraRun: { name: '20261129_000700_6_later', rows: TWICE } })
    promote('start', swept.args)
    const w = await until(swept, ended)
    check(
        'a run directory swept away after the run is found, and the failure names the run',
        w.job.phase === 'failed' && /was not sent back/.test(w.job.error || '') && /20261129_000000_5_swept/.test(w.job.error || '') && !fs.existsSync(swept.file('published.json')),
        `${w.job.phase} ${w.job.failedPhase} ${w.job.error}`,
    )
}

}
if (want('twice')) {
    const logOf = (s, job) => {
        const file = job?.id ? path.join(s.state, 'promotion', job.id, 'worker.log') : null
        return file && fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }
    // Two promotions excused the same case as "not comparable", and this reading excuses it again.
    // It is not a red (a window nobody could find is not a red), but a third silent exemption is
    // what this rule exists to prevent: the record names it and the run says it out loud.
    const excused = 'p\texcused\tnotcomparable\t2\t2\n'
    write(path.join(repo, 'internal/reports/2026-11-24-promotion-4-durations.tsv'), '# plan_id\tcase\tstatus\tchild_ms\tslot_ms\np\tok\tpass\t1\t1\n' + excused)
    write(path.join(repo, 'internal/reports/2026-11-25-promotion-5-reds.tsv'), 'p\told_red\n')
    write(path.join(repo, 'internal/reports/2026-11-25-promotion-5-durations.tsv'), '# plan_id\tcase\tstatus\tchild_ms\tslot_ms\np\tok\tpass\t1\t1\n' + excused)
    write(path.join(repo, 'internal/reports/2026-11-25-promotion-5.record.json'), JSON.stringify({ kind: 'promotion', promotion: 5, tip, pushed_develop_sha: tip, tier: 'fast' }))
    const reportsTip = commitAll(repo, 'reports of promotion 5')
    const rows = [...BASE_ROWS, row('p', 'excused', 'notcomparable')]
    const s = scenario({ rows })
    const begun = promote('start', [...s.args, '--publish', '--reports-ref', reportsTip])
    const { job } = await until(s, ended)
    const files = reportsOf(job)
    const record = files['promotion-6.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-6.record.json'], 'utf8')) : {}
    const log = logOf(s, job)
    check(
        'a case excused twice and excused again is written into the record, with the promotions it was excused in',
        record.not_judgeable_twice?.count === 1 &&
            record.not_judgeable_twice.names.includes('p excused') &&
            record.not_judgeable_twice.excused_in.join(',') === '4,5' &&
            record.comparison?.not_judged_twice === 1,
        JSON.stringify(record.not_judgeable_twice || null) + ' / ' + JSON.stringify(record.comparison || null) + ' phase=' + job.phase + ' err=' + String(job.error ?? '').slice(0,120) + ' files=' + Object.keys(files).join(','),
    )
    check(
        'the run says it out loud instead of excusing it a third time in silence',
        /\[not-judgeable-twice\] 1 case\(s\) excused as not comparable in promotions 4 and 5/.test(begun.out + log),
        (begun.out + log).split('\n').filter((line) => line.includes('not-judgeable')).join(' / '),
    )
    // The same reading with a named re-read: the window is comparable, the case is judged there, and
    // the record has nothing to say about it because nothing was left unjudged.
    write(
        path.join(stubs, 'reread.mjs'),
        `import fs from 'node:fs'
const [worktree] = process.argv.slice(2)
fs.mkdirSync(worktree + '/test/results/fetched/20261201_000000_2_reread', { recursive: true })
fs.writeFileSync(
    worktree + '/test/results/fetched/20261201_000000_2_reread/summary.json',
    JSON.stringify({ tier: 'fast', build: 'release', test_timings: [{ plan: 'p', plan_path: 'test/plans/p.plan.toml', test: 'excused', tier: 'fast', status: 'pass', red: false, child_ms: 2, slot_ms: 2 }] }),
)
`,
    )
    const s2 = scenario({ rows })
    const rereadArgs = ['--reread-command', `node "${slash(path.join(stubs, 'reread.mjs'))}" "{worktree}"`]
    const { job: job2 } = await judged(s2, [...rereadArgs, '--reports-ref', reportsTip])
    const files2 = reportsOf(job2)
    const record2 = files2['promotion-6.record.json'] ? JSON.parse(fs.readFileSync(files2['promotion-6.record.json'], 'utf8')) : {}
    const log2 = logOf(s2, job2)
    check(
        'the named re-read judges the case, and the record keeps no backlog',
        record2.not_judgeable_twice === undefined && record2.comparison?.not_judged_twice === 0,
        JSON.stringify(record2.not_judgeable_twice || null) + ' / ' + JSON.stringify(record2.comparison || null),
    )
    check(
        'the re-read is said with what it read',
        /\[not-judgeable\] re-read: p\/excused pass/.test(log2),
        log2.split('\n').filter((line) => line.includes('not-judgeable')).join(' / '),
    )
}

// ---- 10b. a red the host ended: crashed, hung, or the window's ------------------------------------
// The layer's row already carries the evidence: a signal name where a signal ended the case, and the
// case's own CPU against the wall it ran. The promotion reads those and does not guess.
//   `crashed`      a signal ended it: a red of its own, and it blocks the publish.
//   `hung`         the bound ended it with almost no CPU spent: a red, and it is dispatched.
//   `load-induced` the bound ended it while it was computing: the window's, not judged.
//   `unmeasured`   the host read no CPU for it: neither red nor green, and said so.
// The crash is the case that must never be excused for having died early, and the `unmeasured` case
// is the one that must never be read as red: a platform that cannot read CPU has not measured the
// case. Both are asserted, and so is the re-run that answers "was this window the problem".
if (want('compare-reads')) {
    const logOf = (s, job) => {
        const file = job?.id ? path.join(s.state, 'promotion', job.id, 'worker.log') : null
        return file && fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : ''
    }
    const hostRows = [
        ...BASE_ROWS,
        // Killed: `crashed`, a new red that blocks the publish.
        row('r', 'crashed', 'fail', { signal: 'SIGSEGV' }),
        // The bound took it while it was working: `load-induced`.
        row('r', 'working', 'fail', { timed_out: true, child_ms: 40000, cpu_ms: 36000, rerun: { first_timed_out: true, status: 'fail' } }),
        // The bound took it while it did nothing: `hung`.
        row('r', 'waiting', 'fail', { timed_out: true, child_ms: 40000, cpu_ms: 12, rerun: { first_timed_out: true, status: 'fail' } }),
        // No CPU reading on this host: `unmeasured`.
        row('r', 'unread', 'fail', { timed_out: true, child_ms: 40000, cpu_ms: null, cpu_reason: 'absent: the runner got no CPU report' }),
    ]
    {
        const s = scenario({ rows: hostRows })
        const { job } = await judged(s)
        const files = reportsOf(job)
        const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
        const log = logOf(s, job)
        const reds = files['promotion-5-reds.tsv'] ? fs.readFileSync(files['promotion-5-reds.tsv'], 'utf8') : ''
        const fate = record.host_fate || {}
        check(
            'a signal that ended a case is a crash: a new red, and it blocks the publish',
            fate.crashed?.[0]?.case === 'r/crashed' && fate.crashed[0].signal === 'SIGSEGV' && job.newReds.includes('r crashed'),
            `${JSON.stringify(fate.crashed)} / ${JSON.stringify(job.newReds)} / phase=${job.phase} failed=${job.failedPhase} err=${String(job.error ?? '').slice(0, 240)}`,
        )
        check(
            'a bound that ended it while it computed is the window\'s: not a new red, not in the table',
            fate.load_induced?.some((one) => one.case === 'r/working') && !job.newReds.includes('r working') && !/^r\tworking\t/m.test(reds),
            `${JSON.stringify(fate.load_induced)} / ${JSON.stringify(job.newReds)}`,
        )
        check(
            'a bound that ended it while it did nothing is a hang: a new red',
            fate.hung?.[0]?.case === 'r/waiting' && fate.hung[0].share < 0.25 && job.newReds.includes('r waiting'),
            `${JSON.stringify(fate.hung)} / ${JSON.stringify(job.newReds)}`,
        )
        check(
            'a case the host read no CPU for is neither red nor green, and says so',
            fate.unmeasured?.[0]?.case === 'r/unread' && !job.newReds.includes('r unread') && !/^r\tunread\t/m.test(reds) && /\[host-fate\] 1 case\(s\) the bound ended with no CPU reading/.test(log),
            `${JSON.stringify(fate.unmeasured)} / ${JSON.stringify(job.newReds)} / ${log.split('\n').filter((l) => l.includes('host-fate')).join(' / ')}`,
        )
        check(
            'the record carries the rule it applied, the line, and the figure each case was read by',
            typeof fate.hung_cpu_share === 'number' && /crashed: a signal ended it/.test(fate.rule || '') && /load-induced: timed out/.test(fate.rule || '') && typeof fate.hung[0].cpu_ms === 'number',
            JSON.stringify(fate.rule || null),
        )
        check(
            'the red table counts the cases the host took and says none of them were judged',
            /^# 6 failed in this layer; 1 taken in as known; 2 ended by the host and not reds here \(0 passed once alone, 1 read as the window's, 1 unmeasured\); 4 left in this table, 1 not read here and carried from the baseline$/m.test(
                reds,
            ),
            JSON.stringify(reds.split('\n')[0]),
        )
        check(
            'the crash keeps its class in the table, so a reader of the table sees what killed it',
            /^r\tcrashed\tsignal\texited signal SIGSEGV, and this entry says nothing about the exit code/m.test(reds) &&
                    /^r\twaiting\ttimeout\texpected exit 0, got timeout after 30000 ms$/m.test(reds),
            JSON.stringify(reds),
        )
    }
    // The case's last passing run is the measure of its work: a slow window stretches the wall and adds
    // no CPU, so a timeout that spent several times that run's wall on CPU is a red of the code.
    for (const [cpu, wall, fateName, verdict] of [
        [38000, 40000, 'runaway', 'new red'],
        [2, 4, 'load_induced', 'no new red'],
    ]) {
        const s = scenario({ rows: [...BASE_ROWS.slice(0, 4), row('q', 'slow', 'fail', { timed_out: true, child_ms: wall, cpu_ms: cpu, rerun: { first_timed_out: true, status: 'fail' } })] })
        const { job } = await judged(s)
        const files = reportsOf(job)
        const fate = (files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}).host_fate || {}
        check(
            `a timeout of a case that passed in 1 ms before, with ${cpu} ms of CPU, is ${fateName}: ${verdict}`,
            job.verdict === verdict && job.newReds.includes('q slow') === (verdict === 'new red') && fate[fateName]?.[0]?.case === 'q/slow',
            `${job.verdict} ${JSON.stringify(job.newReds)} / ${JSON.stringify(fate)}`,
        )
    }
    // The re-run: a case that passes once it is alone is the window's whatever its CPU says, and the
    // record keeps that run's own total and its `[load]` sentence beside the verdict.
    write(
        path.join(stubs, 'rerun-alone.mjs'),
        `import fs from 'node:fs'
const [worktree, entries] = process.argv.slice(2)
const [plan, test] = entries.split('/')
const dir = worktree + '/test/results/fetched/20261202_000000_3_alone'
fs.mkdirSync(dir, { recursive: true })
fs.writeFileSync(
    dir + '/summary.json',
    JSON.stringify({
        tier: 'fast',
        build: 'release',
        summary: { total: 1 },
        load: { comparable: true, load1: 1, nproc: 32, sentence: 'the host was carrying less work than it has cores' },
        test_timings: [{ plan, plan_path: 'test/plans/' + plan + '.plan.toml', test, tier: 'fast', status: 'pass', red: false, child_ms: 40, cpu_ms: 30, slot_ms: 40 }],
    }),
)
`,
    )
    {
        const s = scenario({ rows: [...BASE_ROWS, row('r', 'waiting', 'fail', { timed_out: true, child_ms: 40000, cpu_ms: 12 })] })
        const { job } = await judged(s, ['--rerun-alone-command', `node "${slash(path.join(stubs, 'rerun-alone.mjs'))}" "{worktree}" "{entries}"`])
        const files = reportsOf(job)
        const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
        const fate = record.host_fate || {}
        check(
            'a timeout that passes alone is the window\'s, however little CPU it spent in the layer',
            job.verdict === 'no new red' && job.newReds.length === 0 && fate.load_induced?.some((one) => one.case === 'r/waiting' && one.passed_alone === true),
            `${job.verdict} ${JSON.stringify(job.newReds)} / ${JSON.stringify(fate.load_induced)}`,
        )
        check(
            'the record keeps the re-run\'s total and its load sentence',
            fate.rerun?.jobs === 1 && fate.rerun.cases?.[0]?.verdict === 'passed alone' && fate.rerun.cases[0].total === 1 && /less work than it has cores/.test(fate.rerun.cases[0].load || ''),
            JSON.stringify(fate.rerun || null),
        )
    }
    // Still red alone: the share is read on the re-run's own row, and a case that hangs again is a
    // red -- the shape a real regression has, where the case fails the same way alone as it did under
    // the load.
    write(
        path.join(stubs, 'rerun-hung.mjs'),
        `import fs from 'node:fs'
const [worktree, entries] = process.argv.slice(2)
const [plan, test] = entries.split('/')
const dir = worktree + '/test/results/fetched/20261202_000000_4_hung'
fs.mkdirSync(dir, { recursive: true })
fs.writeFileSync(
    dir + '/summary.json',
    JSON.stringify({
        tier: 'fast',
        build: 'release',
        summary: { total: 1 },
        load: { comparable: true, load1: 1, nproc: 32, sentence: 'the host was carrying less work than it has cores' },
        test_timings: [{ plan, plan_path: 'test/plans/' + plan + '.plan.toml', test, tier: 'fast', status: 'fail', red: true, timed_out: true, child_ms: 40000, cpu_ms: 20, slot_ms: 40000 }],
    }),
)
`,
    )
    {
        const s = scenario({ rows: [...BASE_ROWS, row('r', 'waiting', 'fail', { timed_out: true, child_ms: 40000, cpu_ms: 38000 })] })
        const { job } = await judged(s, ['--rerun-alone-command', `node "${slash(path.join(stubs, 'rerun-hung.mjs'))}" "{worktree}" "{entries}"`])
        const files = reportsOf(job)
        const record = files['promotion-5.record.json'] ? JSON.parse(fs.readFileSync(files['promotion-5.record.json'], 'utf8')) : {}
        const fate = record.host_fate || {}
        check(
            'a case the load did not explain is red by the re-run\'s own share, not by the layer\'s',
            job.verdict === 'new red' && job.newReds.join() === 'r waiting' && fate.hung?.[0]?.case === 'r/waiting' && fate.hung[0].cpu_ms === 20,
            `${job.verdict} ${JSON.stringify(job.newReds)} / ${JSON.stringify(fate.hung)}`,
        )
    }
}
// ---- 10a. a card row that names the wrong plan is named before anything is measured
if (want('misplaced-cards')) {
    const found = ['t:test/plans/a/one.plan.toml:name = "x.y"', 't:test/plans/b/two.plan.toml:id = "b.two"', 't:test/plans/b/two.plan.toml:name = "z"'].join('\n')
    const rows = [
        { plan: 'a.one', entry: 'x.y', item: 'C-1' },
        { plan: 'one', entry: 'x.y.fvm', item: 'C-2' },
        { plan: 'b.two', entry: 'z.nvm', item: 'C-3' },
        { plan: 'two', entry: 'z', item: 'C-4' },
        { plan: 'gone', entry: 'generated', item: 'C-5' },
    ]
    const wrong = misplacedCards(rows, found, (name) => ['fvm', 'nvm'].includes(name))
    check(
        'a row another plan contradicts is named with that plan, and one no plan writes is not',
        wrong.map((row) => `${row.item}>${row.plans}`).join() === 'C-1>one,C-4>b.two',
        JSON.stringify(wrong),
    )
}
// ---- 10b. a card answers for the red it was written about, not for a later one of the same case
if (want('spent-cards')) {
    const isBackEnd = (name) => ['fvm', 'nvm'].includes(name)
    const rowsAtBaseline = [
        { plan: 'p', entry: 'fixed.fvm', item: 'C-1' },
        { plan: 'p', entry: 'still_red.fvm', item: 'C-2' },
    ]
    const baselineReds = new Set(['p\tstill_red.nvm'])
    const later = { plan: 'p', entry: 'fixed.fvm', item: 'C-3' }
    const known = (rows) => {
        const { standing } = standingCards(rows, { baselineReds, rowsAtBaseline, isBackEnd })
        return knownByCardOf(['p\tfixed.nvm', 'p\tstill_red.fvm'], cardsByCase(standing, isBackEnd), isBackEnd)
    }
    const before = known(rowsAtBaseline)
    check(
        'a case the baseline read green is new when it turns red again, whatever card once named it',
        before.newReds.join() === 'p\tfixed.nvm' && before.knownByCard.map((row) => row.card).join() === 'C-2',
        JSON.stringify(before),
    )
    const after = known([...rowsAtBaseline, later])
    check(
        'a card written since the baseline answers for the later red',
        after.newReds.length === 0 && after.knownByCard.map((row) => row.card).join() === 'C-3,C-2',
        JSON.stringify(after),
    )
}
// ---- 11. the publish reads the card table at the integration tip it builds on
if (want('publish')) {
    // A card is written after the reading that finds the red, so the table the publish reads is the one
    // on the integration tip, not the one the measured tree carried: the same table and the same
    // reading as the measurement, on the ref develop is about to be built from. The reading here finds
    // a red the previous table does not list, and the card for it lands on integration afterwards, the
    // way a card is actually written.
    const cardsRepo = path.join(root, 'repo-cards-at-publish')
    fs.cpSync(repo, cardsRepo, { recursive: true })
    const integrationWith = (rowsText, message) => {
        write(path.join(cardsRepo, 'internal/reports/2026-12-01-promotion-reds-cards.tsv'), '# plan\tentry\titem\n' + rowsText)
        const sha = commitAll(cardsRepo, message)
        git(cardsRepo, ['update-ref', 'refs/remotes/origin/integration', sha])
        return sha
    }
    const newRedRows = [...BASE_ROWS, row('p', 'brand_new', 'fail')]
    const publishOf = async (overrides) => {
        const s = scenario({ ...overrides, repo: cardsRepo })
        const { job } = await judged(s)
        const run = promote('publish', ['--repo', cardsRepo, '--state-dir', s.state, '--job', job.id])
        const after = recorded(s)
        const record = fs.existsSync(reportsOf(after)['promotion-5.record.json'])
            ? JSON.parse(fs.readFileSync(reportsOf(after)['promotion-5.record.json'], 'utf8'))
            : null
        return { s, job, run, after, record }
    }
    {
        const cardSha = integrationWith('p\tbrand_new\tC-1207-244\n', 'a card for the new red, written after the reading')
        const { s, job, run, record } = await publishOf({ rows: newRedRows })
        check('a red the measurement found new publishes once the integration tip carries its card', run.code === 0, run.err)
        // Both reads in one log: the measurement's on the measured tip, the publish's on integration.
        const jobLog = path.join(s.state, 'promotion', job.id, 'worker.log')
        const log = fs.existsSync(jobLog) ? fs.readFileSync(jobLog, 'utf8') : ''
        const logLines = log.split('\n')
        const measureRead = logLines.find((line) => line.includes('[card] the card table read at ')) || ''
        const publishRead = logLines.find((line) => line.includes('read on the publish at origin/integration')) || ''
        check(
            "the measurement read the measured tip's table and the publish read the integration tip's",
            measureRead.includes(tip.slice(0, 12)) && publishRead.includes(cardSha.slice(0, 12)),
            measureRead + ' / ' + publishRead,
        )
        check('the record names the sha the card table was read at', record?.cards_read_at === cardSha, `${record?.cards_read_at} / ${cardSha}`)
        check(
            'the record carries what the publish judged by the cards it read: the owned reds with their card, and none unowned',
            record?.cards_at_publish?.read_at === cardSha && (record.cards_at_publish.known_by_card || []).length > 0 && (record.cards_at_publish.unowned || []).length === 0,
            JSON.stringify(record?.cards_at_publish),
        )
        // The same fields from the other path: a `start --publish` writes the record at the moment it
        // publishes, and the set it writes is the set `publish` writes.
        const fields = ['cards_read_at', 'cards_at_publish', 'pushed_as', 'develop_before', 'pushed_develop_sha', 'published_by']
        const inline = scenario({ repo: cardsRepo })
        promote('start', [...inline.args, '--publish'])
        const { job: inlineJob } = await until(inline, ended)
        const inlineFile = reportsOf(inlineJob)['promotion-5.record.json']
        const inlineRecord = inlineFile && fs.existsSync(inlineFile) ? JSON.parse(fs.readFileSync(inlineFile, 'utf8')) : {}
        check(
            'start --publish and publish write the same publish fields into the record',
            record && fields.every((key) => key in record && key in inlineRecord) && inlineRecord.pushed_develop_sha === record.pushed_develop_sha,
            JSON.stringify({ later: fields.filter((key) => !(key in (record || {}))), inline: fields.filter((key) => !(key in inlineRecord)), phase: inlineJob.phase, err: inlineJob.error }),
        )
    }
    {
        integrationWith('p\tother_red\tC-1207-245\n', 'a card for another red')
        const { run } = await publishOf({ rows: newRedRows })
        check(
            'a new red no card owns is still refused, and the refusal names it',
            run.code === 2 && /new red/.test(run.err) && /brand_new/.test(run.err),
            run.err,
        )
    }
    {
        // A table that cannot be read is a refusal and not an empty table: counting every red as new
        // because the table was missing looks like a card that was never written, which is the one
        // thing this step must not say.
        write(path.join(cardsRepo, 'README.md'), 'no reports here\n')
        git(cardsRepo, ['rm', '--quiet', '-r', 'internal/reports'])
        const noTable = commitAll(cardsRepo, 'an integration tip with no reports directory')
        git(cardsRepo, ['update-ref', 'refs/remotes/origin/integration', noTable])
        const { run } = await publishOf({ rows: newRedRows })
        check(
            'an integration tip with no card table refuses and says the table could not be read',
            run.code === 2 && /card table/.test(run.err) && /could not be read/.test(run.err),
            run.err,
        )
    }
}

// ---- 12. a worker that is ended says which phase it was in and what ended it
if (want('ended')) {
{
    // The normal end is the control: the sections a finished job writes are there, and `job.json`
    // says nothing about an ending -- an empty `ended` would be a second way of saying "it finished".
    const s = scenario({ rows: BASE_ROWS })
    promote('start', [...s.args, '--publish'])
    const { job } = await until(s, ended)
    const log = fs.readFileSync(path.join(s.state, 'promotion', job.id, 'worker.log'), 'utf8')
    check(
        'a run that finishes leaves the sections it wrote and no [ended] line',
        job.phase === 'done' && /\[records\]/.test(log) && /\[done\]/.test(log) && !/\[ended\]/.test(log),
        `${job.phase} ${log.split('\n').filter((line) => /\[(records|done|ended)\]/.test(line)).join(' / ')}`,
    )
    const finished = JSON.parse(fs.readFileSync(path.join(s.state, 'promotion', job.id, 'job.json'), 'utf8'))
    check('and job.json records no ending at all', finished.ended === undefined, JSON.stringify(finished.ended ?? null))
}
{
    // A worker ended while it measures. The signal is emitted in-process because this host has no
    // delivery that runs a handler (Windows ends a process with TerminateProcess, so nothing it
    // registered can run); on the build host the same handler receives the real SIGTERM. The probe
    // is the shim's own `process.on('exit')`, so the code the worker ended on is read from inside
    // the process rather than assumed.
    const probe = path.join(root, 'signal-probe.txt')
    fs.rmSync(probe, { force: true })
    const shim = path.join(root, 'signal-shim.mjs')
    write(
        shim,
        `import fs from 'node:fs'\n` +
            `const probe = process.env.PROMOTE_SIGNAL_PROBE\n` +
            `const isWorker = process.argv.includes('run') && process.argv.some((arg) => arg.endsWith('promote.mjs'))\n` +
            `if (probe && isWorker) {\n` +
            `  process.on('exit', (code) => fs.appendFileSync(probe, 'exit ' + code + '\\n'))\n` +
            `  setTimeout(() => process.emit(process.env.PROMOTE_SIGNAL_NAME || 'SIGTERM'), Number(process.env.PROMOTE_SIGNAL_AFTER_MS || '4000'))\n` +
            `}\n`,
    )
    const s = scenario({ layerMs: 30000 })
    promote('start', s.args, [], {
        NODE_OPTIONS: '--import=' + pathToFileURL(shim).href,
        PROMOTE_SIGNAL_PROBE: probe,
        PROMOTE_SIGNAL_AFTER_MS: '4000',
    })
    const { job } = await until(s, (one) => one.phase === 'failed', 60000)
    const log = fs.readFileSync(path.join(s.state, 'promotion', job.id, 'worker.log'), 'utf8')
    const endedLine = log.split('\n').find((line) => line.includes('[ended]')) || ''
    check(
        'a worker ended while it measures writes where it stopped before it exits',
        job.phase === 'failed' && /\[ended\] phase=measure signal=SIGTERM at=\S+ child=/.test(endedLine),
        `${job.phase} ${endedLine || log.split('\n').slice(-3).join(' / ')}`,
    )
    const recorded = JSON.parse(fs.readFileSync(path.join(s.state, 'promotion', job.id, 'job.json'), 'utf8'))
    check(
        'and the job keeps the signal, the phase and the moment it ended',
        recorded.ended?.signal === 'SIGTERM' && recorded.ended?.phase === 'measure' && typeof recorded.ended?.at === 'string' && typeof recorded.ended?.child === 'string',
        JSON.stringify(recorded.ended ?? null),
    )
    const probed = fs.existsSync(probe) ? fs.readFileSync(probe, 'utf8').trim() : ''
    check('the worker ended on a code that is not 0', probed !== '' && !/^exit 0$/m.test(probed), probed || '(no exit code written)')
    // The ending is not a completion: the publish still refuses the job, and now says what ended it.
    const again = promote('publish', ['--repo', repo, '--state-dir', s.state, '--job', job.id])
    check(
        'and publish still refuses a job that was ended, naming the ending',
        again.code === 2 && /is not published/.test(again.err) && /not finished/.test(again.err) && /SIGTERM/.test(again.err),
        again.err,
    )
}
}

// ---- 13. a worker ended with no chance to run anything: what the disk says it was doing
if (want('progress')) {
{
    // This host ends a worker with `taskkill /F` (Stop-Process), which runs nothing inside the
    // process -- no handler can write a last word. What is read afterwards is therefore what was
    // written before the phase started, and that is the point of writing the phase and the plan on
    // entry: the phase, the plan and the log's last line together name phase, plan and case.
    const s = scenario({
        layerMs: 60000,
        progress: [{ plan: 'p', plan_path: 'test/plans/p.plan.toml', cases: ['p/ok', 'p/old_red', 'p/known', 'p/more'], ms: 700 }],
    })
    promote('start', s.args)
    const job = await waitForWorker(s)
    const logFile = path.join(s.state, 'promotion', job.id, 'worker.log')
    let caseLine = ''
    for (let i = 0; i < 150 && !caseLine; i += 1) {
        const text = fs.existsSync(logFile) ? fs.readFileSync(logFile, 'utf8') : ''
        caseLine = text.split('\n').reverse().find((line) => /\[PASS\] p\//.test(line)) ?? ''
        if (!caseLine) await sleep(200)
    }
    hardKill(job.worker.pid)
    await sleep(800)
    const after = JSON.parse(fs.readFileSync(path.join(s.state, 'promotion', job.id, 'job.json'), 'utf8'))
    const lines = fs.readFileSync(logFile, 'utf8').split('\n').filter(Boolean)
    const tail = lines[lines.length - 1]
    const planLine = [...lines].reverse().find((line) => line.includes('[plan] ')) ?? ''
    check(
        'a worker killed with no chance to run anything leaves the phase it was in',
        after.phase === 'measure' && typeof after.phase_started_at === 'string',
        `${after.phase} ${after.phase_started_at}`,
    )
    check('and the plan it had reached, in the job', after.plan === 'test/plans/p.plan.toml', String(after.plan))
    check(
        'and the log names the plan and the last case that was running',
        /\[plan\] test\/plans\/p\.plan\.toml/.test(planLine) && /\[PASS\] p\/[a-z_]+/.test(tail),
        `${planLine} || ${tail}`,
    )
    check('and no [ended] line, because the process had no chance to write one', !lines.some((line) => line.includes('[ended]')), tail)
    // What the next start sees: `status` reaps the ended worker and frees the lock.
    const reaped = status(s)
    check('status reports the killed worker and frees the lock', reaped.phase === 'dead' && !fs.existsSync(path.join(s.state, 'promotion', 'lock')), `${reaped.phase}`)
    promote('cancel', ['--repo', repo, '--state-dir', s.state])
}
}

// ---- the baseline's reds, split by whether this reading read the same copy
if (want('compare-reads')) {
{
    const { judgeReading, splitBaselineReds } = await import('../../scripts/lib/promotion-compare.mjs')
    const k = (plan, test) => `${plan}	${test}`
    // The baseline read every back end; this reading read fvm alone and found one fvm red fixed.
    const baseline = new Set([k('p', 'a.fvm'), k('p', 'a.nvm'), k('p', 'a.jit'), k('p', 'b.fvm'), k('p', 'still.fvm')])
    const rows = [row('p', 'a.fvm', 'pass'), row('p', 'b.fvm', 'pass'), row('p', 'still.fvm', 'fail'), row('p', 'a.nvm', 'skip')]
    const red = new Set([k('p', 'still.fvm')])
    const narrow = splitBaselineReds(baseline, red, rows)
    check(
        'a baseline red of a back end this reading did not read is unread, not vanished',
        narrow.unread.join(',') === [k('p', 'a.jit'), k('p', 'a.nvm')].join(',') && narrow.vanished.join(',') === [k('p', 'a.fvm'), k('p', 'b.fvm')].join(','),
        JSON.stringify(narrow),
    )
    // The same back end face on both sides: a green copy is vanished, as before, and nothing is unread.
    const same = splitBaselineReds(new Set([k('p', 'a.fvm'), k('p', 'still.fvm')]), red, rows)
    check('with the same back ends on both sides a red that is green now is vanished and nothing is unread', same.vanished.join(',') === k('p', 'a.fvm') && same.unread.length === 0, JSON.stringify(same))
    // A third state is not a fixed case: the copy was read, and the reading judged it neither way, so
    // it is neither vanished (that would read "the red is gone") nor unread (that would read "nobody
    // looked at it"), and it is named so the record can keep the red in view.
    const third = splitBaselineReds(new Set([k('p', 'a.fvm'), k('p', 'still.fvm')]), new Set([k('p', 'still.fvm')]), [
        row('p', 'a.fvm', 'notcomparable'),
        row('p', 'still.fvm', 'fail'),
    ])
    check(
        'a baseline red this reading read as not comparable is unjudgeable, neither vanished nor unread',
        third.unjudgeable.join(',') === k('p', 'a.fvm') && third.vanished.length === 0 && third.unread.length === 0,
        JSON.stringify(third),
    )
    const judgedThird = judgeReading([row('p', 'a.fvm', 'notcomparable')], { known: new Set([k('p', 'a.fvm')]), added: new Set(), tierOfCase: () => 'fast' })
    check('and it is not a new red', judgedThird.newReds.length === 0 && judgedThird.red.size === 0, JSON.stringify(judgedThird))
}
}

// ---- a red that turns into a crash is a new crash, even under a card; a crash that stays one is not
if (want('compare-reads')) {
{
    const rows = [
        ...BASE_ROWS.slice(0, 4),
        row('q', 'slow', 'pass'),
        row('p', 'old_red', 'fail'),
        row('p', 'was_exit', 'fail', { signal: 'SIGSEGV' }),
        row('p', 'was_signal', 'fail', { signal: 'SIGSEGV' }),
    ]
    const s = scenario({ repo: crashRepo, tip: crashTip, rows })
    const { job, publishes } = await judged(s, ['--publish'])
    check(
        'a red that was an exit in the previous table and is a signal now is a new crash, and the verdict says so',
        job.verdict === 'new crash' && (job.newCrashes || []).join() === 'p was_exit' && (job.newReds || []).length === 0,
        `${job.verdict} ${JSON.stringify(job.newCrashes)} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`,
    )
    check('a new crash publishes nothing', !publishes)
    const files = reportsOf(job)
    const recordName = Object.keys(files).find((name) => /^promotion-\d+\.record\.json$/.test(name))
    const record = recordName ? JSON.parse(fs.readFileSync(files[recordName], 'utf8')) : { comparison: {} }
    check(
        'the record names the new crash apart from the new reds',
        record.comparison?.new_crashes === 1 && record.comparison.new_crash_names?.join() === 'p was_exit' && record.comparison.new_reds === 0,
        JSON.stringify(record.comparison),
    )
}
{
    // The same name under a card: the card owns the red, and the crash is still refused.
    const dir = path.join(root, 'repo-crash-card')
    fs.cpSync(crashRepo, dir, { recursive: true })
    write(path.join(dir, 'internal/reports/2026-11-26-promotion-reds-cards.tsv'), '# plan\tentry\titem\np\twas_exit\tC-0000-000\n')
    const cardTip = commitAll(dir, 'a card for the case that turns into a crash')
    const rows = [...BASE_ROWS.slice(0, 4), row('q', 'slow', 'pass'), row('p', 'old_red', 'fail'), row('p', 'was_exit', 'fail', { signal: 'SIGSEGV' }), row('p', 'was_signal', 'fail', { signal: 'SIGSEGV' })]
    const s = scenario({ repo: dir, tip: cardTip, rows })
    const { job, publishes } = await judged(s, ['--publish'])
    check(
        'a card that owns the name does not answer for the crash',
        job.verdict === 'new crash' && (job.newCrashes || []).join() === 'p was_exit' && !publishes,
        `${job.verdict} ${JSON.stringify(job.newCrashes)} ${job.error ?? ''}`,
    )
}
{
    // The signal case was a signal before, and the other is a plain red still: nothing is new.
    const rows = [
        ...BASE_ROWS.slice(0, 4),
        row('q', 'slow', 'pass'),
        row('p', 'old_red', 'fail'),
        row('p', 'was_exit', 'fail'),
        row('p', 'was_signal', 'fail', { signal: 'SIGSEGV' }),
    ]
    const s = scenario({ repo: crashRepo, tip: crashTip, rows })
    const { job } = await judged(s)
    check(
        'a row that was a signal and is a signal again is not a new crash',
        job.verdict === 'no new red' && (job.newCrashes || []).length === 0,
        `${job.verdict} ${JSON.stringify(job.newCrashes)} ${JSON.stringify(job.newReds)} ${job.error ?? ''}`,
    )
}
}

const exitProbe = tempDirExitProbe({ fail: 'throw' })
check('a failing child removes its temporary directory', exitProbe.status === 1 && exitProbe.removed, exitProbe.out)

const failed = checks.filter((c) => !c.holds)
for (const c of checks) console.log(`${c.holds ? 'ok  ' : 'FAIL'} ${c.name}${c.holds ? '' : `  [${c.detail}]`}`)
console.log(`promote: ${checks.length} checks, ${failed.length} failed`)
if (process.env.PROMOTE_KEEP) console.log('kept', root)
else try {
    fs.rmSync(root, { recursive: true, force: true, maxRetries: 5, retryDelay: 300 })
} catch {
    /* a temp directory that cannot be removed is not a result */
}
process.exit(failed.length === 0 ? 0 : 1)
