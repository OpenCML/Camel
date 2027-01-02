// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The readings the watch rules are stated in, taken from the repository, the build
// panel's state files and the build host. Every git call is asynchronous: a synchronous `git fetch`
// stalls the whole DSH process -- every session, the GUI, the routes -- for as long as the network
// takes.
//
// A reading that cannot be taken is an object `{ unreadable: why }`, never zero and never absent:
// "could not read the tree" and "the tree has nothing" are different facts.

import { execFile } from 'node:child_process'
import { createHash } from 'node:crypto'
import { readFile, stat } from 'node:fs/promises'
import path from 'node:path'
import { mkdirSync, existsSync, writeFileSync } from 'node:fs'
import os from 'node:os'
import { pathToFileURL } from 'node:url'

// The watch reads the coordinator's own checkout while it merges there. `git status` refreshes the
// index under `index.lock` by default, and a merge that runs into that lock fails with "Unable to write
// index" (and a reader killed mid-refresh leaves the lock behind). A background reader must not take
// optional locks: GIT_OPTIONAL_LOCKS=0 makes every read here lock-free.
const run = (command, args, options = {}) =>
    new Promise((resolve, reject) => {
        execFile(
            command,
            args,
            {
                encoding: 'utf8',
                windowsHide: true,
                maxBuffer: 16 * 1024 * 1024,
                timeout: 120_000,
                ...options,
                env: { ...process.env, GIT_OPTIONAL_LOCKS: '0', ...(options.env || {}) },
            },
            // Bytes asked for come back as bytes: turning them into a trimmed string drops the trailing
            // newline of a file and decodes it, so a digest of the result is a digest of other bytes.
            (error, stdout) =>
                error ? reject(error) : resolve(options.encoding === 'buffer' ? stdout : String(stdout).trim()),
        )
    })

// Whether a process with this pid exists. A pid that is not a number cannot be checked and is kept;
// EPERM means it exists but belongs to someone else.
const processExists = (pid) => {
    if (!Number.isInteger(pid) || pid <= 0) return true
    try {
        process.kill(pid, 0)
        return true
    } catch (error) {
        return error.code === 'EPERM'
    }
}

const firstLine = (error) => String(error && error.message ? error.message : error).split('\n')[0]

async function attempt(read) {
    try {
        return await read()
    } catch (error) {
        return { unreadable: firstLine(error) }
    }
}

const PROTECTED = ['develop', 'main', 'release', 'fsh-dev', 'integration']
// The branch gate counts lanes waiting to be merged, and lanes live under lane/. Everything else is
// not a lane waiting: a person's branch (the author picking a release commit on tmp-rel-0246, a
// contributor's xxx-dev), the coordinator's docs branch, a merge seat's own branch, the gate's
// baseline branches and measurement probes. Counting those held the gate shut at 31 while far fewer
// lanes were actually waiting, and the coordinator ran two lanes.
const LANE_BRANCH = /^lane\//

// Branches whose commits are a delivery that should be tidied before it is merged: lane/* and dm/*.
// docs/ and seat/ branches are records and merging, not deliveries.
const DELIVERY_BRANCH = /^(lane|dm)\//

// This file is loaded as a single copy and cannot import its neighbours, so the one implementation of
// the arrival class (scripts/lib/reading-scope.mjs, with the files it imports) is taken from the pushed line the way the plugin
// takes its own files: `git show`, written under the hot directory by blob hash, imported from there.
// A blob already imported is not fetched again. When it cannot be had the reason is returned, not thrown.
// common.js reads `cmake/components.json` at import; that table is brought along too, and a line that
// has no table is read as having no component table rather than failing the reading.
const SCOPE_FILE = 'scripts/lib/reading-scope.mjs'
const SCOPE_COMPONENTS = 'cmake/components.json'
const SCOPE_MODULES = new Map() // the blobs' names -> arrivalClass

