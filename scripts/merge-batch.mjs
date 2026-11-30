#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Merge a batch of lane branches onto the integration tip, build once, push.
 *
 * What a merge seat does with a queue of lane branches:
 *
 *   1. Put the seat worktree on the current integration tip (detached, so no local branch can
 *      drift away from it).
 *   2. Merge each lane in turn as a real merge commit: the first parent is the tip the merge lands
 *      on, the second is the lane. A lane that does not merge textually is skipped and handed back
 *      to its owner to rebase; the seat never resolves a conflict -- except in a generated file.
 *      `scripts/generated-files.json` lists the files each branch regenerates from its own tree
 *      (two branches that both touched plans always conflict on them) with the command that
 *      regenerates each and the one that checks it. A merge that conflicts only in listed files takes
 *      the integration side for them and goes on; a conflict in any other file skips the lane as before.
 *      Before anything is built, every file a lane adds (present at its tip, absent at its merge base
 *      with the integration tip's first-parent line) must exist in the merged result. Git keeps a file deleted when an
 *      earlier merge of the same lane was reverted on the way to the tip (the revert deleted the
 *      files that merge added, and a later merge of the lane's newer tip sees "deleted on our side,
 *      unchanged on theirs"), and a conflict resolved by taking the other side loses them the same
 *      way. A file missing for either reason stops the tool, unless a later lane of the batch deletes
 *      it on purpose; the report then names that lane.
 *   2b. After the build has settled which lanes stay (steps 3 and 4), each listed file the batch
 *      changed is regenerated once on the merged tree, in one commit that is itself a merge (the
 *      pre-push hook lets nothing but merges arrive on integration), and then its check is run. A
 *      regeneration or a check that fails stops the tool and names the file; nothing is read or
 *      pushed. The build record of the tree before that commit is carried to it, since the commit
 *      changes only generated files.
 *   3. Build the result once, incrementally, running no plan. A tip that does not build stops every
 *      lane that rebases on it, which costs far more than one red test, and the build is the only
 *      thing checked here.
 *   4. A build that fails is searched inside the batch: the merges are a chain, so the first prefix
 *      of the chain that does not build names the lane that broke it (a binary search over
 *      prefixes). That lane is dropped, the lanes after it are merged again on top of the last good
 *      prefix, and the result is built again until it is green. The search presumes the tip the
 *      batch started from builds; so, once, when the first build fails, the tip itself is built
 *      before any prefix is. A tip that is red stops the tool: no lane is to blame, none is dropped.
 *   5. Read the built tip. A lane's own reading, taken on the lane's branch, says nothing about the
 *      merged tip. The merge reads what the batch touches, not the whole layer: the plans the selector
 *      maps the batch to (`node scripts/test.js --changed --list`, with the integration tip the batch
 *      started from as the base), whether or not the batch reaches the build, and of the cases that
 *      run over several back ends only the back ends the selection file names for the change
 *      (`--changed --list-backends`: the always-read ones plus one per source group the batch
 *      touches). What a merge leaves unread -- the plans nothing mapped, the other back ends -- is read
 *      by the promotion, which runs the whole fast layer on every back end. The run goes through the
 *      same command family as the build, and the cases that are red are compared by name with the red
 *      table of the newest promotion that published develop (see `newestRedTable`). A red that is not
 *      in that table is new: the tool prints it with its plan and pushes nothing. It does not look for
 *      the lane to blame; the seat decides. With no new red, the tool writes
 *      `<git common dir>/camel-read/<sha>` beside the build record (`scope=selected`, `plans=`,
 *      `backends=`, `reds=`, `baseline=`, `tier=fast`, `new=0`), which the pre-push hook requires
 *      before a change to the build's inputs reaches integration. `--whole` reads the whole fast layer
 *      (on the same back ends) instead and writes `scope=whole` (and keeps the summary a promotion may
 *      reuse). A batch that changes no path the build, a plan or the test machinery reads is not read
 *      and leaves no record; the hook does not ask for one either.
 *   6. With --push, the result is pushed to integration. When the push is refused because integration
 *      moved during the build and the reading, the tool fetches it and sorts what arrived with
 *      `arrivalClass` (`scripts/lib/reading-scope.mjs`). An arrival that reaches the build, the cases
 *      or the machinery stands as before: the push is refused (exit 3), nothing is pushed, the batch is
 *      read again. An arrival of only pages, internal records and generated files is merged into the
 *      batch result (one merge with a `Lane-Reading` trailer, the build and reading records carried
 *      over); a generated file it changed is regenerated once on the merged tree, in the landing
 *      merge, and then every generated file's check, the link check and the reports index check run;
 *      if they pass the result is pushed without reading again, with a line saying how many commits
 *      it re-merged over. A failing check or a merge that conflicts refuses the push the same way.
 *      At most two re-merges per run.
 *
 * A batch of one lane whose merge has the lane tip's tree byte for byte (the lane was rebased on the
 * integration tip and read there) neither builds nor reads. The lane's plan run left
 * `<git common dir>/camel-read/<lane tip>.lane` (`scripts/lib/own-reading.mjs`: the tree it read,
 * whole plans or a case list, plans, back ends, layer, numbers, reds); when that record names this
 * tree, the fast layer, whole plans and every plan and back end the merge would read, and a build
 * record stands for the lane tip when the batch reaches the build, its reds are compared with the
 * newest promotion's table as a reading of the merge's own would be, and the build and reading
 * records are written on the merge commit saying where they came from. The summary says `reading   the
 * lane's own, on the same tree <hash>`. Any condition that fails leaves the usual build and reading.
 *
 * What lanes do to each other beyond the plans a batch touches is not this tool's question. The
 * promotion measures the tip with the full fast layer on every back end and compares it with the previous promotion.
 *
 * Every merge message lists the lane's own commit titles and ends with the trailer
 * `Lane-Reading: <the line the lane handed in>`; the pre-push hook refuses a merge to integration
 * that has no such trailer.
 *
 * Usage:
 *   node scripts/merge-batch.mjs --seat <worktree> --lane <branch>[@<commit>]=<reading> [--lane ...]
 *        [--lanes <file.json>]      a JSON array of {"branch": ..., "commit": ..., "reading": ...}
 *                                   (`commit` optional). A lane with a commit is merged at it -- the
 *                                   commit the reading was taken on -- not at whatever its branch
 *                                   grew to after it was queued; the commit must be on the branch.
 *        [--build <command>]        run in the seat; {seat} is replaced by the seat path
 *        [--red-exit <n>]           the build's exit code that means "the sources do not build"
 *        [--build-timeout <s>]      a build still running after this long is ended with its whole tree
 *                                   and counts as "no verdict", not as red (default 5400)
 *        [--read <command>]         the plan run of step 5; {seat} is the seat path, {plans} the
 *                                   touched plans, comma-joined and relative to the seat, and {backends}
 *                                   the back ends to read, comma-joined (empty: every back end). It must leave
 *                                   {seat}/test/results/fetched/<run>/summary.json (the runner's summary)
 *        [--read-timeout <s>]       the same limit for the plan run (default 5400)
 *        [--whole]                  read the whole fast layer ({plans} is test/plans) on the same back
 *                                   ends and record scope=whole
 *        [--remote origin] [--integration integration] [--base <ref>] [--no-fetch] [--push]
 *        [--stack-on <commit> [--stack-from <seat>] [--stack-wait <s>] [--stack-poll <s>]]
 *                                   build and read on top of another batch's tip that has not landed
 *                                   yet (fetched from that batch's seat when it is not here), so the
 *                                   next batch is read while that one pushes; with --push it waits
 *                                   until integration contains that tip (default 3600 s, polling every
 *                                   30 s) and pushes then, and pushes nothing (exit 6) if it never does
 *
 * The default build command runs `internal/tools/camel-remote.ps1` on the seat with no plan, which
 * builds on the host and runs nothing else. The default plan run is the same script with `-Plan` and
 * `-Tier fast`, the layer the promotion's red table is measured on.
 *
 * A lane whose own added lines carry process traces (the check the pre-push hook runs, when the seat
 * has it) is skipped before the build, with the lines it found; a check that cannot read a lane is
 * reported and the lane merges unchecked.
 *
 * A lane that touches the build, the cases or the tools (arrivalClass build or read) and carries a commit of its own (merge base to its tip, along the first parent, so what it
 * merged in from others is not read) whose every changed file is a generated file, or lies under
 * the records directories (reports and work items), is skipped before the build with that commit's
 * hash and title: a code lane delivers its change, and readings go to the item's history. A commit that mixes such files with code, cases or pages is
 * not noise and does not stop the lane.
 *
 * Exit codes: 0 done (lanes may have been skipped; read the summary), 2 the tool could not do its
 * job (bad arguments, dirty seat, a git command that failed, a build or plan run that gave no
 * verdict, touched plans that could not be selected, a plan run that left no summary or no timing
 * rows, no promotion red table to compare with), 3 the push was refused, 4 the seat's checkout was
 * held by another run (the code camel-remote gives for it), 5 the plans the batch touched have reds
 * the newest promotion does not (nothing pushed; the reds are printed), 6 the batch this one stacks
 * on did not land (nothing pushed), 7 the integration tip itself does not build (nothing dropped,
 * nothing pushed; fix the tip first). One code, one meaning.
 */

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fetchedSince } from './lib/fetched.mjs'
import { arrivalClass, reachesBuild, reachesCases, reachesMachinery } from './lib/reading-scope.mjs'
import { runLimitedSync } from './lib/job.mjs'
import { laneReadingCovers, readLaneRecord } from './lib/own-reading.mjs'
import { selectedBackends, selectedPlans } from './lib/merge-selection.mjs'

// How many times a refused push is answered by merging the batch over what arrived meanwhile.
const MAX_REMERGES = 2

const DEFAULT_BUILD =
    'pwsh -NoProfile -File "{seat}/internal/tools/camel-remote.ps1" -Path "{seat}" -Jobs 16 -TokenClass funnel'

const DEFAULT_READ =
    'pwsh -NoProfile -File "{seat}/internal/tools/camel-remote.ps1" -Path "{seat}" -Plan "{plans}" -Backends "{backends}" -Tier fast -Jobs 16 -TokenClass funnel -NoGpuWatch -FetchFile summary.json -FromThisRun'

// The tier the promotion's red table is measured on; the reading compares only that tier's cases.
const BASELINE_TIER = 'fast'

function fail(code, why) {
    process.stderr.write(`merge-batch: ${why}\n`)
    process.exit(code)
}

// `<branch>` or `<branch>@<commit>`: the second merges the branch at the commit its reading was
// taken on. A branch name holds no `@`, so the last one splits the two.
function laneSpec(name, reading) {
    const at = name.lastIndexOf('@')
    return at > 0 ? { branch: name.slice(0, at), pin: name.slice(at + 1), reading } : { branch: name, reading }
}

function parseArgs(argv) {
    const out = {
        seat: null,
        lanes: [],
        lanesFile: null,
        build: DEFAULT_BUILD,
        redExit: 1,
        buildTimeout: 5400,
        read: DEFAULT_READ,
        readTimeout: 5400,
        whole: false,
        remote: 'origin',
        integration: 'integration',
        base: null,
        fetch: true,
        push: false,
        stackOn: null,
        stackFrom: null,
        stackWait: 3600,
        stackPoll: 30,
    }
    for (let i = 0; i < argv.length; i += 1) {
        const name = argv[i]
        const value = () => {
            if (i + 1 >= argv.length) fail(2, `${name} needs a value`)
            i += 1
            return argv[i]
        }
        if (name === '--seat') out.seat = value()
        else if (name === '--lane') {
            const spec = value()
            const at = spec.indexOf('=')
            if (at <= 0) fail(2, `--lane needs <branch>=<reading>, got '${spec}'`)
            out.lanes.push(laneSpec(spec.slice(0, at), spec.slice(at + 1)))
        } else if (name === '--lanes') out.lanesFile = value()
        else if (name === '--build') out.build = value()
        else if (name === '--red-exit') out.redExit = Number(value())
        else if (name === '--build-timeout') out.buildTimeout = Number(value())
        else if (name === '--read') out.read = value()
        else if (name === '--read-timeout') out.readTimeout = Number(value())
        else if (name === '--whole') out.whole = true
        else if (name === '--remote') out.remote = value()
        else if (name === '--integration') out.integration = value()
        else if (name === '--base') out.base = value()
        else if (name === '--no-fetch') out.fetch = false
        else if (name === '--stack-on') out.stackOn = value()
        else if (name === '--stack-from') out.stackFrom = value()
        else if (name === '--stack-wait') out.stackWait = Number(value())
        else if (name === '--stack-poll') out.stackPoll = Number(value())
        else if (name === '--push') out.push = true
        else fail(2, `unknown argument '${name}'`)
    }
    if (!out.seat) fail(2, '--seat <worktree> is required')
    if (out.lanesFile) {
        let list
        try {
            list = JSON.parse(fs.readFileSync(out.lanesFile, 'utf8'))
        } catch (error) {
            fail(2, `${out.lanesFile} could not be read as JSON: ${error.message}`)
        }
        if (!Array.isArray(list)) fail(2, `${out.lanesFile} must hold a JSON array`)
        for (const one of list) {
            const named = laneSpec(String(one?.branch ?? ''), String(one?.reading ?? ''))
            if (one?.commit) named.pin = String(one.commit)
            out.lanes.push(named)
        }
    }
    if (out.lanes.length === 0) fail(2, 'no lane given (--lane <branch>=<reading> or --lanes <file>)')
    const seen = new Set()
    for (const lane of out.lanes) {
        lane.reading = lane.reading.trim()
        if (!lane.branch) fail(2, 'a lane has no branch name')
        if (!lane.reading || /[\r\n]/.test(lane.reading)) {
            fail(2, `the reading of ${lane.branch} must be one non-empty line`)
        }
        if (seen.has(lane.branch)) fail(2, `${lane.branch} is given twice`)
        seen.add(lane.branch)
    }
    if (!Number.isInteger(out.redExit)) fail(2, '--red-exit needs an integer')
    if (!(out.buildTimeout > 0)) fail(2, '--build-timeout needs a positive number of seconds')
    if (!(out.readTimeout > 0)) fail(2, '--read-timeout needs a positive number of seconds')
    if (!out.base) out.base = `${out.remote}/${out.integration}`
    return out
}

let seat = ''

function git(args, { allowFailure = false } = {}) {
    const run = spawnSync('git', ['-C', seat, ...args], { encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 })
    if (run.status !== 0 && !allowFailure) {
        fail(2, `git ${args.join(' ')} failed in ${seat}: ${(run.stderr || run.stdout || '').trim()}`)
    }
    return { code: run.status ?? -1, out: (run.stdout || '').replace(/\n+$/, ''), err: (run.stderr || '').trim() }
}

function head() {
    return git(['rev-parse', 'HEAD']).out
}

/**
 * The generated files (scripts/generated-files.json in the seat): [{file, regenerate, check}].
 * A missing list is an empty one; a list that does not parse stops the tool.
 */
function readGeneratedList() {
    const file = path.join(seat, 'scripts', 'generated-files.json')
    if (!fs.existsSync(file)) return []
    let parsed
    try {
        parsed = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch (error) {
        fail(2, `scripts/generated-files.json does not parse: ${error.message}`)
    }
    const list = parsed.generated
    if (!Array.isArray(list) || list.some((one) => !one || typeof one.file !== 'string' || typeof one.regenerate !== 'string' || typeof one.check !== 'string')) {
        fail(2, 'scripts/generated-files.json: "generated" must be a list of {file, regenerate, check}')
    }
    return list
}

let generated = []
/** Generated files whose conflict a merge of this batch settled by taking the integration side. */
const takenOurs = new Set()

/**
 * Settle the conflicted files of a merge in progress when every one of them is generated: take the
 * integration side (the merge's own HEAD) and stage it. A file HEAD does not have stays deleted.
 * Returns false, touching nothing, when any conflicted file is not on the list.
 */
function takeIntegrationSide(files) {
    const listed = new Set(generated.map((one) => one.file))
    if (files.length === 0 || !files.every((file) => listed.has(file))) return false
    for (const file of files) {
        const inHead = git(['cat-file', '-e', `HEAD:${file}`], { allowFailure: true }).code === 0
        if (inHead) {
            git(['checkout', '--ours', '--', file])
            git(['add', '--', file])
        } else {
            git(['rm', '--quiet', '--cached', '--', file], { allowFailure: true })
            fs.rmSync(path.join(seat, file), { force: true })
        }
        takenOurs.add(file)
    }
    return true
}

function mergeOne(lane, laneSha, intoName) {
    const titles = git(['log', '--no-merges', '--format=%s (%h)', `HEAD..${laneSha}`]).out
    const lines = titles ? titles.split('\n').map((line) => `- ${line}`) : []
    const message = [
        `Merge ${lane.branch} into ${intoName}`,
        '',
        ...lines,
        '',
        `Lane-Reading: ${lane.reading}`,
        '',
    ].join('\n')
    const merged = git(['merge', '--no-ff', '--no-commit', laneSha], { allowFailure: true })
    if (merged.code !== 0) {
        const files = git(['diff', '--name-only', '--diff-filter=U'], { allowFailure: true }).out.split('\n').filter(Boolean)
        if (!takeIntegrationSide(files)) {
            git(['merge', '--abort'], { allowFailure: true })
            const why = files.length ? `textual conflict in ${files.join(', ')}` : `git merge failed: ${merged.err || merged.out}`
            return { ok: false, reason: why, conflict: files.length > 0 }
        }
    }
    if (git(['diff', '--cached', '--quiet'], { allowFailure: true }).code === 0) {
        git(['merge', '--abort'], { allowFailure: true })
        return { ok: false, reason: 'the merge changes nothing: its content is already in the tip' }
    }
    const file = path.join(os.tmpdir(), `merge-batch-${process.pid}.msg`)
    fs.writeFileSync(file, message)
    try {
        git(['commit', '--quiet', '-F', file])
    } finally {
        fs.rmSync(file, { force: true })
    }
    return { ok: true, sha: head() }
}

let buildTimeout = 5400

/**
 * Regenerate, once, on the merged tree each listed file the batch changed (relative to the batch's
 * base; this includes the files whose conflict was settled by taking the integration side), commit
 * the result, then run each check. The commit is a merge of a side commit onto the tip, because
 * integration takes merges only, and it carries a Lane-Reading trailer like every other merge. A
 * command that fails stops the tool and names the file. Returns the new tip, or the old one when
 * nothing was due or the regeneration changed nothing.
 */
function regenerateGenerated(baseSha, tip, alsoChanged = []) {
    if (generated.length === 0) return tip
    const changed = new Set(git(['diff', '--name-only', baseSha, tip]).out.split('\n').filter(Boolean))
    for (const file of takenOurs) changed.add(file)
    for (const file of alsoChanged) changed.add(file)
    const due = generated.filter((one) => changed.has(one.file))
    if (due.length === 0) return tip
    git(['checkout', '--quiet', '--detach', tip])
    const run = (what, one, command) => {
        process.stdout.write(`merge-batch: ${what} ${one.file}: ${command}\n`)
        const done = spawnSync(command, { cwd: seat, shell: true, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 })
        if (done.status !== 0) {
            const tail = `${done.stdout || ''}${done.stderr || ''}`.trim().split('\n').slice(-5).join('\n')
            fail(2, `${what} of ${one.file} failed (exit ${done.status ?? -1}): ${command}\n${tail}\nnothing was read or pushed`)
        }
    }
    // Several files may come from one command (the camel-for-ai pages): it runs once.
    const once = (key) => {
        const seen = new Set()
        return (one) => !seen.has(one[key]) && seen.add(one[key])
    }
    for (const one of due.filter(once('regenerate'))) run('regenerate', one, one.regenerate)
    git(['add', '-A', '--', ...due.map((one) => one.file)])
    let result = tip
    if (git(['diff', '--cached', '--quiet'], { allowFailure: true }).code !== 0) {
        const title = 'generated files regenerated on the merged tree'
        const body = `${title}\n\n${due.map((one) => `- ${one.file}: ${one.regenerate}`).join('\n')}\n`
        const file = path.join(os.tmpdir(), `merge-batch-${process.pid}.msg`)
        try {
            fs.writeFileSync(file, body)
            git(['commit', '--quiet', '-F', file])
            const side = head()
            fs.writeFileSync(file, `${title}\n\nLane-Reading: ${title}; each file regenerated by its own command and then checked\n`)
            const tree = git(['rev-parse', `${side}^{tree}`]).out
            result = git(['commit-tree', tree, '-p', tip, '-p', side, '-F', file]).out
        } finally {
            fs.rmSync(file, { force: true })
        }
        git(['checkout', '--quiet', '--detach', result])
    }
    for (const one of due.filter(once('check'))) run('check', one, one.check)
    return result
}

// The ratchet on plan files: a field a kind does not read is no test. It runs in seconds, and a plan that
// breaks it was found only by the round gate, after the merge had gone out. The check's own pass/fail compares
// the whole tree with a baseline file, and a tip that already carries findings fails it for every batch; what
// a batch answers for is what it adds, so the check is read on the batch's start and on the merged tree and
// only the findings the merged tree has more of are the batch's.
const PLAN_FIELDS_CHECK = 'test/tools/check-plan-fields.mjs'

/**
 * The findings of the plan-field check on one checkout, as a map from an entry's identity (its plan file,
 * entry name, kind, category and field -- not the line, which moves when an earlier entry is edited) to
 * how many there are. Null when the check could not be read there: it is missing, or it printed no reading.
 */
function planFieldFindings(root) {
    if (!fs.existsSync(path.join(root, PLAN_FIELDS_CHECK))) return null
    const run = spawnSync(process.execPath, [path.join(root, PLAN_FIELDS_CHECK), '--report-only', '--root', root], { cwd: root, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 })
    const text = `${run.stdout || ''}`
    if (run.error || !/^plan-fields fields=/m.test(text)) return null
    const found = new Map()
    for (const line of text.split('\n')) {
        const m = /^plan-field (\S+?)(?::\d+)? (.*)$/.exec(line)
        if (!m) continue
        const key = `${m[1]} ${m[2]}`
        found.set(key, (found.get(key) ?? 0) + 1)
    }
    return found
}

/**
 * The plan-field findings a batch adds: when the files changed include a plan, the entries the merged tree
 * (the seat's checkout) has that the batch's starting tip does not. Null when no plan changed or the check
 * cannot be read on both trees; otherwise the list (empty when the batch adds none).
 */
function planFieldsAdded(baseSha, files) {
    if (!files.some((file) => file.startsWith('test/plans/'))) return null
    const merged = planFieldFindings(seat)
    if (merged === null) return null
    const side = path.join(os.tmpdir(), `merge-batch-base-${process.pid}`)
    let base = null
    try {
        git(['worktree', 'add', '--quiet', '--detach', side, baseSha])
        base = planFieldFindings(side)
    } finally {
        git(['worktree', 'remove', '--force', side], { allowFailure: true })
        fs.rmSync(side, { recursive: true, force: true })
        git(['worktree', 'prune'], { allowFailure: true })
    }
    if (base === null) return null
    const added = []
    for (const [key, count] of merged) {
        for (let i = base.get(key) ?? 0; i < count; i += 1) added.push(key)
    }
    return added
}

/**
 * Stop the batch when a lane's added files are missing from the merged result. A lane's added files
 * are those in `git diff --diff-filter=A <fork>...<lane>`, where the fork is the newest commit on the
 * first-parent line of the integration tip the batch started from that the lane descends from. That is
 * the merge base of the two for a lane never merged before; for a lane whose merge was reverted on the
 * line it is the commit before that merge, so the files the reverted merge added still count as the
 * lane's (the plain merge base would be the lane's earlier tip, and those files would count as already
 * there). A file missing from the result is accepted only when the
 * merge of a later lane in the batch deletes it, and that lane is named in the output. Anything else
 * ends the tool before it builds or pushes.
 */
function checkAddedFilesPresent(baseSha, merged, laneShas) {
    const tip = merged[merged.length - 1].sha
    const line = git(['rev-list', '--first-parent', baseSha]).out.split('\n').filter(Boolean)
    // Along the line, the commits the lane descends from form a suffix (older ones): find where it starts.
    const forkOf = (laneSha) => {
        const descends = (sha) => git(['merge-base', '--is-ancestor', sha, laneSha], { allowFailure: true }).code === 0
        let low = 0
        let high = line.length
        while (low < high) {
            const mid = (low + high) >> 1
            if (descends(line[mid])) high = mid
            else low = mid + 1
        }
        return low < line.length ? line[low] : git(['merge-base', baseSha, laneSha]).out
    }
    const deletedBy = (index, file) => {
        for (let later = index + 1; later < merged.length; later += 1) {
            const gone = git(['diff', '--name-only', '--diff-filter=D', `${merged[later].sha}^1`, merged[later].sha]).out.split('\n')
            if (gone.includes(file)) return merged[later].lane.branch
        }
        return null
    }
    const problems = []
    merged.forEach((one, index) => {
        const added = git(['diff', '--name-only', '--diff-filter=A', `${forkOf(laneShas.get(one.lane))}...${laneShas.get(one.lane)}`]).out.split('\n').filter(Boolean)
        const missing = []
        for (const file of added) {
            if (git(['cat-file', '-e', `${tip}:${file}`], { allowFailure: true }).code === 0) continue
            const by = deletedBy(index, file)
            if (by) process.stdout.write(`merge-batch: ${file}, added by ${one.lane.branch}, is deleted on purpose by ${by}\n`)
            else missing.push(file)
        }
        if (missing.length > 0) problems.push(`  ${one.lane.branch}: ${missing.join(', ')}`)
    })
    if (problems.length > 0) {
        fail(
            2,
            `files a lane adds are missing from the merged result, and no later lane of the batch deletes them:\n${problems.join('\n')}\n` +
                'likely cause: an earlier merge of that lane was reverted on the seat branch (git keeps the files that merge added as deleted when the lane is merged again), or a conflict was resolved by taking the other side; nothing was built or pushed',
        )
    }
}

/**
 * The holder record camel-remote leaves in the seat when it exits 4 (`test/results/log/<run>/HELD`):
 * the merge seat's exit 4 is the one message a program reads, and the checkout's holder -- its host,
 * pid, start time and run id, and the command that ends it -- has to be in that message rather than
 * left for a person to find in the stream. The newest record wins; a run that left none is said to
 * have left none, which is not the same as "nothing held it".
 */
function newestHeldRecord() {
    const root = path.join(seat, 'test', 'results', 'log')
    let entries = []
    try {
        entries = fs.readdirSync(root, { withFileTypes: true })
    } catch {
        return null
    }
    let newest = null
    for (const entry of entries) {
        if (!entry.isDirectory()) continue
        const file = path.join(root, entry.name, 'HELD')
        try {
            const stat = fs.statSync(file)
            if (newest === null || stat.mtimeMs > newest.mtimeMs) newest = { file, mtimeMs: stat.mtimeMs }
        } catch {
            // no HELD in this run: a normal end
        }
    }
    try {
        return newest ? fs.readFileSync(newest.file, 'utf8').trim() : null
    } catch {
        return null
    }
}

function runBuild(command, label) {
    const started = Date.now()
    process.stdout.write(`merge-batch: build (${label}) ...\n`)
    const run = runLimitedSync(command.split('{seat}').join(seat), { cwd: seat, shell: true, timeoutMs: buildTimeout * 1000 })
    const seconds = (Date.now() - started) / 1000
    process.stdout.write(
        run.timedOut
            ? `merge-batch: build (${label}) ran past its limit of ${buildTimeout} s and was ended with its process tree\n`
            : `merge-batch: build (${label}) exit ${run.code} in ${seconds.toFixed(1)} s\n`,
    )
    // Exit 4 is this tool's own answer too, and it is read by a program rather than a person: the
    // holder record the run left in the seat goes into the message, so "the seat is held" always
    // arrives with the facts that end it.
    if (run.code === 4) {
        const held = newestHeldRecord()
        process.stdout.write("merge-batch: the seat's checkout was held by another run\n")
        if (held) {
            for (const line of held.split(/\r?\n/)) if (line.trim()) process.stdout.write(`  ${line}\n`)
        } else {
            process.stdout.write('  (the run left no HELD record under test/results/log; read the lines above)\n')
        }
        // The run's own code is kept: 4 means "this checkout has an owner already" for camel-remote,
        // and a batch that reported it as "the sources do not build" would send its reader to the wrong
        // problem. The record above says which of the two this was.
        fail(4, "the seat's checkout was held by another run; the record above names the holder and the command that ends it")
    }
    return { code: run.code ?? -1, seconds, timedOut: run.timedOut }
}

/** Why a build gave no verdict: it was cut off at its limit, or it exited with something other than 0 and the red code. */
function noVerdict(run, redExit) {
    return run.timedOut
        ? `the build did not run to a verdict (it ran past its limit of ${buildTimeout} s and was ended)`
        : `the build did not run to a verdict (exit ${run.code}, a red build exits ${redExit})`
}

let readTimeout = 5400

const toSlashes = (text) => text.replace(/\\/g, '/').replace(/^\.\//, '')

/**
 * What the batch reads, from the selection every reader of "what a merge reads" shares
 * (`scripts/lib/merge-selection.mjs`), asked of the merged tree against the integration tip the batch
 * started from. A selector that cannot answer is no answer, and the caller stops: an unknown selection
 * is not an empty one.
 */
function touchedPlans(baseSha) {
    try {
        return selectedPlans(seat, baseSha)
    } catch (error) {
        fail(2, `the plans the batch touched could not be selected (${error.message}); nothing was pushed`)
    }
}

function touchedBackends(baseSha) {
    try {
        return selectedBackends(seat, baseSha)
    } catch (error) {
        fail(2, `the back ends the batch touched could not be selected (${error.message}); nothing was pushed`)
    }
}

/**
 * The red table of the newest promotion that published develop, or null when there is none: the seat's
 * tree first, then the promotions' records branches -- `record/promotion-<n>-<sha>`, which the merge
 * seat lands on integration afterwards.
 *
 * A promotion commits its records to that branch and pushes it; the tables only reach a reader's tree
 * once a merge lands them. So between the publish and that landing the newest table is on the branch
 * and nowhere else, and a reader that looked only at its own tree compared against the table before
 * last: a red the newest promotion already knew came back as new, and one it had fixed as known. Both
 * readers of this function (the batch, and a lane's reading standing for a merge) would then hold or
 * pass a batch on a table that was not the newest one. So both places are read, the newest number wins,
 * and the answer names where it came from.
 *
 * A table counts only beside a record of the same promotion number that names the develop sha it
 * pushed: a promotion that found new reds still writes its table, and that table lists those reds, so
 * comparing with it would accept them as known. A number that a records branch names but whose table
 * cannot be read stops the tool: a table that is there and unreadable is not a table that is not there.
 */
function newestRedTable() {
    const candidates = []
    const collect = (names, readText, from) => {
        const published = new Set()
        for (const name of names) {
            const record = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)\.record\.json$/.exec(name)
            if (!record) continue
            try {
                const parsed = JSON.parse(readText(name))
                if (parsed && typeof parsed.pushed_develop_sha === 'string' && parsed.pushed_develop_sha) published.add(Number(record[1]))
            } catch {
                // A record that does not parse publishes nothing.
            }
        }
        for (const name of names) {
            const found = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)-reds\.tsv$/.exec(name)
            if (!found || !published.has(Number(found[1]))) continue
            candidates.push({ n: Number(found[1]), name, from, text: readText(name) })
        }
    }

    const dir = path.join(seat, 'internal', 'reports')
    try {
        const names = fs.readdirSync(dir)
        collect(names, (name) => fs.readFileSync(path.join(dir, name), 'utf8'), 'the seat tree')
    } catch {
        // No reports directory: nothing landed here. The records branches may still have one.
    }

    // The records branches. Only one newer than the newest table in the tree can change the answer, so
    // their names are read first (cheap) and their trees only when they could win.
    const prefixes = ['refs/heads/record/', 'refs/remotes/origin/record/']
    const byNumber = new Map()
    try {
        for (const ref of git(['for-each-ref', '--format=%(refname)', ...prefixes]).out.split('\n').filter(Boolean)) {
            const found = /^refs\/(?:(?:heads\/record)|(?:remotes\/origin\/record))\/(promotion-(\d+)-[^/]+)$/.exec(ref)
            if (!found) continue
            const number = Number(found[2])
            if (!byNumber.has(number)) byNumber.set(number, ref)
        }
    } catch {
        // No records branch is readable: the tree's tables are all there is.
    }
    const landed = candidates.reduce((max, one) => Math.max(max, one.n), 0)
    const unreadable = new Map()
    const newer = [...byNumber.entries()].filter(([number]) => number > landed).sort((a, b) => a[0] - b[0])
    for (const [number, ref] of newer) {
        const shown = `record/${path.posix.basename(ref)}`
        const listed = git(['ls-tree', '--name-only', '-r', ref, 'internal/reports'], { allowFailure: true })
        if (listed.code !== 0) {
            unreadable.set(number, { n: number, shown, why: `reading its tree exited ${listed.code}` })
            continue
        }
        const names = listed.out
            .split('\n')
            .map((line) => line.trim().split('\t').pop())
            .filter(Boolean)
            .map((file) => path.posix.basename(file))
        const before = candidates.filter((one) => one.n === number).length
        try {
            collect(
                names,
                (name) => {
                    const run = git(['show', `${ref}:internal/reports/${name}`], { allowFailure: true })
                    if (run.code !== 0) throw new Error(`git show ${ref}:internal/reports/${name} exited ${run.code}`)
                    return run.out
                },
                shown,
            )
        } catch (error) {
            unreadable.set(number, { n: number, shown, why: error.message })
            continue
        }
        // The branch names a promotion and holds no table for it beside a record that names the develop
        // sha it pushed: the newest comparison is the one it cannot make.
        if (candidates.filter((one) => one.n === number).length === before) {
            unreadable.set(number, {
                n: number,
                shown,
                why: `it holds no *-promotion-${number}-reds.tsv beside a *-promotion-${number}.record.json that names the develop sha it pushed`,
            })
        }
    }

    let best = null
    for (const one of candidates) if (best === null || one.n > best.n) best = one
    // A newer records branch whose table cannot be read: the newest table is that one, and it is not
    // here. Answering with an older table would be comparing against the wrong one and saying nothing.
    const missing = [...unreadable.values()].filter((one) => one.n > (best === null ? 0 : best.n)).sort((a, b) => a.n - b.n)
    if (missing.length > 0) {
        const which = missing[0]
        fail(
            2,
            `the newest promotion's red table cannot be read: ${which.shown} names promotion ${which.n} and ${which.why}. ` +
                'Comparing against an older table would call its known reds new (or take them as known); nothing was pushed',
        )
    }
    return best
}

/**
 * The names a red table holds, as keys a summary row can be looked up by. The promotion writes
 * `<plan id>\t<case>`; a table written by hand has `<case>\t<plan path>\t...`. A row is looked up
 * under both shapes, so either table answers.
 */
function parseRedTable(text) {
    const keys = new Set()
    for (const raw of text.split(/\r?\n/)) {
        const line = raw.trimEnd()
        if (!line || line.startsWith('#')) continue
        const cells = line.split('\t')
        if (cells.length < 2) continue
        keys.add(`${cells[0]}\t${cells[1]}`)
        keys.add(`${cells[0]}\t${toSlashes(cells[1])}`)
    }
    return keys
}

function readSummary(file) {
    let doc
    try {
        doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch (error) {
        fail(2, `the plan run left no readable summary.json at ${file}: ${error.message}; nothing was pushed`)
    }
    if (!Array.isArray(doc.test_timings) || doc.test_timings.length === 0) {
        fail(2, `${file} holds no test_timings rows, so nothing was measured; nothing was pushed`)
    }
    return doc.test_timings
}

/**
 * The reds a table does not list. A case whose plan declares it `flaky` names the defect that makes
 * it fail on its own, and the runner has already given it its second attempt. Its red is printed and
 * recorded and does not stop the batch: the defect has its own row, and a batch is not where it is
 * decided. Every other red outside the table is new.
 */
function judgeReds(reds, known) {
    const outside = reds.filter((row) => !known.has(`${row.plan}\t${row.test}`) && !known.has(`${row.test}\t${toSlashes(String(row.plan_path ?? ''))}`))
    const intermittent = outside.filter((row) => typeof row.flaky === 'string' && row.flaky.length > 0)
    const newReds = outside
        .filter((row) => !intermittent.includes(row))
        .map((row) => ({ plan: String(row.plan), case: String(row.test) }))
    return { intermittent, newReds }
}

/** The text of `camel-read/<sha>`, as the hook reads it. */
function readingRecordText({ scope, plans, backends, reds, baseline, intermittent, extra = [] }) {
    return [
        `scope=${scope}`,
        `plans=${plans.join(',')}`,
        ...(backends ? [`backends=${backends.join(',')}`] : []),
        `reds=${reds}`,
        `baseline=${baseline}`,
        `tier=${BASELINE_TIER}`,
        ...(intermittent.length > 0 ? [`flaky=${intermittent.map((row) => `${row.plan}/${row.test}`).join(',')}`] : []),
        ...extra,
        'new=0',
        '',
    ].join('\n')
}

/**
 * Step 5: run what the batch touched on the built tip and compare the reds with the newest
 * promotion. Returns `{ skipped }` when the batch reaches nothing a reading depends on, otherwise the
 * reds that are new. The record the hook asks for is written only when there are none.
 */
function readTip(args, baseSha, tip) {
    const files = git(['diff', '--name-only', baseSha, tip]).out.split('\n').filter(Boolean)
    // A batch is read through the plans the selector maps it to, and the back ends the selection file
    // names for it, whether it changes the build's inputs or only cases and pages. What that leaves
    // unread is the promotion's: it reads the whole layer on every back end. `--whole` asks for that
    // reading here. A batch that changes none of the paths a reading depends on is not read.
    if (!reachesBuild(files) && !reachesMachinery(files) && !reachesCases(files)) {
        process.stdout.write('merge-batch: the batch changes no path the build or a plan reads; no plan is run and no reading record is written\n')
        return { skipped: true, newReds: [] }
    }
    const whole = args.whole
    const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']).out)
    const recordFile = path.join(common, 'camel-read', tip)
    // A record of an earlier reading of this commit does not speak for this one.
    fs.rmSync(recordFile, { force: true })

    const baseline = newestRedTable()
    if (!baseline) fail(2, 'no promotion red table (internal/reports/*-promotion-<n>-reds.tsv) was found to compare with; nothing was pushed')
    const known = parseRedTable(baseline.text)

    const plans = whole ? ['test/plans'] : touchedPlans(baseSha)
    const backends = touchedBackends(baseSha)
    process.stdout.write(
        whole
            ? `merge-batch: reading the whole fast layer (test/plans); back ends: ${backends ? backends.join(', ') : 'all'}\n`
            : `merge-batch: reading ${plans.length} touched plan(s): ${plans.join(', ') || '(none)'}; back ends: ${backends ? backends.join(', ') : 'all'}\n`,
    )
    let rows = []
    let summary = null
    // Beside the record, the whole-layer summary a promotion may reuse (for this commit, and for any
    // later one whose range changes no path the build or a plan reads); an earlier one is not this reading's.
    const summaryCopy = `${recordFile}.summary.json`
    fs.rmSync(summaryCopy, { force: true })
    if (plans.length > 0) {
        const command = args.read.split('{seat}').join(seat).split('{plans}').join(plans.join(',')).split('{backends}').join(backends ? backends.join(',') : '')
        const started = Date.now()
        const run = runLimitedSync(command, { cwd: seat, shell: true, timeoutMs: readTimeout * 1000 })
        process.stdout.write(
            run.timedOut
                ? `merge-batch: plan run ran past its limit of ${readTimeout} s and was ended with its process tree\n`
                : `merge-batch: plan run exit ${run.code} in ${((Date.now() - started) / 1000).toFixed(1)} s\n`,
        )
        // The runner exits 0 with no red and 1 with reds; anything else is a run that gave no reading.
        if (run.timedOut || (run.code !== 0 && run.code !== 1)) {
            fail(2, `the plan run did not run to a reading (${run.timedOut ? 'it was cut off at its limit' : `exit ${run.code}`}); nothing was pushed`)
        }
        // The read command fetches the runner's summary into a directory named after its own run.
        summary = fetchedSince(seat, 'summary.json', started)
        if (!summary) fail(2, `the plan run fetched no summary.json into ${path.join(seat, 'test', 'results', 'fetched')}/<run>/; nothing was pushed`)
        rows = readSummary(summary)
    }
    // A plan file named as a target runs every case in it, whatever the tier asked for, while the
    // table is measured on one tier. Only the cases of that tier are compared; a row that says
    // nothing about its tier is compared, because a red that cannot be placed must not be dropped.
    const reds = rows.filter((row) => row.red !== false && (row.tier === undefined || row.tier === BASELINE_TIER))
    const { intermittent, newReds } = judgeReds(reds, known)
    process.stdout.write(
        `merge-batch: ${rows.length} case(s) read, ${reds.length} red, ${newReds.length} not in ${baseline.name} (from ${baseline.from})` +
            `${intermittent.length > 0 ? `, ${intermittent.length} more declared flaky` : ''}\n`,
    )
    for (const row of intermittent) process.stdout.write(`flaky red  ${row.plan}  ${row.test}  (${row.flaky})\n`)
    if (newReds.length > 0) {
        for (const one of newReds) process.stdout.write(`new red  ${one.plan}  ${one.case}\n`)
        return { skipped: false, newReds, plans, reds: reds.length, baseline: baseline.name }
    }
    fs.mkdirSync(path.dirname(recordFile), { recursive: true })
    fs.writeFileSync(
        recordFile,
        readingRecordText({ scope: whole ? 'whole' : 'selected', plans, backends, reds: reds.length, baseline: baseline.name, intermittent }),
    )
    // Only a reading of the whole layer can stand in for a promotion's own; touched plans cannot.
    if (whole && rows.length > 0) fs.copyFileSync(summary, summaryCopy)
    return { skipped: false, newReds, plans, reds: reds.length, baseline: baseline.name }
}

/**
 * The reading a lane took of its own tree, when it is the reading of the merged tree too. A batch of
 * one lane whose merge result has the lane tip's tree byte for byte (the lane was rebased on the
 * integration tip before it was handed in) is the tree the lane's run read: building and reading it
 * again repeats that run. So is a merge tree that differs from the lane's only in paths no build, no
 * case and no tool reads (`arrivalClass` says 'cheap' or 'none': pages, internal records, generated
 * files), such as records that landed on integration after the lane was read -- the same rule that lets
 * a push over such arrivals go without a new reading. The lane's record (`camel-read/<lane tip>.lane`, written when its plan run
 * ended on a clean checkout) must name that tree, the fast layer, whole plans, every plan and back end
 * the merge would read, and a build record must stand for the lane's tip when the batch reaches the
 * build. Reds are compared with the newest promotion's table as in a reading of the merge's own. Returns
 * null when any of that fails (the usual build and reading then follow, and a line says which), and
 * otherwise what the batch needs to go on without them.
 */
function sameTreeReading(args, baseSha, mergedSha, laneSha) {
    const decline = (why) => {
        process.stdout.write(`merge-batch: the lane's own reading is not used (${why}); the merge is built and read\n`)
        return null
    }
    if (args.lanes.length !== 1) return null
    const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']).out)
    const record = readLaneRecord(common, laneSha)
    if (!record) return null
    const tree = git(['rev-parse', `${mergedSha}^{tree}`]).out
    const laneTree = git(['rev-parse', `${laneSha}^{tree}`]).out
    let addsOnly = false
    if (tree !== laneTree) {
        const differ = git(['diff', '--name-only', laneTree, tree]).out.split('\n').filter(Boolean)
        const kind = arrivalClass(differ, generated.map((one) => one.file))
        if (!['cheap', 'none'].includes(kind)) {
            return decline(`the merge's tree ${tree.slice(0, 12)} is not the lane tip's ${laneTree.slice(0, 12)}, and the difference reaches ${kind === 'build' ? 'the build' : 'the cases or the tools'} (${differ.filter((file) => arrivalClass([file], generated.map((one) => one.file)) === kind).slice(0, 3).join(', ')})`)
        }
        addsOnly = true
    }
    if (record.commit !== laneSha || record.tree !== laneTree) return decline(`its record names tree ${String(record.tree).slice(0, 12)} of ${String(record.commit).slice(0, 12)}`)
    const files = git(['diff', '--name-only', baseSha, mergedSha]).out.split('\n').filter(Boolean)
    const needsReading = reachesBuild(files) || reachesMachinery(files) || reachesCases(files)
    const built = path.join(common, 'camel-built', laneSha)
    if (reachesBuild(files) && !fs.existsSync(built)) return decline('no build record stands for the lane tip')
    if (needsReading) {
        const covers = laneReadingCovers(record, { plans: touchedPlans(baseSha), backends: touchedBackends(baseSha), tier: BASELINE_TIER })
        if (!covers.ok) return decline(covers.why)
    }
    const baseline = newestRedTable()
    if (!baseline) fail(2, 'no promotion red table (internal/reports/*-promotion-<n>-reds.tsv) was found to compare with; nothing was pushed')
    const known = parseRedTable(baseline.text)
    const { intermittent, newReds } = judgeReds(record.reds, known)
    process.stdout.write(
        `merge-batch: the lane's own reading of tree ${laneTree} stands for the merge${addsOnly ? ' (the merge adds only pages and records)' : ''}: ${record.total} case(s), ${record.reds.length} red, ${newReds.length} not in ${baseline.name} (from ${baseline.from}); no build and no plan run\n`,
    )
    for (const row of intermittent) process.stdout.write(`flaky red  ${row.plan}  ${row.test}  (${row.flaky})\n`)
    for (const one of newReds) process.stdout.write(`new red  ${one.plan}  ${one.case}\n`)
    const reading = needsReading
        ? { skipped: false, newReds, plans: record.plans, reds: record.reds.length, baseline: baseline.name, sameTree: tree, addsOnly: addsOnly ? laneTree : null }
        : { skipped: true, newReds: [], sameTree: tree, addsOnly: addsOnly ? laneTree : null }
    const readText = needsReading
        ? readingRecordText({
              scope: 'selected',
              plans: record.plans,
              backends: record.backends,
              reds: record.reds.length,
              baseline: baseline.name,
              intermittent,
              extra: [`same-tree-as=${laneSha}`, `tree=${tree}`],
          })
        : null
    return { reading, laneSha, builtFrom: fs.existsSync(built) ? built : null, readText }
}

/**
 * The seat has to be the tree this batch reads, and the tree it reads is a commit.
 *
 * A batch fetches, checks out the base, merges the lanes into it, and then builds and reads what came
 * out. A path that no commit holds is read by that build and that plan run while the push carries
 * only commits, so the reading would describe a tree nobody can fetch -- and one stray file in the
 * tree under test is enough to change what a case reads. So the batch stops here, before the fetch,
 * the checkout, the build and the read, and prints every path it found: whoever clears them has to
 * see which they are.
 *
 * Ignored paths are not a dirty seat. The build's `out/`, the runner's `test/results/` and whatever
 * else `.gitignore` covers are output, not work, and `git status` does not list them. The reading is
 * `--untracked-files=all` so an untracked directory is named by its files and not by the directory.
 * No switch skips this check: a batch reads the tree it names or it does not start.
 */
function refuseUncommittedSeat() {
    // `core.quotepath=false` so a name outside ASCII reaches the reader as it is: the list is there to
    // be acted on, and `"\346\234\252..."` is not a name anyone can hand back to a shell.
    const state = git(['-c', 'core.quotepath=false', 'status', '--porcelain', '--untracked-files=all'])
    const paths = state.out.split('\n').filter((line) => line !== '')
    if (paths.length === 0) return
    const listed = paths.map((line) => `  ${line}`).join('\n')
    fail(
        2,
        `the seat ${seat} is not the committed tree this batch reads: ${paths.length} path(s) are edited or untracked\n` +
            `${listed}\n` +
            'The merge seat reads only committed trees: commit what belongs in this batch, or remove it, and run the batch again. ' +
            'Ignored build output (out/, test/results/) is not listed and does not stop a batch.',
    )
}

function main() {
    const args = parseArgs(process.argv.slice(2))
    seat = path.resolve(args.seat)
    buildTimeout = args.buildTimeout
    readTimeout = args.readTimeout
    const startedAt = Date.now()
    refuseUncommittedSeat()
    if (args.fetch) {
        git(['fetch', '--quiet', args.remote])
    }
    // A stacked batch starts from the tip of a batch that has not landed yet, so it is built and read
    // while that one pushes: the commit is fetched from the seat that holds it when it is not here.
    if (args.stackOn && args.stackFrom) git(['fetch', '--quiet', args.stackFrom, 'HEAD'], { allowFailure: true })
    if (args.stackOn && git(['cat-file', '-e', `${args.stackOn}^{commit}`], { allowFailure: true }).code !== 0) {
        fail(2, `--stack-on ${args.stackOn} is not a commit in this seat${args.stackFrom ? ` (fetched ${args.stackFrom} HEAD)` : ''}; give --stack-from <the seat that holds it>`)
    }
    const baseSha = git(['rev-parse', '--verify', `${args.stackOn ?? args.base}^{commit}`]).out
    git(['checkout', '--quiet', '--detach', baseSha])

    generated = readGeneratedList()
    const skipped = []
    const merged = [] // { lane, sha } in merge order; the chain the build search runs over
    // A lane given as <branch>@<commit> is merged at that commit: the reading was taken there, and a
    // lane that went on committing after it was queued would otherwise bring commits nobody read.
    // The commit must still be on the branch, so a pin cannot name work the lane has dropped.
    const resolved = args.lanes.map((lane) => {
        const target = lane.pin ?? lane.branch
        const found = git(['rev-parse', '--verify', '--quiet', `${target}^{commit}`], { allowFailure: true })
        if (found.code !== 0) return { lane, sha: null }
        if (lane.pin) {
            const onBranch = git(['merge-base', '--is-ancestor', found.out, `${lane.branch}^{commit}`], { allowFailure: true })
            if (onBranch.code !== 0) {
                skipped.push({ branch: lane.branch, reason: `${lane.pin} is not on the branch` })
                return { lane, sha: undefined }
            }
            const tip = git(['rev-parse', `${lane.branch}^{commit}`]).out
            if (tip !== found.out) {
                const ahead = git(['rev-list', '--count', `${found.out}..${tip}`]).out
                process.stdout.write(`merge-batch: ${lane.branch} is merged at ${found.out.slice(0, 12)}, ${ahead} commit(s) before its tip\n`)
            }
        }
        return { lane, sha: found.out }
    }).filter((one) => one.sha !== undefined)

    // The pre-push hook refuses a push whose added lines carry process traces, and it says so only
    // after the build and the reading; asking the same checker about each lane's own added lines
    // first keeps one lane from costing the whole batch that wait. Returns the first hit lines
    // (up to three, joined) when the lane carries traces, otherwise null. A lane the check could not
    // read -- no checker in the seat, or a checker that failed on it -- is reported and merges
    // unchecked; the push hook reads it again.
    const processTraces = (lane, sha) => {
        const checker = path.join(seat, 'scripts', 'check-process-traces.mjs')
        const unchecked = (why) => {
            process.stdout.write(`merge-batch: the process-trace check could not read ${lane.branch} (${why}); merging it unchecked\n`)
            return null
        }
        if (!fs.existsSync(checker)) return unchecked(`the seat has no ${path.relative(seat, checker)}`)
        const base = git(['merge-base', baseSha, sha], { allowFailure: true })
        if (base.code !== 0 || !base.out) return unchecked('no merge base with the integration tip')
        const run = spawnSync(process.execPath, [checker, '--root', seat, '--range', `${base.out}..${sha}`], {
            encoding: 'utf8',
            maxBuffer: 256 * 1024 * 1024,
        })
        if (run.error) return unchecked(run.error.message)
        const out = run.stdout || ''
        if (run.status === 0) return null
        if (run.status !== 1) return unchecked(`exit ${run.status}: ${out.trim().split('\n')[0] || (run.stderr || '').trim().split('\n')[0] || 'no output'}`)
        const hits = out.split('\n').filter((line) => /^ {2}\S/.test(line)).map((line) => line.trim())
        if (hits.length === 0) return unchecked(`exit 1 with no listed line: ${out.trim().split('\n')[0] || 'no output'}`)
        return hits.slice(0, 3).join('; ')
    }

    // A lane's own commits (merge base to tip, first parent, no merges) that change only generated
    // files or records (the reports and work-item directories). Returns up to three "<hash> <title>"
    // strings joined; null when there is none or the lane's history could not be read.
    const noiseCommits = (sha) => {
        const base = git(['merge-base', baseSha, sha], { allowFailure: true })
        if (base.code !== 0 || !base.out) return null
        // Only a lane that touches the build, the cases or the tools is judged; pages, reports, records
        // and generated files are delivered as they are.
        const laneFiles = git(['diff', '--name-only', `${base.out}..${sha}`], { allowFailure: true })
        if (laneFiles.code !== 0 || !['build', 'read'].includes(arrivalClass(laneFiles.out.split('\n').filter(Boolean), generated.map((one) => one.file)))) return null
        const listed = git(['rev-list', '--first-parent', '--no-merges', `${base.out}..${sha}`], { allowFailure: true })
        if (listed.code !== 0 || !listed.out) return null
        const generatedFiles = new Set(generated.map((one) => one.file))
        const noisy = (file) => generatedFiles.has(file) || file.startsWith('internal/reports/') || file.startsWith('internal/work/')
        const hits = []
        for (const commit of listed.out.split('\n')) {
            const files = git(['diff-tree', '--no-commit-id', '--name-only', '-r', '--root', commit], { allowFailure: true })
            if (files.code !== 0 || !files.out) continue
            if (!files.out.split('\n').every(noisy)) continue
            hits.push(`${commit.slice(0, 12)} ${git(['log', '-1', '--format=%s', commit]).out}`)
        }
        return hits.length ? hits.slice(0, 3).join('; ') : null
    }

    const mergeAll = (candidates, afterReason) => {
        for (const { lane, sha } of candidates) {
            if (sha === null) {
                skipped.push({ branch: lane.branch, reason: 'the branch does not exist in the seat' })
                continue
            }
            if (git(['merge-base', '--is-ancestor', sha, 'HEAD'], { allowFailure: true }).code === 0) {
                skipped.push({ branch: lane.branch, reason: 'already in the tip' })
                continue
            }
            const traces = processTraces(lane, sha)
            if (traces) {
                skipped.push({ branch: lane.branch, reason: `its added lines carry process traces, which the pre-push hook refuses: ${traces}` })
                continue
            }
            const noise = noiseCommits(sha)
            if (noise) {
                skipped.push({ branch: lane.branch, reason: `it carries commits that change only generated files or records (internal/reports/, internal/work/), which a lane does not commit: ${noise}` })
                continue
            }
            const result = mergeOne(lane, sha, args.integration)
            if (result.ok) merged.push({ lane, sha: result.sha })
            else skipped.push({ branch: lane.branch, reason: afterReason ? `${afterReason}: ${result.reason}` : result.reason, conflict: result.conflict })
        }
    }
    mergeAll(resolved, '')
    if (merged.length > 0) checkAddedFilesPresent(baseSha, merged, new Map(resolved.map((one) => [one.lane, one.sha])))

    let buildSeconds = 0
    let builds = 0
    let baseBuilds = false // the integration tip is known to build once this is true
    // One lane whose merge has its own tip's tree, read on that tree: nothing to build or read again.
    const same = merged.length === 1 ? sameTreeReading(args, baseSha, merged[0].sha, resolved.find((one) => one.lane === merged[0].lane).sha) : null
    if (merged.length > 0 && !same) {
        for (;;) {
            git(['checkout', '--quiet', '--detach', merged[merged.length - 1].sha])
            const full = runBuild(args.build, `${merged.length} merge(s)`)
            buildSeconds += full.seconds
            builds += 1
            if (full.code === 0 && !full.timedOut) break
            if (full.timedOut || full.code !== args.redExit) {
                fail(2, `${noVerdict(full, args.redExit)}; nothing was pushed and no lane was dropped`)
            }
            if (!baseBuilds) {
                git(['checkout', '--quiet', '--detach', baseSha])
                const probe = runBuild(args.build, 'the integration tip itself')
                buildSeconds += probe.seconds
                builds += 1
                if (!probe.timedOut && probe.code === args.redExit) {
                    fail(7, `the integration tip itself does not build (${baseSha.slice(0, 12)}); no lane is to blame, none was dropped and nothing was pushed; fix the tip first`)
                }
                if (probe.timedOut || probe.code !== 0) {
                    fail(2, `${noVerdict(probe, args.redExit)}; nothing was pushed and no lane was dropped`)
                }
                baseBuilds = true
                git(['checkout', '--quiet', '--detach', merged[merged.length - 1].sha])
            }
            // The chain is a sequence of tips; the first one that does not build names its lane.
            let good = 0 // prefix length known to build (0 is the integration tip itself, built above)
            let bad = merged.length
            while (bad - good > 1) {
                const mid = Math.floor((good + bad) / 2)
                git(['checkout', '--quiet', '--detach', merged[mid - 1].sha])
                const probe = runBuild(args.build, `first ${mid} merge(s)`)
                buildSeconds += probe.seconds
                builds += 1
                if (probe.timedOut) fail(2, `${noVerdict(probe, args.redExit)}; nothing was pushed and no lane was dropped`)
                if (probe.code === 0) good = mid
                else if (probe.code === args.redExit) bad = mid
                else fail(2, `${noVerdict(probe, args.redExit)}; nothing was pushed and no lane was dropped`)
            }
            const culprit = merged[bad - 1]
            skipped.push({ branch: culprit.lane.branch, reason: 'the build fails with it (found by building prefixes of the batch)' })
            process.stdout.write(`merge-batch: dropping ${culprit.lane.branch}\n`)
            const keep = merged.slice(0, bad - 1)
            const rest = merged.slice(bad).map((one) => ({ lane: one.lane, sha: resolved.find((r) => r.lane === one.lane).sha }))
            merged.length = 0
            merged.push(...keep)
            git(['checkout', '--quiet', '--detach', keep.length ? keep[keep.length - 1].sha : baseSha])
            mergeAll(rest, `after dropping ${culprit.lane.branch}`)
            if (merged.length === 0) break
        }
    }

    let tip = merged.length ? merged[merged.length - 1].sha : baseSha
    git(['checkout', '--quiet', '--detach', tip])
    if (merged.length > 0) {
        const built = tip
        tip = regenerateGenerated(baseSha, tip)
        if (tip !== built) {
            // The commit changes only generated files, which the build does not read, so the record
            // of the build of `built` speaks for it.
            const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']).out)
            const from = path.join(common, 'camel-built', built)
            if (fs.existsSync(from)) fs.writeFileSync(path.join(common, 'camel-built', tip), `${fs.readFileSync(from, 'utf8').replace(/\n*$/, '\n')}carried-from=${built}\n`)
        }
    }

    if (merged.length > 0) {
        const added = planFieldsAdded(baseSha, git(['diff', '--name-only', baseSha, tip]).out.split('\n').filter(Boolean))
        if (added !== null) {
            process.stdout.write(`merge-batch: check ${PLAN_FIELDS_CHECK}: ${added.length} finding(s) the batch adds\n`)
            if (added.length > 0) {
                fail(2, `the plan-field check found ${added.length} entr${added.length === 1 ? 'y' : 'ies'} the batch adds (the tip's own are not counted):\n  ${added.slice(0, 8).join('\n  ')}\nnothing was read or pushed`)
            }
        }
    }
    const reading = same ? same.reading : merged.length > 0 ? readTip(args, baseSha, tip) : { skipped: true, newReds: [] }
    const held = reading.newReds.length > 0
    if (same && !held) {
        // The hook asks for a build and a reading on the pushed commit's first-parent line; the lane's,
        // taken on the same tree, are written to it, saying where they came from.
        const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']).out)
        fs.mkdirSync(path.join(common, 'camel-built'), { recursive: true })
        fs.mkdirSync(path.join(common, 'camel-read'), { recursive: true })
        if (same.builtFrom) fs.writeFileSync(path.join(common, 'camel-built', tip), `${fs.readFileSync(same.builtFrom, 'utf8').replace(/\n*$/, '\n')}carried-from=${same.laneSha}\n`)
        if (same.readText) fs.writeFileSync(path.join(common, 'camel-read', tip), same.readText)
    }

    let pushed = false
    let pushCode = 0
    // A stacked batch pushes only once the batch under it is on integration: its build and its
    // reading are of a tree that holds that batch, and pushed before it they would put that batch
    // on integration under this one's reading. It waits for integration to contain the commit it
    // stacked on (landed as it is, or merged onto later arrivals by its own retry), and stops when
    // that does not happen within --stack-wait: the batch under it was held or refused, and this
    // reading includes what kept it off.
    let stackLost = false
    if (args.push && merged.length > 0 && !held && args.stackOn) {
        const deadline = Date.now() + args.stackWait * 1000
        const pause = new Int32Array(new SharedArrayBuffer(4))
        for (;;) {
            const fetched = git(['fetch', '--quiet', args.remote, args.integration], { allowFailure: true })
            const landed = fetched.code === 0 && git(['merge-base', '--is-ancestor', baseSha, 'FETCH_HEAD'], { allowFailure: true }).code === 0
            if (landed) {
                process.stdout.write(`merge-batch: the batch this one stacks on (${baseSha.slice(0, 12)}) is on ${args.integration}; pushing\n`)
                break
            }
            if (Date.now() >= deadline) {
                stackLost = true
                process.stdout.write(`merge-batch: the batch this one stacks on (${baseSha.slice(0, 12)}) did not reach ${args.integration} within ${args.stackWait} s; nothing is pushed\n`)
                break
            }
            Atomics.wait(pause, 0, 0, Math.max(1, args.stackPoll) * 1000)
        }
    }
    if (args.push && merged.length > 0 && !held && !stackLost) {
        // A batch builds and reads for minutes, and integration may move meanwhile. When what arrived
        // touches nothing the build reads (a page, a backlog row), the batch is merged onto the new tip
        // as one merge: its first parent is the tip integration now has, as the hook asks of every
        // arrival, and its tree differs from the batch's only in what the build does not read. The
        // build and the reading recorded for the batch's tip therefore hold for that merge too, and are
        // carried to it, saying where they were taken. An arrival the build reads means the reading is
        // of a tree that is not the one integration would hold, so the batch stops there.
        const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']).out)
        let remerges = 0
        let pushedOnto = ''
        for (;;) {
            const run = spawnSync('git', ['-C', seat, 'push', args.remote, `HEAD:refs/heads/${args.integration}`], { encoding: 'utf8' })
            process.stdout.write(`${run.stdout || ''}${run.stderr || ''}`)
            pushCode = run.status ?? -1
            pushed = pushCode === 0
            if (pushed || remerges >= MAX_REMERGES) break
            if (git(['fetch', '--quiet', args.remote, args.integration], { allowFailure: true }).code !== 0) break
            const arrived = git(['rev-parse', 'FETCH_HEAD']).out
            // A refusal by the hook leaves integration where it was; merging again would change nothing.
            if (arrived === pushedOnto) break
            const since = git(['merge-base', tip, arrived], { allowFailure: true }).out
            if (!since) break
            const files = git(['diff', '--name-only', since, arrived]).out.split('\n').filter(Boolean)
            const generatedFiles = generated.map((one) => one.file)
            if (!['cheap', 'none'].includes(arrivalClass(files, generatedFiles))) {
                process.stdout.write(`merge-batch: integration moved to ${arrived.slice(0, 12)} with a change a reading depends on; run the batch again from the new tip\n`)
                break
            }
            const count = git(['rev-list', '--count', `${since}..${arrived}`]).out
            process.stdout.write(`merge-batch: integration moved to ${arrived.slice(0, 12)}; re-merging over ${count} commit(s) that touch no build input (${files.length} file(s)), and pushing without reading again\n`)
            remerges++
            pushedOnto = arrived
            git(['checkout', '--quiet', '--detach', arrived])
            const lanes = merged.map((one) => one.lane.branch).join(', ')
            const merge = git(
                ['merge', '--no-ff', '--quiet', '-m', `Merge the batch built and read at ${tip.slice(0, 12)}: ${lanes}\n\nLane-Reading: built and read at ${tip.slice(0, 12)}; the commits that arrived meanwhile change nothing the build reads`, tip],
                { allowFailure: true },
            )
            if (merge.code !== 0) {
                git(['merge', '--abort'], { allowFailure: true })
                process.stdout.write(`merge-batch: the batch does not merge onto ${arrived.slice(0, 12)} (${merge.err}); run the batch again from the new tip\n`)
                break
            }
            let landed = head()
            const landedFiles = git(['diff', '--name-only', tip, landed]).out.split('\n').filter(Boolean)
            if (!['cheap', 'none'].includes(arrivalClass(landedFiles, generatedFiles))) {
                process.stdout.write(`merge-batch: the merge onto ${arrived.slice(0, 12)} differs from the batch in a file the build reads; run the batch again from the new tip\n`)
                break
            }
            // The arrivals touched no plan, so the reading stands; what reads them are the cheap checks.
            // A generated file they changed is regenerated once on the merged tree, as part of the merge
            // that lands, exactly as at the end of a batch; then every generated file's check, the
            // links and the reports index run on the result.
            landed = regenerateGenerated(landed, landed, files.filter((file) => generatedFiles.includes(file)))
            const planAdded = planFieldsAdded(baseSha, git(['diff', '--name-only', baseSha, landed]).out.split('\n').filter(Boolean))
            const gates = [
                ...generated.map((one) => one.check),
                ...['check-doc-links.mjs', 'reports-index.mjs --check']
                    .filter((script) => fs.existsSync(path.join(seat, 'scripts', script.split(' ')[0])))
                    .map((script) => `"${process.execPath}" scripts/${script}`),
            ]
            const red = gates.find((command) => spawnSync(command, { cwd: seat, shell: true, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 }).status !== 0) ?? (planAdded && planAdded.length > 0 ? `${PLAN_FIELDS_CHECK}: ${planAdded.length} finding(s) the batch adds` : undefined)
            if (red) {
                git(['checkout', '--quiet', '--force', '--detach', tip])
                process.stdout.write(`merge-batch: the merge onto ${arrived.slice(0, 12)} fails a cheap check (${red}); run the batch again from the new tip\n`)
                break
            }
            for (const kind of ['camel-built', 'camel-read']) {
                const from = path.join(common, kind, tip)
                if (!fs.existsSync(from)) continue
                fs.writeFileSync(path.join(common, kind, landed), `${fs.readFileSync(from, 'utf8').replace(/\n*$/, '\n')}carried-from=${tip}\n`)
            }
            const summaryFrom = path.join(common, 'camel-read', `${tip}.summary.json`)
            if (fs.existsSync(summaryFrom)) fs.copyFileSync(summaryFrom, path.join(common, 'camel-read', `${landed}.summary.json`))
        }
    }

    const total = (Date.now() - startedAt) / 1000
    process.stdout.write('\nmerge-batch summary\n')
    process.stdout.write(`  base      ${baseSha}\n  tip       ${tip}\n`)
    process.stdout.write(`  merged    ${merged.length}\n`)
    for (const one of merged) process.stdout.write(`    ${one.lane.branch}  ${one.sha.slice(0, 12)}\n`)
    process.stdout.write(`  skipped   ${skipped.length}\n`)
    for (const one of skipped) process.stdout.write(`    ${one.branch}: ${one.reason}\n`)
    process.stdout.write(`  builds    ${builds}, ${buildSeconds.toFixed(1)} s\n`)
    process.stdout.write(`  total     ${total.toFixed(1)} s\n`)
    process.stdout.write(
        `  reading   ${reading.sameTree ? `${reading.addsOnly ? `the lane's own, tree ${reading.addsOnly}; the merge adds only pages and records` : `the lane's own, on the same tree ${reading.sameTree}`}${reading.skipped ? '' : `; ${reading.plans.length} plan(s), ${reading.reds} red, ${reading.newReds.length} new against ${reading.baseline}`}` : reading.skipped ? 'not needed (no path the build reads)' : `${reading.plans.length} plan(s), ${reading.reds} red, ${reading.newReds.length} new against ${reading.baseline}`}\n`,
    )
    for (const one of reading.newReds) process.stdout.write(`    new red  ${one.plan}  ${one.case}\n`)
    process.stdout.write(`  pushed    ${held ? 'no (new reds)' : stackLost ? 'no (the batch it stacks on did not land)' : args.push ? (merged.length === 0 ? 'nothing to push' : pushed ? 'yes' : `REFUSED (exit ${pushCode})`) : 'no (--push not given)'}\n`)
    process.stdout.write(
        `MERGE_BATCH_RESULT ${JSON.stringify({
            base: baseSha,
            stackedOn: args.stackOn ?? null,
            tip,
            merged: merged.map((one) => ({ branch: one.lane.branch, sha: one.sha })),
            skipped: skipped.map((one) => ({ branch: one.branch, reason: one.reason })),
            builds,
            buildSeconds,
            totalSeconds: total,
            pushed,
            newReds: reading.newReds,
            sameTree: reading.sameTree ?? null,
        })}\n`,
    )
    if (held) {
        fail(5, `the plans the batch touched have ${reading.newReds.length} red(s) that ${reading.baseline} does not list; nothing was pushed (the seat decides which lane brought them)`)
    }
    if (stackLost) {
        fail(6, `the batch this one stacks on (${baseSha.slice(0, 12)}) did not land; nothing was pushed -- run the batch again from integration's tip`)
    }
    if (args.push && merged.length > 0 && !pushed) {
        fail(3, 'the push was refused (the integration tip may have moved, or a hook refused it); run the batch again from the new tip')
    }
}

main()