const TEXTS = new Map() // a blob's name -> its text
/// The blob of `entry` at `line` and of every file it reaches through relative imports, by path. They are
/// found by reading the imports, so a file that gains one needs no change here.
async function moduleFiles(git, line, entry) {
    const found = new Map()
    for (const todo = [entry]; todo.length; ) {
        const file = todo.shift()
        if (found.has(file)) continue
        const blob = (await git(['rev-parse', `${line}:${file}`])).trim()
        if (!TEXTS.has(blob)) TEXTS.set(blob, await git(['show', blob]))
        found.set(file, blob)
        for (const [, name] of TEXTS.get(blob).matchAll(/^\s*(?:(?:import|export)\s[^'"]*?from\s*|import\s*)['"](\.[^'"]+)['"]/gm)) {
            todo.push(path.posix.join(path.posix.dirname(file), name))
        }
    }
    return found
}
/// Writes those files under `dir` at their own places, as modules; the entry is written last, so a
/// directory that has it has all of them.
function writeModuleFiles(files, dir) {
    for (const [file, blob] of [['package.json', null], ...[...files].reverse()]) {
        mkdirSync(path.dirname(path.join(dir, file)), { recursive: true })
        writeFileSync(path.join(dir, file), blob === null ? '{"type":"module"}\n' : TEXTS.get(blob))
    }
}

async function readingScope(git, line) {
    try {
        const files = await moduleFiles(git, line, SCOPE_FILE)
        const blobs = [...files.values()]
        const componentsBlob = await git(['rev-parse', `${line}:${SCOPE_COMPONENTS}`]).then(
            (blob) => blob.trim(),
            () => null,
        )
        const key = [...blobs.map((blob) => blob.slice(0, 12)), componentsBlob ? componentsBlob.slice(0, 12) : 'no-components'].join('-')
        if (!SCOPE_MODULES.has(key)) {
            // The files keep their relative places under one directory named by their blobs; the
            // directory is a module scope of its own, so common.js is read as a module there.
            const dir = path.join(os.homedir(), '.camel-oversight', 'hot', `reading-scope-${key}`)
            const entry = path.join(dir, SCOPE_FILE)
            if (!existsSync(entry)) writeModuleFiles(files, dir)
            const components = path.join(dir, SCOPE_COMPONENTS)
            if (!existsSync(components)) {
                mkdirSync(path.dirname(components), { recursive: true })
                writeFileSync(
                    components,
                    componentsBlob ? await git(['show', `${line}:${SCOPE_COMPONENTS}`]) : '{"components":[]}\n',
                )
            }
            SCOPE_MODULES.set(key, (await import(pathToFileURL(entry).href)).arrivalClass)
        }
        return { arrivalClass: SCOPE_MODULES.get(key), error: null }
    } catch (error) {
        return { arrivalClass: null, error: `reading-scope.mjs could not be taken from ${line}: ${error.message}` }
    }
}

/// The card table at `line`, read with the functions the promotion reads it with
/// (scripts/lib/promotion-cards.mjs, taken from `line` itself like reading-scope above), so the reminder
/// and the promotion cannot disagree on which case a card owns. A back end is what the runner's
/// vocabulary says: the top-level `run_<name>` keys of test/vars.toml (`isBackEndName` in
/// test/tools/run-tests.mjs reads the same keys). Answers `{ owns(plan, test), file }`, or `{ error }`.
const CARD_FILE = 'scripts/lib/promotion-cards.mjs'
const CARD_MODULES = new Map() // the blobs' names -> the module
async function cardsAtTip(git, line, dir) {
    try {
        const modules = await moduleFiles(git, line, CARD_FILE)
        const key = [...modules.values()].map((blob) => blob.slice(0, 12)).join('-')
        if (!CARD_MODULES.has(key)) {
            const root = path.join(os.homedir(), '.camel-oversight', 'hot', `promotion-cards-${key}`)
            const entry = path.join(root, CARD_FILE)
            if (!existsSync(entry)) writeModuleFiles(modules, root)
            CARD_MODULES.set(key, await import(pathToFileURL(entry).href))
        }
        const cards = CARD_MODULES.get(key)
        const backEnds = new Set()
        for (const row of (await git(['show', `${line}:test/vars.toml`])).split('\n')) {
            if (/^\s*\[/.test(row)) break
            const m = /^\s*run_([A-Za-z0-9_]+)\s*=/.exec(row)
            if (m) backEnds.add(m[1])
        }
        const isBackEnd = (name) => backEnds.has(name)
        const files = (await git(['ls-tree', '--name-only', line, `${dir}/`]))
            .split('\n')
            .map((name) => name.trim())
            .filter((name) => cards.CARD_TABLE_NAME.test(path.posix.basename(name)))
            .sort()
        if (files.length === 0) return { owns: () => false, file: null }
        const file = files[files.length - 1]
        const { rows } = cards.parseCardTable(await git(['show', `${line}:${file}`]))
        const byCase = cards.cardsByCase(rows, isBackEnd)
        return {
            owns: (plan, test) => cards.knownByCardOf([`${plan}\t${test}`], byCase, isBackEnd).knownByCard.length > 0,
            file,
        }
    } catch (error) {
        return { error: `the card table could not be read from ${line}: ${String(error && error.message ? error.message : error).split('\n')[0]}` }
    }
}

// What was read of a branch, kept while its tip and the lines it was compared with stay where they were:
// every value kept is a function of those commits. Each pass keeps only the branches it met, so a deleted
// branch is dropped, and a git call that failed is never kept.
const KEPT = { deliveries: new Map(), lanes: new Map() }
/// The local branches `wanted` accepts, with their tips and the time those were committed.
async function localBranches(git, wanted) {
    return (await git(['for-each-ref', '--format=%(refname:short) %(objectname) %(committerdate:unix)', 'refs/heads']))
        .split('\n')
        .filter(Boolean)
        .map((row) => row.split(' '))
        .filter(([name]) => !PROTECTED.includes(name) && wanted.test(name))
        .map(([branch, tip, seconds]) => ({ branch, tip, seconds: Number(seconds) }))
}
/// `read` of every branch, taken again only where the tip or `lines` moved. `read` throws when it cannot tell;
/// that branch is answered with null and asked again next time.
async function readEach(kind, branches, lines, read) {
    const next = new Map()
    const answers = []
    for (const one of branches) {
        const key = [one.tip, ...lines].join(' ')
        const kept = KEPT[kind].get(one.branch)
        const value = kept && kept.key === key ? kept.value : await read(one).catch(() => null)
        if (value !== null) next.set(one.branch, { key, value })
        answers.push({ ...one, value })
    }
    KEPT[kind] = next
    return answers
}
const shaOf = (git, ref) => git(['rev-parse', '--verify', '--quiet', ref]).catch(() => 'none')

/// Delivery branches with the commits of their own and whether they touch code: the build, the cases
/// or the tools (the arrival class `build` or `read`). A branch of pure pages, reports and records
/// is not judged for noise.
async function deliveriesOf(git) {
    const line = (await git(['rev-parse', '--verify', '--quiet', 'origin/integration']).then(() => 'origin/integration', () => null)) || 'origin/develop'
    const { arrivalClass, error } = await readingScope(git, line)
    if (!arrivalClass) return { rows: [], error }
    // The one record of the generated files. A record that cannot be read is no empty list: the
    // reading says so, and no branch is judged against a list that is not there.
    let generated
    try {
        generated = (JSON.parse(await git(['show', `${line}:scripts/generated-files.json`])).generated || []).map((one) => one.file)
    } catch (error) {
        return { rows: [], error: `scripts/generated-files.json could not be read from ${line}: ${firstLine(error)}` }
    }
    const lines = [await shaOf(git, line), await shaOf(git, 'origin/develop')]
    const read = await readEach('deliveries', await localBranches(git, DELIVERY_BRANCH), lines, async ({ tip }) => {
        const ahead = Number(await git(['rev-list', '--count', '--no-merges', '--cherry-pick', '--right-only', `${line}...${tip}`, '^origin/develop', `^${line}`]))
        if (ahead === 0) return { ahead }
        const files = (await git(['diff', '--name-only', `${line}...${tip}`])).split('\n').filter(Boolean)
        return { ahead, code: ['build', 'read'].includes(arrivalClass(files, generated)) }
    })
    return { rows: read.filter((one) => one.value && one.value.ahead > 0).map((one) => ({ branch: one.branch, ...one.value })), error: null }
}

/// Lane branches not yet merged, how far each is ahead and behind, and the worst behind. Merged means
/// into integration once that branch exists (lanes land there; develop follows it on promotion), into
/// develop before. A merge seat's own branch (seat/...) is the merging, not a lane waiting for it.
async function branchesOf(git) {
    // A lane is unmerged when it has content in neither shared line: develop can run ahead of
    // integration (a docs push, a merge before the seats moved), and a lane cut from that develop is
    // not unmerged work. A commit whose change is already on the line under another hash (a cherry-pick,
    // a rebase, the same fix carried by two lanes) is not unmerged either: the line is compared by patch,
    // not by name. Behind is measured against the line it will merge into: integration while it holds
    // develop, develop otherwise.
    const hasIntegration = await git(['rev-parse', '--verify', '--quiet', 'origin/integration']).then(() => true, () => false)
    const integrationHoldsDevelop = hasIntegration &&
        await git(['merge-base', '--is-ancestor', 'origin/develop', 'origin/integration']).then(() => true, () => false)
    const base = integrationHoldsDevelop ? 'origin/integration' : 'origin/develop'
    const exclude = hasIntegration ? ['^origin/develop', '^origin/integration'] : ['^origin/develop']
    const lines = [await shaOf(git, base), await shaOf(git, 'origin/develop'), await shaOf(git, 'origin/integration')]
    const read = await readEach('lanes', await localBranches(git, LANE_BRANCH), lines, async ({ tip }) => {
        const ahead = Number(await git(['rev-list', '--count', '--no-merges', '--cherry-pick', '--right-only', `${base}...${tip}`, ...exclude]))
        if (ahead === 0) return { ahead }
        // Behind counts what a merge has to absorb: commits in the collaboration pages (plans and
        // reports are pushed many times an hour and do not meet a lane's code).
        return { ahead, behind: Number(await git(['rev-list', '--count', '--no-merges', `${tip}..${base}`, '--', '.', ':(exclude)internal'])) }
    })
    // How long the lane has waited: hours since its tip was committed. A lane that waits long says
    // the merging is stalled, whatever the count of lanes.
    const rows = read
        .filter((one) => one.value && one.value.ahead > 0)
        .map((one) => ({ branch: one.branch, ...one.value, waitHours: Number.isFinite(one.seconds) ? (Date.now() / 1000 - one.seconds) / 3600 : null }))
    const behinds = rows.map((row) => row.behind).filter((value) => value !== null)
    const waits = rows.filter((row) => row.waitHours !== null).sort((x, y) => y.waitHours - x.waitHours)
    const oldest = waits.length ? { branch: waits[0].branch, hours: waits[0].waitHours } : null
    return { base, unmerged: rows.length, maxBehind: behinds.length ? Math.max(...behinds) : 0, oldest, rows, ...(await deliveriesOf(git).then((one) => ({ deliveries: one.rows, deliveriesError: one.error }))) }
}

/// Branches already merged into develop and not deleted, local and on origin.
async function mergedOf(git) {
    // One walk for all of them: `--merged` lists the references whose tip develop contains, the same
    // question `merge-base --is-ancestor` asks of one reference. Asked once per branch it would be one
    // git process per branch, in a row, and on a checkout with hundreds of remote branches that is
    // most of a beat.
    const mergedInto = async (pattern) =>
        (await git(['for-each-ref', '--merged=origin/develop', '--format=%(refname:short)', pattern]))
            .split('\n')
            .filter(Boolean)
    // Only the work branches a lane leaves behind (lane/, and the b/ copies a batch merge rehangs);
    // probes, records and baselines are kept on purpose (agents/branching.md) and are not leftovers.
    const mergedLocal = (await mergedInto('refs/heads')).filter(
        (name) => !PROTECTED.includes(name) && /^(lane|b)\//.test(name),
    )
    const mergedRemote = (await mergedInto('refs/remotes/origin'))
        .map((name) => name.replace(/^origin\//, ''))
        .filter((name) => name && name !== 'HEAD' && name !== 'origin' && !PROTECTED.includes(name))
    return { mergedLocal, mergedRemote }
}

/// What the build panel's state files say, with each file's age: a queue that stopped being written
/// and a machine with nothing to do produce the same numbers otherwise.
async function buildPanelOf(repo, stateDir) {
    const dir =
        stateDir ||
        (await readFile(path.join(repo, 'internal', 'tools', 'camel-gate.local.json'), 'utf8')
            .then((text) => JSON.parse(text).stateDir)
            .catch(() => '')) ||
        path.resolve(repo, '..', 'camel-gate-state')
    const runsFile = path.join(dir, 'run-registry.jsonl')
    const info = await stat(runsFile)
    const latest = new Map()
    for (const line of (await readFile(runsFile, 'utf8')).split('\n')) {
        if (!line.trim()) continue
        try {
            const row = JSON.parse(line)
            latest.set(row.runId || row.startedAt || `${latest.size}`, row)
        } catch {
            // a torn line is skipped
        }
    }
    const runs = [...latest.values()]
    // A row with no finish whose process is gone is one whose run ended without writing it (a
    // withdrawn lane, a closed window, a crash), not one that is still going. Its pid is the reading
    // that distinguishes it from a run that is quiet; the age window stays as the fallback for a row
    // whose pid was reused or cannot be checked. The writer refreshes `updatedAt` as it goes.
    const touched = (row) => Date.parse(row.updatedAt || row.startedAt || '') || 0
    const openRun = (row) => !row.finishedAt && processExists(row.pid) && Date.now() - touched(row) < 20 * 60_000
    const open = runs.filter(openRun)
    const abandoned = runs.filter((row) => !row.finishedAt && !openRun(row)).length
    // The two queues the desk panel (panel-deck) draws, read from the same files it reads: who holds the
    // build or test slot on this machine and who is waiting, with how long.
    const queue = async (name) => {
        const file = path.join(dir, name)
        try {
            const doc = JSON.parse(await readFile(file, 'utf8'))
            const holder = doc.holder && typeof doc.holder.worktree === 'string' && doc.holder.worktree.trim()
                ? { worktree: doc.holder.worktree.trim(), phase: doc.holder.phase || '', startedAt: doc.holder.startedAt || null }
                : null
            const waiters = Array.isArray(doc.waiters)
                ? doc.waiters
                      .filter((item) => item && typeof item.worktree === 'string' && item.worktree.trim())
                      // The writers prune a waiter whose process died, but only when they next touch the
                      // file; a waiter whose pid is gone is not shown in the meantime.
                      .filter((item) => processExists(item.pid))
                      .map((item) => ({
                          worktree: item.worktree.trim(),
                          waitedSeconds: item.since ? Math.round((Date.now() - Date.parse(item.since)) / 1000) : null,
                      }))
                : []
            return { holder, waiters }
        } catch (error) {
            return { unreadable: firstLine(error) }
        }
    }
    return {
        ageSeconds: Math.round((Date.now() - info.mtimeMs) / 1000),
        buildQueue: await queue('build-state.json'),
        testQueue: await queue('test-state.json'),
        unfinished: open.length,
        abandoned,
        total: runs.length,
        // The recent runs the owner has to hear about whether or not they are still going: a run the
        // test-time cap ended, and an approved full-tier or stress run that is still going. The
        // approval tell says "started", so a run that ended is not it: an approved run that finished
        // hours earlier can still sit inside the six-hour window and be announced as started, though
        // it had finished and been read long before. `capped` is a fact about a finished run, so it
        // keeps the window; `approvedBy` only means something while the run is open.
        flagged: runs
            .filter((row) => {
                const age = Date.now() - touched(row)
                const stillOpen = openRun(row)
                const cappedRecently = row.capped === true && age < 6 * 60 * 60_000
                return (stillOpen && Boolean(row.approvedBy)) || cappedRecently
            })
            .map((row) => ({
                runId: row.runId ?? null,
                worktree: row.worktree ?? null,
                branch: row.branch ?? null,
                kind: row.kind ?? null,
                approvedBy: row.approvedBy ?? null,
                capped: row.capped === true,
                cappedUnrun: row.cappedUnrun ?? 0,
            })),
        // Each run still going: where it is, which slot it holds, and how long it has waited for one.
        // A queue that is long, or two runs whose phases overlap, is read here rather than assumed.
        running: open.map((row) => ({
            worktree: row.worktree ?? null,
            // Whose work the run is: a tree is lent between lanes, so its name alone does not say.
            branch: row.branch ?? null,
            phase: row.phase ?? null,
            slot: row.slot ?? null,
            // The width the run's slot granted (see camel-remote.ps1): what a reader compares the
            // host's load against. Absent `jobs` is a run old enough to predate the budget, not a
            // run at width zero.
            jobs: row.jobs ?? null,
            jobsRequested: row.jobsRequested ?? null,
            buildJobs: row.buildJobs ?? null,
            // merge | promote | lane (see camel-remote.ps1 -Kind); null in a row that predates the field.
            kind: row.kind ?? null,
            runId: row.runId ?? null,
            queuedAt: row.queuedAt ?? null,
            buildStartedAt: row.buildStartedAt ?? null,
            buildFinishedAt: row.buildFinishedAt ?? null,
            // The test phase alone: seconds since the plan began, or null before it began. The build,
            // the merge and the queue are not in it.
            planStartedAt: row.planStartedAt ?? null,
            testSeconds: row.planStartedAt ? Math.max(0, Math.round((Date.now() - Date.parse(row.planStartedAt)) / 1000)) : null,
            // What the build took, for context beside the test time.
            buildSeconds: row.buildStartedAt
                ? Math.max(0, Math.round(((Date.parse(row.buildFinishedAt || row.planStartedAt || '') || Date.now()) - Date.parse(row.buildStartedAt)) / 1000))
                : null,
            queueSeconds: row.queueSeconds ?? (row.queuedAt && !row.buildStartedAt ? Math.round((Date.now() - Date.parse(row.queuedAt)) / 1000) : null),
            startedAt: row.startedAt ?? null,
            // The run's own clock, from its start to now: transfer, build, queue, plan, checks. Shown
            // beside the layer's test time and never judged by it -- a limit on the layer is not a
            // limit on the run (see the `test-time-over` rule).
            runSeconds: row.startedAt ? Math.max(0, Math.round((Date.now() - Date.parse(row.startedAt)) / 1000)) : null,
        })),
    }
}

/// The build host's load over ssh (key-based, no prompt).
async function buildHostOf(host, probe) {
    const out = await run('ssh', ['-o', 'BatchMode=yes', '-o', 'ConnectTimeout=5', host, probe], { timeout: 20_000 })
    const [loadavg = '', cores = '', jobs = '', usage = '', free = ''] = out.split('\n')
    const [one, five, fifteen] = loadavg.split(' ').map(Number)
    // The third line is the number of runs holding a test slot (`host-slots.sh status`), or -1 when
    // the host's table could not be read. It is not a count of test processes the machine happens to
    // be running: a run's width is what its slot granted, and a sweep that took no slot looks busy
    // without being one of these.
    // The fourth line is the four size records (`host-slots.sh usage`), each in MiB: retained installs,
    // the readings archive, old slot labels and .tmp. A line that does not read as records is absent,
    // not a zero: the band says the host did not report them. `cold_MB` is the fifth record when the
    // host reports it: readings and run temporary items moved to the mechanical cold store (the
    // readings and .tmp numbers above then count only what is still on the home disk). An older
    // host-slots.sh has no cold record; the band then shows no cold number rather than a zero.
    const disk = {}
    for (const match of usage.matchAll(/(retained|readings|slots_old|tmp|free|cold)_MB=(\d+)/g)) {
        disk[match[1]] = Number(match[2])
    }
    const hasDisk = ['retained', 'readings', 'slots_old', 'tmp'].every((key) => Number.isFinite(disk[key]))
    // The fifth is the free space of the disk the home directory is on, in KiB.
    const diskFreeGb = /^\d+$/.test(free.trim()) ? Math.round(Number(free) / 1048576) : null
    return { load: [one, five, fifteen], cores: Number(cores), testProcesses: Number(jobs), disk: hasDisk ? disk : null, diskFreeGb }
}

/// Whether the tip's slot script is the one the host installs. The host's admission is one file,
/// `internal/tools/host-slots.sh`; `camel-run.sh install` puts it and `camel-run` in place from one
/// commit, and the digest here is the sha256 of that file in the tree and on the host. Two digests that
/// differ mean the host admits runs by another version of the script than the tip's: installing from the
/// tip is what reconciles them.
async function toolVersionOf(host, git, repo) {
    const installed = await run(
        'ssh',
        ['-o', 'BatchMode=yes', '-o', 'ConnectTimeout=5', host, 'sha256sum ~/camel-work/bin/host-slots.sh 2>/dev/null'],
        { timeout: 20_000 },
    )
    const match = /^([0-9a-f]{64})/m.exec(installed)
    if (!match) return { unreadable: 'the host printed no digest for the installed slot script' }
    // Bytes, not a decoded string: hashing a re-encoded string would agree with the host for the wrong
    // reason (or disagree for one).
    const hash = createHash('sha256')
    for (const file of ['internal/tools/host-slots.sh']) {
        const blob = (await git(['rev-parse', `origin/integration:${file}`])).trim()
        hash.update(await run('git', ['-C', repo, 'cat-file', 'blob', blob], { encoding: 'buffer' }))
    }
    return { file: 'internal/tools/host-slots.sh', installed: match[1], tree: hash.digest('hex') }
}

/// One full reading. `fetch` refreshes origin first; its outcome is part of the reading, because
/// every other number is read from the references it refreshes.
export async function measure({ repo, fetch = true, stateDir = '', buildHost = '', buildProbe = '', refsRefreshed = null }) {
    const git = (args) => run('git', args, { cwd: repo })
    // A caller that already refreshed the references this beat says so with `refsRefreshed`: the outcome
    // is taken from it and nothing is fetched twice. A caller that does not (an older host) gets the fetch.
    const fetched = refsRefreshed
        ? refsRefreshed.error
            ? { unreadable: refsRefreshed.error }
            : 'ok'
        : fetch
          ? await attempt(async () => (await git(['fetch', 'origin', '--prune']), 'ok'))
          : 'skipped'
    // A failed fetch leaves the remote references as they were: a branch's age read from them would
    // say "has not moved" about a branch that may well have, so those readings are not taken at all.
    const stale = fetched !== 'ok' && fetched !== 'skipped' ? { unreadable: 'fetch failed; remote references not refreshed' } : null
    const remote = (read) => (stale ? Promise.resolve(stale) : attempt(read))
    // How long each slow part of the reading took, in milliseconds. A beat that outlasts the watch
    // interval skips the beats behind it, and the reading the panel serves grows old; this names the
    // part that took the time instead of leaving "the reading is stale" as the whole answer.
    const took = {}
    const timed = async (name, read) => {
        const begun = Date.now()
        try {
            return await read()
        } finally {
            took[name] = Date.now() - begun
        }
    }
    const started = Date.now()
    const reading = {
        at: started,
        repo,
        fetched,
        develop: await remote(async () => ({
            head: await git(['rev-parse', '--short=9', 'origin/develop']),
            // How long since develop moved, not how old its tip commit is: a promotion publishes a commit
            // that was made hours earlier, and the tip's own time would read that as develop standing
            // still. The remote-tracking reflog records when this checkout saw develop move; the tip's
            // commit time answers only when there is no reflog entry.
            ageMinutes: Math.round((Date.now() / 1000 - Number(
                (await git(['log', '-g', '-1', '--format=%ct', 'refs/remotes/origin/develop']).catch(() => '')) ||
                    (await git(['log', '-1', '--format=%ct', 'origin/develop'])),
            )) / 60),
        })),
        // The integration branch, when there is one: how old its tip is, and how far develop trails it.
        integration: await remote(async () => {
            const has = await git(['rev-parse', '--verify', '--quiet', 'origin/integration']).then(() => true, () => false)
            if (!has) return { absent: true }
            return {
                head: await git(['rev-parse', '--short=9', 'origin/integration']),
                ageMinutes: Math.round((Date.now() / 1000 - Number(await git(['log', '-1', '--format=%ct', 'origin/integration']))) / 60),
                // Work records and documents are no reason to publish: only commits that change what is
                // built or tested count.
                developBehind: Number(await git(['rev-list', '--count', '--no-merges', 'origin/develop..origin/integration', '--', '.', ':(exclude)internal', ':(exclude)docs'])),
            }
        }),
        // The newest commit on integration that changed the owner's rules, and whether it names the rule
        // it changes: those two files are the owner's constraints, and the line is where that is said.
        ownerRuleChange: await timed('ownerRuleChange', () => remote(async () => {
            const paths = ['internal/collab/owner-rules.md', 'test/tools/owner-rules.test.mjs']
            const log = await git(['log', '-1', '--format=%H%x1f%ct%x1f%B', 'origin/integration', '--', ...paths])
            if (!log) return { none: true }
            const parts = log.split('\x1f')
            if (parts.length < 3) return { unreadable: 'the log of the owner-rule files came back in a shape this reader does not know' }
            const sha = parts[0].trim()
            const at = Number(parts[1])
            const body = parts.slice(2).join('\x1f')
            // A change that is only import lines of the test (where a helper is taken from) changes no
            // rule: the same judgement as the pre-push hook's `owner_rule_text_changed`.
            const changed = async (file) => {
                const lines = (await git(['diff', '--no-ext-diff', '--no-color', '-U0', `${sha}^`, sha, '--', file])).split('\n')
                const first = lines.findIndex((line) => line.startsWith('@@'))
                return first < 0 ? [] : lines.slice(first).filter((line) => /^[+-]/.test(line))
            }
            const page = await changed(paths[0])
            const tested = await changed(paths[1])
            return {
                sha,
                importsOnly: page.length === 0 && tested.length > 0 && tested.every((line) => /^[+-]\s*import\s/.test(line)),
                ageMinutes: Number.isFinite(at) ? Math.round((Date.now() / 1000 - at) / 60) : null,
                marked: /^Owner-Rule-Change:[ \t]*\S/m.test(body),
                subject: body.split('\n')[0],
            }
        })),
        // The new reds of the newest promotion that no card answers for, and how long they have stood.
        // A new red is fixed by the lane that owns it, or registered as a known red with evidence (a
        // row of the card table); until one of the two happens the age is the clock the rule watches.
        // Read from the pushed line, like everything else here: a workspace on another branch cannot
        // answer for it.
        newReds: await timed('newReds', () => remote(async () => {
            const dir = 'internal/reports'
            // The tables reach integration with the record that names them, so they are read from the
            // references this beat refreshed once, above (`fetched`, or the caller's `refsRefreshed`):
            // a failed refresh makes this reading the stale answer `remote` gives, not a missing table,
            // and nothing here fetches a second time.
            const read = (await git(['rev-parse', '--short=10', 'origin/integration'])).trim()
            const listing = (await git(['ls-tree', '--name-only', 'origin/integration', `${dir}/`])).split('\n').filter(Boolean)
            // A promotion is one number with both its files: the record, and the red table the record
            // names. A number whose other half is missing cannot be compared with, and is reported as
            // the half that is missing rather than as "unreadable".
            const paired = []
            const half = []
            for (const name of listing) {
                const m = /-promotion-(\d+)\.record\.json$/.exec(name)
                if (!m) continue
                const table = name.replace(/\.record\.json$/, '-reds.tsv')
                if (listing.includes(table)) paired.push({ n: Number(m[1]), record: name, table })
                else half.push({ n: Number(m[1]), said: `${table} is missing though ${name} is there` })
            }
            paired.sort((a, b) => b.n - a.n)
            const said = half.map((one) => one.said)
            if (paired.length < 1) {
                const more = said.length ? `; ${said.slice(0, 3).join('; ')}` : ''
                return { read, unreadable: `integration at ${read} holds no promotion with both a record and a red table${more}` }
            }
            const [newest] = paired
            // A promotion above the newest complete pair is the one the reminder is about, and half of
            // it is missing: the whole reading is named as that half, rather than silently judging an
            // older pair as the newest.
            const above = half.filter((one) => one.n > newest.n).map((one) => one.said)
            if (above.length) {
                return { read, unreadable: `integration at ${read} has ${above.join('; ')}` }
            }
            // The promotion judged its own reds -- which are new, which a card already owns, which this
            // reading measured for the first time -- and its record carries that judgment
            // (`comparison.new_reds` and `new_red_names`, scripts/promote.mjs). The reminder reads it
            // rather than diffing two red tables again: a second diff by per-back-end names counted the
            // copies of a carded case as new reds the promotion had already answered for.
            let record
            try {
                record = JSON.parse(await git(['show', `origin/integration:${newest.record}`]))
            } catch (error) {
                return { read, unreadable: `${newest.record} could not be read as a record (${String(error && error.message ? error.message : error).split('\n')[0]})` }
            }
            const count = record?.comparison?.new_reds
            const names = Array.isArray(record?.new_red_names) ? record.new_red_names : []
            if (typeof count !== 'number') {
                return { read, unreadable: `${newest.record} carries no comparison.new_reds, so the promotion's own judgment cannot be read` }
            }
            if (names.length !== count) {
                return { read, unreadable: `${newest.record} counts ${count} new red(s) but names ${names.length}` }
            }
            // `plan test`, as the record spells a red (`display` in scripts/promote.mjs).
            const judged = names.map((name) => {
                const text = String(name)
                const cut = text.indexOf(' ')
                return cut < 0 ? [text, ''] : [text.slice(0, cut), text.slice(cut + 1)]
            })
            // A card written after the promotion answers for its case from then on (the red is then a
            // known red with evidence, which is what the rule asks for). The card table at the tip is
            // read with the promotion's own functions, so the two cannot disagree on what a card owns.
            const cards = await cardsAtTip(git, 'origin/integration', dir)
            if (cards.error) return { read, unreadable: cards.error }
            const reds = judged.filter(([plan, test]) => !cards.owns(plan, test))
            const at = Number(await git(['log', '-1', '--format=%ct', 'origin/integration', '--', newest.record]))
            return {
                promotion: newest.n,
                read,
                tables: [newest.record, cards.file].filter(Boolean),
                reds,
                carded: judged.length - reds.length,
                sinceMinutes: at ? Math.round((Date.now() / 1000 - at) / 60) : null,
                // The merges landed since that record: the range a bisect splits, when no bisect
                // result names the one commit yet.
                mergesSince: Number(await git(['rev-list', '--count', '--merges', `--since=${at}`, 'origin/integration'])),
            }
        })),
        // The newest whole-tree reading (the slow layer's daily reading), read from the record's own
        // name and the time inside it -- the same criterion the daily script's 20-hour start rule uses.
        // The name carries the measured commit (`<date>-daily-all-<sha>.record.json`), with the older
        // name without one still read. A record's own `measured_at` is the clock; the name's date is
        // only the fallback for a record that carries no readable time.
        dailyAll: await timed('dailyAll', () => remote(async () => {
            const dir = 'internal/reports/'
            const names = (await git(['ls-tree', '--name-only', 'origin/integration', dir]))
                .split('\n')
                .map((line) => path.posix.basename(line.trim()))
                .filter((name) => /^(\d{4}-\d{2}-\d{2})-daily-all(?:-[0-9a-f]+)?\.record\.json$/.test(name))
            let best = null
            for (const name of names) {
                let record = null
                let unreadable = null
                try {
                    record = JSON.parse(await git(['show', `origin/integration:${dir}${name}`]))
                } catch (error) {
                    unreadable = firstLine(error)
                }
                let at = record ? Date.parse(record.measured_at || record.generated_at || '') : NaN
                if (!Number.isFinite(at)) {
                    const m = /^(\d{4}-\d{2}-\d{2})-daily-all/.exec(name)
                    at = m ? Date.parse(`${m[1]}T00:00:00`) : NaN
                }
                if (!Number.isFinite(at)) continue
                if (!best || at > best.at) {
                    const newNames = Array.isArray(record?.new_red_names) ? record.new_red_names : []
                    const newCount = Number.isFinite(Number(record?.new_reds)) ? Number(record.new_reds) : newNames.length
                    best = {
                        at,
                        name,
                        unreadable,
                        newReds: newCount > 0 ? newCount : 0,
                        newRedNames: newNames,
                    }
                }
            }
            if (!best) return { none: true }
            return {
                record: best.name,
                measured_at: new Date(best.at).toISOString(),
                ageMinutes: Math.round((Date.now() - best.at) / 60000),
                newReds: best.newReds,
                newRedNames: best.newRedNames,
                ...(best.unreadable ? { unreadable: `the newest daily-all record ${best.name} could not be read: ${best.unreadable}` } : {}),
            }
        })),
        // What the other side pushed that has not reached the line the lanes build on: `integration`,
        // the tree a lane rebases onto and a merge seat merges into. `develop` is the promotion point,
        // not the build tree -- it lags integration by design (promotions are about two hours apart),
        // so counting against it reports commits as unlanded while `integration` holds every one of
        // them. One tree answers "has this landed": the build tree. When `integration` cannot be read,
        // `develop` is the fallback.
        fshDev: await remote(async () => {
            const hasIntegration = await git(['rev-parse', '--verify', '--quiet', 'origin/integration']).then(() => true, () => false)
            const exclude = hasIntegration ? ['^origin/integration'] : ['^origin/develop']
            return {
                head: await git(['rev-parse', '--short=9', 'origin/fsh-dev']),
                notLanded: Number(await git(['rev-list', '--count', '--no-merges', 'origin/fsh-dev', ...exclude])),
            }
        }),
        checkout: await attempt(async () => {
            const porcelain = await git(['status', '--porcelain'])
            const lines = porcelain === '' ? [] : porcelain.split('\n')
            return {
                path: repo,
                head: await git(['rev-parse', '--abbrev-ref', 'HEAD']),
                dirty: lines.length,
                // The paths themselves, so a reminder can say where a write landed (the first few).
                // `git` trims its output, so the first line has lost the leading space of a status
                // like ` M`: strip the status word by its shape, not by a fixed width.
                paths: lines.slice(0, 8).map((line) => line.replace(/^[ MTADRCU?!]{1,2} /, '')),
                behind: Number(await git(['rev-list', '--count', 'HEAD..origin/develop'])),
            }
        }),
        worktrees: await attempt(async () => (await git(['worktree', 'list'])).split('\n').length - 1),
        // How long the main checkout's index.lock has existed, or null when there is none. A single git
        // command holds it for seconds; minutes means something left it or keeps taking it, and every
        // merge in the checkout fails until it goes.
        indexLock: await stat(path.join(repo, '.git', 'index.lock')).then(
            (info) => ({ ageSeconds: Math.round((Date.now() - info.mtimeMs) / 1000) }),
            (error) => (error && error.code === 'ENOENT' ? null : { unreadable: firstLine(error) }),
        ),
        branches: await timed('branches', async () => await attempt(() => branchesOf(git))),
        merged: await timed('merged', async () => await attempt(() => mergedOf(git))),
        // What the last pass of scripts/fast-lane.mjs wrote; null where it has never run.
        fastLane: await attempt(async () => {
            const common = path.resolve(repo, await git(['rev-parse', '--git-common-dir']))
            const raw = await readFile(path.join(common, 'camel-fast-lane.json'), 'utf8').catch((error) => {
                if (error.code === 'ENOENT') return null
                throw error
            })
            return raw === null ? null : JSON.parse(raw)
        }),
        panel: await timed('panel', async () => await attempt(() => buildPanelOf(repo, stateDir))),
        host: await timed('host', async () => buildHost ? await attempt(() => buildHostOf(buildHost, buildProbe)) : { unconfigured: true }),
        // The pool and the tool digest: two readings whose mismatch made the pool look idle
        // while every build waited. Both come from the host and neither decides anything -- the
        // plugin only tells the coordinator what it sees.
        toolVersion: await timed('toolVersion', async () => buildHost ? await attempt(() => toolVersionOf(buildHost, git, repo)) : { unconfigured: true }),
    }
    reading.took = took
    reading.tookMs = Date.now() - started
    return reading
}
