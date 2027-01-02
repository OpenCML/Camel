#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A promotion as one job that is started, polled and never waited on.
 *
 * `integration` takes lane branches optimistically and only builds them. A promotion is the safety
 * net behind that: the whole fast layer measured on the integration tip, the reds compared by plan
 * id and case name with the immediately previous promotion's red table, the three records written
 * (red table, per-case durations, the promotion record the push hook asks for), and, when asked and
 * no red is new, `develop` fast-forwarded to exactly the commit that was measured.
 *
 * Two of those records are written into the reports directory and the per-case times are not: they
 * are a reading, and they live on the branch named after the promotion and the commit it measured,
 * above the commit that lands, not in it. The next promotion reads them from that branch; the
 * `durations_file` of a promotion record names a path inside it.
 *
 * A reading counts only when it is complete: the layer command has to exit the way a finished run
 * exits, and every case of the previous promotion's reading has to be in this one. Anything else
 * fails the job without records or publish. Timeouts are the plan runner's business: it re-runs
 * each timed-out case once, alone, at twice its limit, and the promotion reads that result. What is
 * left of a red is read off the row's own fields and written into `host_fate`, apart from the
 * semantic reds: a `crashed` case (a signal ended it) is a red and blocks the publish; a timed-out
 * case is `hung` when it spent under a quarter of its wall on CPU, `runaway` when it spent several
 * times the CPU its last passing run can have used, and `load-induced` otherwise (or when it passed
 * once alone); `hung` and `runaway` are reds. One the host read no CPU for is `unmeasured` --
 * neither red nor green -- and the record says so rather than choosing.
 *
 * Beside the reading the promotion compile-checks the same commit once more, in a tree of its own:
 * the lanes, the merge batches and the layer all build Release, which compiles the diagnostic
 * counts out, so nothing before this point has compiled the profile (`CAMEL_PROFILE_BUILD=1`)
 * sources. The check builds the Release configuration -- Release's own flags, no debug information
 * -- with that macro set to 1 for every target, so each command line is the same commit's Release
 * build's but for the one definition and the Release objects answer it from the shared cache. It
 * collects no install and drops the Release outputs it compiled; it answers only whether the commit
 * still compiles and links. A promotion started with --publish runs it when the layer has built and
 * begins its plans, so the two builds do not wait for one slot; one started without leaves it to
 * `publish --job`. `develop` moves only when it exits 0; a commit that does not compile, and a
 * check that gave no answer (the host went away), are both not published, and `publish --job`
 * checks again.
 *
 * The caller never holds a foreground wait. `start` takes the one promotion lock, writes a job
 * directory, launches a detached worker and returns; `status` reads the directory (and finds a
 * dead or wedged worker, ends what it left behind and releases the lock); `cancel` ends the
 * worker's whole process tree and cleans up. The job mechanics are in `scripts/lib/job.mjs`.
 *
 * Usage:
 *   node scripts/promote.mjs start [--tip <ref>] [--publish] [options]
 *   node scripts/promote.mjs status [<id>] [--lines <n>] [--json]
 *   node scripts/promote.mjs cancel [<id>]
 *   node scripts/promote.mjs publish --job <id> [--state-dir <dir>]
 *   node scripts/promote.mjs tag --job <id> [--state-dir <dir>]
 *   node scripts/promote.mjs tag --promotion <n> [--repo <path>] [--remote <name>]
 *   node scripts/promote.mjs run --job <id> --state-dir <dir>        (what `start` launches)
 *
 * A promotion is started in a seat tree checked out at the measured commit; the main checkout is not
 * used to start one -- it is refused when its verdict tools are not the measured commit's, naming the
 * files that differ.
 *
 * `publish` is the publish step of a finished job that was started without --publish, run on the
 * reading the job already has instead of measuring again. It publishes what `start --publish` would
 * have, with the job's own publish command and settings, and refuses (exit 2, one sentence) a job
 * that is not finished, whose reading is not a complete reading of the whole layer, whose layers do not
 * hold the previous promotion's (a reading that drops a layer loses the comparison; one that adds a
 * layer keeps it, over the layers both hold), that found a new red, that already published, or when the
 * remote's develop is not an ancestor of the measured commit. It takes the promotion lock while it
 * publishes (exit 3 when a live promotion holds it) and adds to the job and to its promotion record
 * that the publish came after the measurement, by this subcommand.
 *
 * Options of `start` (kept in `job.json`, so the other subcommands need none of them):
 *   --tip <ref>             what to measure; default origin/integration, else integration
 *   --publish               fast-forward develop to the measured commit when no red is new
 *   --repo <path>           the repository (default: the one this script is in)
 *   --state-dir <dir>       where jobs live; default `stateDir` of internal/tools/camel-gate.local.json
 *
 * A red is known because a card answers for it, and a card is written in one place: the card table the
 * reports directory holds (`<date>-promotion-reds-cards.tsv`, `plan`, `entry` and `item`), read from the
 * measured tip. This tool reads that table and nothing else, so a red whose case is not in it is new,
 * and a claim that should outlive one reading is a row there rather than something handed to a run.
 *   --layer <command>       runs the whole fast layer in {worktree} ({backends}: the back ends to read, comma-joined, or `all`); must leave {worktree}/test/results/fetched/<run>/summary.json; a command that
 *                           names another tier (`fast,slow`, `slow`, `all`) needs --approved-by
 *   --approved-by <id>      the owner's dispatch id for a promotion that reads a layer beyond fast
 *   --compile-command <c>   compile-checks {tree} (a checkout of {sha}) by building the Release
 *                           configuration with CAMEL_PROFILE_BUILD=1, no install collected, and
 *                           dropping the Release outputs it compiled; exit 0 is what lets develop
 *                           move (default: camel-remote.ps1 -Build profile -CompileCheck, with no
 *                           plan)
 *   --layer-timeout <s>     the layer command is ended with its whole tree after this long (default 7200)
 *   --short-timeout <s>     the same for the tree-maker, the cleanup and the publish command (default 600)
 *   --list-cases-command <c>  lists the plan tree of {worktree}, every tier and kind of plan, as the runner's
 *                           `--list-cases` prints it (default: the runner over test/plans and the perf and
 *                           stress directories the tree has); tells a case that left the layer from one that is gone
 *   --cleanup <command>     ends and drops the remote run of {worktree}; used when a job ends abnormally
 *   --publish-command <c>   publishes {sha} to develop from {worktree}
 *   --daily-all-command <c>  the independent whole-tree daily reading started after a successful publish;
 *                           {readingTree} is the reading's own tree at the published commit and {dir} the job directory; its output goes to
 *                           <dir>/daily-all.log. It is never awaited and cannot change the publication; an
 *                           explicit empty string turns the hook off
 *   --publish-worktree <p>  the tree the publish runs in (default: mergeWorktree of the local settings)
 *   --tree-maker <command>  makes a missing tree ({repo}, {tree}, {sha}); the default is
 *                           internal/tools/new-worktree.ps1, which copies the machine-local settings
 *                           file and installs the push hooks. A failure ends the job in phase 'tree'
 *   --remote <name>         default origin;  --develop <branch> default develop
 *   --reports <dir>         where the promotion records live in the repository (default internal/reports)
 *   --reports-ref <ref>     the tree the previous promotion is read from (default: the measured tip)
 *   --jobs <n>              passed to the layer command as {jobs} (default 16)
 *   --reread-command <c>    re-reads the cases the last two promotions excused as "not comparable",
 *                           one command over {worktree}, {backends}, {jobs} and {entries} (the names,
 *                           comma-joined); without it a twice-excused case is disclosed, not re-read
 *   --rerun-alone-command <c>
 *                           re-runs a timed-out case once, alone, in {worktree} at {jobs} 1, with
 *                           {entries} naming the case and the same {worktree}, {backends}, {repo},
 *                           {remote}, {develop}, {sha} the layer command gets. A case that passes was
 *                           the window's (not a new red, not a card); one that fails again is judged
 *                           by its CPU against its wall (see below). Without it the timeout cases are
 *                           judged by that share alone and the record says the re-run was not made
 *   --heartbeat-limit <s>   a worker silent for longer than this is dead (default 180)
 *   --heartbeat-interval <s>  how often the worker beats (default 20)
 *   --no-fetch              do not fetch develop before publishing
 *
 * `summary.json` is the plan runner's own file: `test_timings[]` rows with `plan`, `plan_path`,
 * `test`, `status` (the case's final verdict), `red_reason` (one word for why it is red, and
 * `first_failure`, the failure's first line verbatim -- the runner's own account, and the only source
 * of the red table's class and evidence columns; a record written before those cells existed carries
 * neither and is reported as such), `timed_out`, `signal` (the signal that ended the case,
 * where one did), `rerun` (present on a case that timed out and was re-run: `{first_timed_out,
 * first_signal, status}`), `child_ms` and `slot_ms`.
 *
 * Exit codes: `start` 0 started, 2 could not start, 3 a live promotion holds the lock; `status` 0, 2
 * no such job; the worker 0 no new red, 1 new reds, 2 an error.
 */

import { spawn, spawnSync } from './lib/child-process.mjs'
import { ALLOW_STALE_TOOL_FLAG, guardToolVersion } from './lib/tool-self-version.mjs'
import crypto from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { fetchedSince, hostNameOfLog, runNameOfLog, summaryOfRun } from './lib/fetched.mjs'
import { movedTarget } from './lib/case-name-parts.mjs'
import { cardsByCase, cardTableOn, knownByCardOf, misplacedCards, redClass, standingCards } from './lib/promotion-cards.mjs'
import { listBackends } from './lib/list-backends.mjs'
import { judgeReading, layerChange, splitBaselineReds } from './lib/promotion-compare.mjs'
import { releaseRefusal } from './lib/promotion-build.mjs'
import { readingProblems } from './lib/promotion-reading.mjs'
import { nextPromotionNumber } from './lib/promotion-number.mjs'
import { dropOldPromotionRecords, KEEP as RETENTION_KEEP } from './lib/promotion-retention.mjs'
import { commitDurationsOnBranch } from './lib/durations-commit.mjs'
import { landRecords, mergeRecordsOntoTip } from './lib/records-landing.mjs'
import {
    Children,
    TERMINAL,
    acquireLock,
    appendLog,
    createJob,
    jobDirOf,
    killJobProcesses,
    liveness,
    listJobs,
    lockOwner,
    mayStillRun,
    markEnded,
    readJob,
    reassignLock,
    releaseLock,
    runLimitedSync,
    splitCommand,
    startDetached,
    startTimeOf,
    tailLog,
    updateJob,
} from './lib/job.mjs'

const SCRIPT = fileURLToPath(import.meta.url)
const SCRIPT_REPO = path.resolve(path.dirname(SCRIPT), '..')

// The gpu observation needs no switch: whether this host has a device to observe is asked on the host,
// and a host without one prints `state=not-applicable` and sweeps nothing. That is why the layer line
// below names no gpu option at all -- and why a promotion on a CUDA-less host does not wait for a
// sweep whose red set would differ every run.
//
// `-Build release`: the build is named here rather than left to the tool's default. A promotion's red
// table is what every lane compares against, and a profile build reports some cases as green that
// Release does not run the same way.
const DEFAULT_LAYER =
    'pwsh -NoProfile -File "{worktree}/internal/tools/camel-remote.ps1" -Path "{worktree}" -Plan test/plans -Backends "{backends}" -Tier fast -Jobs {jobs} -Reserved -Kind promote -Build release -FetchFile summary.json -FromThisRun'
// The profile compile check: the Release configuration (Release's own flags, no debug
// information) built with CAMEL_PROFILE_BUILD=1 and every target; it collects no install and drops
// the Release outputs it compiled. `-Kind merge`, not `promote`: what a promotion run builds is
// kept under the measured revision, and that place is the Release install's.
const DEFAULT_COMPILE =
    'pwsh -NoProfile -File "{tree}/internal/tools/camel-remote.ps1" -Path "{tree}" -Reserved -LeaveReservedSlot -Kind merge -Build profile -CompileCheck'
// Its own file: the layer's run, host and plan count are read out of the worker log by what a run prints.
const COMPILE_LOG = 'compile.log'
// Two steps, in this order: the run on the host is ended and its checkout freed, then the checkout is
// removed. Ending the local side alone leaves the host's run holding the checkout until its watchdog
// notices, and a job started in between finds no place to run.
export const DEFAULT_CLEANUP = [
    'pwsh -NoProfile -File "{worktree}/internal/tools/camel-remote.ps1" -Path "{worktree}" -Cancel',
    'pwsh -NoProfile -File "{worktree}/internal/tools/camel-remote.ps1" -Path "{worktree}" -Clean',
]
const DEFAULT_TREE_MAKER =
    'pwsh -NoProfile -File "{repo}/internal/tools/new-worktree.ps1" -Path "{tree}" -Detach {sha} -FromCheckout "{repo}" -NoFetch'
// What the record's `scope` says of a reading of the whole plan tree.
const WHOLE_SCOPE = 'test/plans (the whole plan tree)'
const DEFAULT_PUBLISH = 'git -C "{worktree}" push {remote} {sha}:refs/heads/{develop}'
// After a successful publish: the independent daily-all script decides by the landed records whether a
// whole-tree slow reading is due. It is started detached and its output goes to its own log; a script
// that cannot start costs the promotion one line and nothing else.
const DEFAULT_DAILY_ALL =
    'node "{readingTree}/scripts/daily-all.mjs" --worktree "{readingTree}" --tip "{sha}" --remote "{remote}" --log-dir "{dir}/daily-all"'

/** One line naming the cases taken in as known, the first few and the total. */
function knownNamesLine(names, shown = 10) {
    const head = names.slice(0, shown).join(', ')
    return `[known] ${names.length} case(s) taken in as known: ${head}${names.length > shown ? `, and ${names.length - shown} more` : ''}`
}

function say(line) {
    process.stdout.write(`${line}\n`)
}

// ---------------------------------------------------------------- the layer template's switches
//
// `--layer` is a command line with `{worktree}`, `{backends}` and `{jobs}` in it, and the default one
// above is what every promotion means unless the caller says otherwise. The two functions below treat
// it as what it is -- a template with switches -- so that a template which writes only part of them
// gets the rest from the default instead of from the tool the template happens to run.

/** A command line split into words, keeping a quoted value in one word. */
function commandWords(command) {
    const words = []
    let word = ''
    let quoted = false
    for (const ch of command) {
        if (ch === '"') {
            quoted = !quoted
            word += ch
            continue
        }
        if (!quoted && /\s/.test(ch)) {
            if (word !== '') words.push(word)
            word = ''
            continue
        }
        word += ch
    }
    if (word !== '') words.push(word)
    return words
}

/**
 * Where the switches of the layer's own tool start: after the `camel-remote.ps1` it runs.
 *
 * The words before it belong to the launcher (`pwsh -NoProfile -File`), and appending a launcher's
 * switch to a template that already has its own launcher would be noise at best. A layer that runs
 * something else (the tests' stub) has no such word, and there every word after the program is the
 * tool's, which is where the index falls.
 */
function layerSwitchStart(words) {
    const at = words.findIndex((word) => /(?:^|[\\/])camel-remote\.ps1"?$/.test(word))
    return at === -1 ? 0 : at + 1
}

/**
 * The switches a layer command carries, in order, as `{ name, key, value, text }`.
 *
 * `text` is the switch as the line has it (`-Build release`, `-FetchFile summary.json`), so a template
 * can be rebuilt out of its own words; `key` is the spelling-insensitive name (`build` for `-Build`),
 * because a template may spell a switch the way the tool it runs spells it (`--tier`).
 */
function switchesOf(command) {
    const words = commandWords(command)
    const switches = []
    for (let i = layerSwitchStart(words); i < words.length; i += 1) {
        const word = words[i]
        const inline = /^(-{1,2})([A-Za-z][\w-]*)=(.*)$/.exec(word)
        if (inline) {
            switches.push({ name: inline[2], key: inline[2].toLowerCase(), value: inline[3], text: word })
            continue
        }
        const named = /^(-{1,2})([A-Za-z][\w-]*)$/.exec(word)
        if (!named) continue
        const next = words[i + 1]
        const takesValue = next !== undefined && !/^-{1,2}[A-Za-z]/.test(next)
        switches.push({
            name: named[2],
            key: named[2].toLowerCase(),
            value: takesValue ? next : '',
            text: takesValue ? `${word} ${next}` : word,
        })
        if (takesValue) i += 1
    }
    return switches
}

/**
 * A layer template with the switches it leaves out taken from the default one.
 *
 * A template that writes only part of the switches does not fail: the tool behind it falls back to
 * its own default, so a promotion whose template left `-Build` out measured a profile build while its
 * header -- and the record -- said nothing of the kind, and its red table was compared with tables of
 * Release. Refusing such a template instead moves the trap one step earlier and leaves a caller
 * rewriting a command line it copied from documentation; inheriting the default keeps the reading the
 * one the promotion means. What the template itself writes wins: a template that names another build
 * is refused where the reading is asked for (`refuseUnapprovedLayer`), never silently replaced.
 */
function layerWithDefaults(template) {
    const given = new Set(switchesOf(template).map((sw) => sw.key))
    const inherited = []
    for (const sw of switchesOf(DEFAULT_LAYER)) {
        if (given.has(sw.key)) continue
        inherited.push(sw)
    }
    const command = inherited.length === 0 ? template : `${template} ${inherited.map((sw) => sw.text).join(' ')}`
    return { command, inherited }
}

/** The layer this run will use: the template it was given, or the default, with the default's switches filled in. */
function effectiveLayerOf(flags) {
    return layerWithDefaults(flags.layer || DEFAULT_LAYER)
}

function fail(code, why, detail = {}) {
    process.stderr.write(`promote: ${why}\n`)
    // The refusal as fields beside the sentence, on the same stream: `reason` is the name a caller
    // acts on and does not change with the wording, and the rest is what the refusal is about. A
    // refusal already arrives on stderr, so a caller that reads one reads it there. Only a refusal
    // that names a reason gains the line: the others are one sentence by design, and a caller that
    // reads the sentence of a publish refusal reads exactly one line.
    if (detail.reason) process.stderr.write(`PROMOTE_REFUSAL ${JSON.stringify({ exit: code, ...detail })}\n`)
    process.exit(code)
}

// ---------------------------------------------------------------- arguments and settings

function parseArgs(argv) {
    const out = { positional: [], flags: {} }
    const valued = new Set([
        'tip', 'repo', 'state-dir', 'layer', 'cleanup', 'publish-command', 'publish-worktree', 'tree-maker', 'remote',
        'develop', 'reports', 'reports-ref', 'jobs', 'heartbeat-limit', 'heartbeat-interval', 'lines', 'job',
        'layer-timeout', 'short-timeout', 'list-cases-command', 'approved-by', 'unread',
        'reread-command', 'rerun-alone-command', 'promotion', 'compile-command', 'daily-all-command',
    ])
    const bare = new Set(['publish', 'no-fetch', 'json', ALLOW_STALE_TOOL_FLAG.slice(2)])
    for (let i = 0; i < argv.length; i += 1) {
        const word = argv[i]
        if (!word.startsWith('--')) {
            out.positional.push(word)
            continue
        }
        const name = word.slice(2)
        if (bare.has(name)) out.flags[name] = true
        else if (valued.has(name)) {
            if (i + 1 >= argv.length) fail(2, `--${name} needs a value`)
            i += 1
            out.flags[name] = argv[i]
        } else fail(2, `unknown argument '${word}'`)
    }
    return out
}

function git(repo, args, { allowFailure = false } = {}) {
    const run = spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', maxBuffer: 256 * 1024 * 1024 })
    if (run.status !== 0) {
        if (allowFailure) return null
        throw new Error(`git ${args.join(' ')} failed: ${(run.stderr || run.error?.message || '').trim()}`)
    }
    return run.stdout.replace(/\n+$/, '')
}

// The ssh command a push from `tree` would use (core.sshCommand, else plain ssh), told to refuse
// rather than ask.
function publishSshCommand(tree) {
    const configured = git(tree, ['config', '--get', 'core.sshCommand'], { allowFailure: true }) || 'ssh'
    return /BatchMode/i.test(configured) ? configured : `${configured} -o BatchMode=yes`
}

// Who the push reached the remote as, asked with the same ssh command the push used: a remote that
// lets one account past a protected branch and refuses another reads the same to every other check
// (both can fetch, both pass the hook), so a refused publish says which account it was. Answers
// only for an ssh remote; anything else, or no answer within the limit, is left unsaid.
function remoteIdentity(tree, remote, env) {
    const url = git(tree, ['remote', 'get-url', remote], { allowFailure: true }) || ''
    const host = (url.match(/^(?:ssh:\/\/)?([^@/:\s]+@[^/:\s]+)[:/]/) || [])[1]
    if (!host || !env.GIT_SSH_COMMAND) return ''
    const run = spawnSync(`${env.GIT_SSH_COMMAND} -T ${host}`, { shell: true, env, encoding: 'utf8', timeout: 20000 })
    const lines = `${run.stderr || ''}\n${run.stdout || ''}`.split(/\r?\n/).map((line) => line.trim()).filter(Boolean)
    return lines.find((line) => /^Hi |authenticated|Welcome/i.test(line)) || lines[0] || ''
}

function localSettings(repo) {
    try {
        return JSON.parse(fs.readFileSync(path.join(repo, 'internal', 'tools', 'camel-gate.local.json'), 'utf8'))
    } catch {
        return {}
    }
}

/**
 * The tree a publish runs in: the one the job was started with, else the settings' `mergeWorktree` --
 * the one worktree the pre-push hook allows to push `develop` -- else a tree of the promotion's own
 * under the state directory. `publish` and the start-time check both ask this one function, so a
 * pre-check cannot pass on a tree the publish would then refuse.
 */
function publishTreeOf(flagsOrConfig, repo, dir) {
    let tree = flagsOrConfig.publishWorktree || flagsOrConfig['publish-worktree'] || null
    if (!tree) tree = localSettings(repo).mergeWorktree
    if (Array.isArray(tree)) tree = tree[0]
    if (typeof tree === 'string' && tree.includes(';')) tree = tree.split(';')[0]
    if (!tree || tree.startsWith('<')) tree = path.join(path.dirname(path.dirname(dir)), 'publish-tree')
    return tree
}

/**
 * The trees a tree's own settings let push `develop`, read the way scripts/hooks/pre-push reads them:
 * `mergeWorktree` is one path, a list, or paths joined by ';'. `{ error }` where the file is missing,
 * unreadable or names none -- each of which the hook refuses.
 */
function mergeWorktreesNamedBy(tree) {
    const file = path.join(tree, 'internal', 'tools', 'camel-gate.local.json')
    let doc
    try {
        doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch {
        return { error: `${file} could not be read as JSON` }
    }
    const value = doc ? doc.mergeWorktree : undefined
    const list = (Array.isArray(value) ? value : [value])
        .filter((one) => one !== undefined && one !== null)
        .flatMap((one) => String(one).split(';'))
        .map((one) => one.trim())
        .filter(Boolean)
    if (list.length === 0) return { error: `${file} has no 'mergeWorktree'` }
    return { list }
}

/**
 * Why `tree` cannot take a publish right now, or null when it can.
 *
 * The answer is wanted *before* the layer runs, so that a tree which cannot take the publish costs a
 * second instead of a measured layer. A lane that checks this tree out leaves its work in it, and the
 * publish then refuses: it commits the records in that tree, and it checks the measured commit out
 * there, so the tree has to be a worktree of its own, empty of work and standing on no branch. The
 * settings' `mergeWorktree` names it, and it sits in the same directory as the pool's slots:
 *  - absent, or not yet a worktree: the publish makes it, so that is not a refusal;
 *  - a main checkout: its HEAD is a person's, and the publish would move it;
 *  - not clean: the publish commits records in that tree, and it would commit somebody's work too;
 *  - on a branch: a branch there is a lane's, and the publish tree is not lent to a lane.
 */
function publishTreeRefusal(tree) {
    if (!fs.existsSync(tree)) return null
    if (!fs.existsSync(path.join(tree, '.git'))) {
        return `the publish tree ${tree} exists but is not a git worktree, so a publish cannot run in it`
    }
    // The push is refused by scripts/hooks/pre-push unless the pushing tree's own settings name it as
    // `mergeWorktree`; the same question is asked here, the same way, so a start that passes this
    // check does not measure a layer for a publish the hook will then refuse.
    // Only where the hook runs: a tree whose pushes run no pre-push hook (a fixture, a tree made without
    // the repository's hooks path) is not refused by it, and refusing it here would be a second rule.
    const hooksDir = git(tree, ['rev-parse', '--git-path', 'hooks'], { allowFailure: true })
    const hookRuns = hooksDir !== null && fs.existsSync(path.resolve(tree, hooksDir.trim(), 'pre-push'))
    const allowed = hookRuns ? mergeWorktreesNamedBy(tree) : { list: [path.resolve(tree)] }
    if (allowed.error) {
        return `the publish tree ${tree} cannot push develop: ${allowed.error} (scripts/hooks/pre-push reads that file and refuses the push)`
    }
    const normalize = (one) => String(one).toLowerCase().replace(/\\/g, '/').replace(/\/+$/, '')
    if (!allowed.list.some((one) => normalize(one) === normalize(path.resolve(tree)))) {
        return (
            `the publish tree ${tree} cannot push develop: its own internal/tools/camel-gate.local.json names ` +
            `${allowed.list.join(', ')} as mergeWorktree, and scripts/hooks/pre-push lets only that tree push; ` +
            'pass the tree it names to --publish-worktree, or correct that key in this tree'
        )
    }
    if (fs.statSync(path.join(tree, '.git')).isDirectory()) {
        return `the publish tree ${tree} is a main checkout; publish from a worktree made for it (set mergeWorktree or --publish-worktree to one)`
    }
    const status = git(tree, ['status', '--porcelain'], { allowFailure: true })
    if (status === null) return `the publish tree ${tree} could not be read`
    if (status !== '') {
        const said = status.split('\n').map((line) => line.trim()).filter(Boolean)
        return `the publish tree ${tree} is not clean (${said.slice(0, 3).join('; ')}${said.length > 3 ? `, and ${said.length - 3} more` : ''}); commit or discard that work there, detach the tree, and start again`
    }
    const branch = git(tree, ['rev-parse', '--abbrev-ref', 'HEAD'], { allowFailure: true })
    if (branch && branch !== 'HEAD') {
        return `the publish tree ${tree} is on branch ${branch}: a branch there is a lane's, and the publish tree is not lent to a lane; move that lane to a pool slot and detach this tree (git -C "${tree}" checkout --detach <the commit integration is at>)`
    }
    return null
}

function stateRootOf(flags, repo) {
    const dir = flags['state-dir'] || localSettings(repo).stateDir
    if (!dir || String(dir).startsWith('<')) {
        fail(2, 'no state directory: pass --state-dir, or set `stateDir` in internal/tools/camel-gate.local.json')
    }
    return path.join(path.resolve(dir), 'promotion')
}

/**
 * The back ends a promotion reads: the selection file's own answer for the files the promotion range
 * holds -- the default back end alone, or every back end when the range touches one back end's sources
 * -- as a comma-joined list, `all`, and the line that says why. An answer that cannot be had is an
 * error, not `all` (see lib/list-backends.mjs). The tree is the one to ask in; the list of files is
 * written to `dir`.
 */
function backendsToRead({ repo, tree, dir, tip, remote, develop }) {
    const base = git(repo, ['rev-parse', '--verify', '--quiet', `${remote}/${develop}^{commit}`], { allowFailure: true })
    if (!base) throw new Error(`the back ends to read cannot be chosen: ${remote}/${develop} is not a commit in ${repo}`)
    const files = git(repo, ['diff', '--name-only', base, tip], { allowFailure: true })
    if (files === null) throw new Error(`the back ends to read cannot be chosen: the files changed between ${base} and ${tip} could not be listed`)
    const changed = path.join(dir, 'changed-since-develop.txt')
    fs.writeFileSync(changed, files + String.fromCharCode(10))
    const answer = listBackends({ tree, args: ['--changed-files', changed] })
    return { list: answer.backends, text: answer.backends ? answer.backends.join(',') : 'all', why: answer.why }
}

/**
 * The entries of a tree's fast layer that run over more than one back end, and the copies they make:
 * `{ entries, copies, names }`. A plan entry with `backends = ["nvm", "fvm", ...]` is one case per
 * back end, and only the copies a run is told to read are read -- so this is the count of entries
 * whose other copies the reading's answer leaves out, reported by `layerBackends` beside that answer.
 *
 * Read with the runner of the tree being measured (`loadPlanEntries`, `testTier`), not by parsing the
 * plan files a second way: two readings of a plan file drift, and the one that drifts is this one. The
 * plan tree is walked the way the runner walks it for a directory target, and the layer of each entry
 * is the runner's own answer.
 */
async function multiBackendEntries(tree) {
    const plansRoot = path.join(tree, 'test', 'plans')
    const runnerFile = path.join(tree, 'test', 'tools', 'run-tests.mjs')
    // A tree with no plan tree of its own has no layer to count -- the layer command would find
    // nothing to read there either. That answer is named, not turned into a zero: a promotion whose
    // plan tree went missing would otherwise read fvm alone and say nothing about it.
    if (!fs.existsSync(plansRoot)) return { entries: 0, copies: 0, names: [], unreadable: `${plansRoot} does not exist` }
    if (!fs.existsSync(runnerFile)) return { entries: 0, copies: 0, names: [], unreadable: `${runnerFile} does not exist` }
    const runner = await import(pathToFileURL(runnerFile).href)
    const planFiles = []
    const walk = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) walk(full)
            else if (entry.name.endsWith('.plan.toml')) planFiles.push(full)
        }
    }
    walk(plansRoot)
    const names = new Set()
    let entries = 0
    let copies = 0
    for (const planPath of planFiles) {
        let loaded
        try {
            loaded = runner.loadPlanEntries(planPath)
        } catch {
            // A plan file the runner cannot read is a defect that plan's own run reports; it is not
            // an entry of the layer here, and inventing one would make the count disagree with the
            // layer the command goes on to read.
            continue
        }
        const plan = { ...loaded.doc, __planPath: planPath }
        for (const test of loaded.entries) {
            const backends = Array.isArray(test.backends) ? test.backends : null
            if (!backends || backends.length < 2) continue
            if (runner.testTier(plan, test) !== 'fast') continue
            entries += 1
            copies += backends.length
            for (const name of backends) names.add(name)
        }
    }
    return { entries, copies, names: [...names].sort() }
}

/**
 * The back ends the whole-layer reading of a promotion reads, and why.
 *
 * The rule is the merge's rule, read on the promotion's own range: the files between the last
 * promotion (develop's tip) and the tree being promoted. A range that touches one back end's sources
 * is read on every back end, because the back ends are compared against each other and the edit is in
 * the thing they are compared on; a range that touches none is read on the default back end alone.
 * The whole layer is read either way -- the layer is what a promotion is about -- and this decides
 * which copies of its cases it reads.
 *
 * The layer's entries that declare several back ends are counted and reported rather than used to
 * widen the answer: the rule above is what decides, and a count that silently replaced it would be a
 * second rule. Their other copies are named as not read, so a green reading cannot be mistaken for one
 * that read every copy.
 */
export async function layerBackends({ repo, tree, dir, tip, remote, develop }) {
    const selection = backendsToRead({ repo, tree, dir, tip, remote, develop })
    const multi = await multiBackendEntries(tree)
    const why = selection.why ?? (selection.list ? `default (${selection.text})` : 'all (the selection file names no limit)')
    const note = multi.unreadable
        ? `the layer could not be counted (${multi.unreadable}), so how many copies this reading leaves out is unknown`
        : multi.entries === 0
          ? 'no entry of the fast layer declares more than one back end'
          : `${multi.entries} entr${multi.entries === 1 ? 'y' : 'ies'} of the fast layer declare more than one back end ` +
            `(${multi.copies} copies); the reading names ${selection.text}, so the other copies are not read`
    return { ...selection, multi, why, note }
}

function fill(template, values) {
    return template.replace(/\{(\w+)\}/g, (whole, key) => (key in values ? String(values[key]) : whole))
}

// ---------------------------------------------------------------- trees

/**
 * Makes a tree at `sha` through the tree-maker command and throws, naming what it said, when it did
 * not. A tree made by a bare `git worktree add` has no machine-local settings file and no push hooks;
 * the command exists so that "made" and "usable" are one step. Every tree gets the hooks: the layer and
 * the compile push the measured commit to the build host from theirs, and that push is refused without them.
 */
async function makeTree({ config, children, dir, repo, tree, sha, what }) {
    fs.mkdirSync(path.dirname(tree), { recursive: true })
    const run = await children.run(fill(config.treeMaker, { repo, tree, sha }), {
        label: 'tree',
        cwd: repo,
        limitSeconds: config.shortTimeout,
    })
    if (run.error || run.code !== 0 || !fs.existsSync(path.join(tree, '.git'))) {
        const why = run.error ? `could not run: ${run.error.message}` : run.code !== 0 ? `exited ${run.code}` : 'exited 0 but left no tree'
        const said = tailLog(dir, 8).filter((line) => !/\[tree\] /.test(line)).join(' | ')
        throw new Error(`the ${what} tree ${tree} could not be made: the tree-maker ${why}${said ? `: ${said}` : ''}`)
    }
}

/** Whether a profile compile check (`compileCheck`) lets develop move; a job made without one asks for none. */
function compileRefusal(config, compile) {
    if (!config.compile || compile?.exit === 0) return null
    if (!compile) return 'the measured commit was not compile-checked'
    const how = compile.error ? `gave no answer: ${compile.error}` : `exited ${compile.exit ?? `by signal ${compile.signal}`}`
    return `the profile compile check of the measured commit ${how}`
}

/**
 * Compile-checks `tip` in a tree of its own and writes the answer into the job. It never throws: a
 * check that could not be made is an answer too (`error`), and `compileRefusal` reads it.
 */
async function compileCheck({ config, children, dir, repo, tree, tip }) {
    const started = Date.now()
    let answer
    try {
        if (!fs.existsSync(path.join(tree, '.git'))) {
            await makeTree({ config, children, dir, repo, tree, sha: tip, what: 'compile' })
        }
        git(tree, ['checkout', '--quiet', '--detach', '--force', tip])
        git(tree, ['clean', '-fdq'])
        const run = await children.run(fill(config.compile, { tree, sha: tip, repo }), { label: 'compile', cwd: tree, limitSeconds: config.layerTimeout, logName: COMPILE_LOG })
        answer = run.error ? { exit: null, error: run.error.message } : { exit: run.code, ...(run.signal ? { signal: run.signal } : {}) }
    } catch (error) {
        answer = { exit: null, error: error.message }
    }
    // The configuration the check compiled: Release's, with CAMEL_PROFILE_BUILD=1 (CMakeLists.txt);
    // the record says what was built, so a reader does not take it for a measured profile build.
    const compile = { config: 'Release', ...answer, seconds: Math.round((Date.now() - started) / 1000) }
    updateJob(dir, { compile }, { force: true })
    appendLog(dir, `[compile] ${compileRefusal(config, compile) ?? 'the measured commit passes the profile compile check'} (${compile.seconds} s, ${path.join(dir, COMPILE_LOG)})`)
    return compile
}

// ---------------------------------------------------------------- liveness, reaping, cleanup

/** Runs the job's remote cleanup commands in order, each bounded, and logs what each said. */
function cleanupRemote(dir, job) {
    const commands = [job.config?.cleanup ?? []].flat().filter(Boolean)
    const compiled = job.paths.compileTree && fs.existsSync(job.paths.compileTree) ? [job.paths.compileTree] : []
    for (const worktree of [job.paths.tree, ...compiled]) {
        for (const command of commands) {
            const line = fill(command, { worktree })
            appendLog(dir, `[cleanup] ${line}`)
            const run = runLimitedSync(line, { timeoutMs: (job.config?.shortTimeout ?? 600) * 1000, stdio: 'ignore' })
            appendLog(dir, `[cleanup] ${run.timedOut ? `ended after its limit of ${job.config?.shortTimeout ?? 600} s` : `exit ${run.code}`}`)
        }
    }
}

/**
 * Ends everything a job left behind: its processes, its remote run, its lock. Idempotent. The job's
 * phase is set by the caller.
 */
function cleanLeftovers(root, dir, job) {
    const { ended, unknown } = killJobProcesses(job)
    if (ended.length) appendLog(dir, `[cleanup] ended process trees of pid ${ended.join(', ')}`)
    if (unknown.length) {
        appendLog(dir, `[cleanup] NOT ended: pid ${unknown.join(', ')} still run and cannot be told from the recorded process (no usable start time); look at them by hand`)
    }
    cleanupRemote(dir, job)
    releaseLock(path.join(root, 'lock'), job.id)
}

/**
 * Reads a job and, when its worker is dead or wedged without a final phase, marks it dead and cleans
 * up. Returns the job as it stands afterwards.
 */
function reap(root, id) {
    const dir = jobDirOf(root, id)
    const job = readJob(dir)
    if (!job) return null
    const state = liveness(job, Number(job.config?.heartbeatLimit ?? 180))
    if (state.alive) return job
    if (!state.ended) {
        cleanLeftovers(root, dir, job)
        appendLog(dir, `[status] marked dead: ${state.reason}`)
        return markEnded(dir, 'dead', state.reason)
    }
    // A job that ended by itself but whose lock is still there (the worker died between the two).
    if (lockOwner(path.join(root, 'lock'))?.jobId === job.id) releaseLock(path.join(root, 'lock'), job.id)
    return job
}

function holderAlive(root) {
    return (holder) => {
        if (!holder?.jobId) return false
        const job = reap(root, holder.jobId)
        if (job) return !TERMINAL.has(job.phase)
        // No job directory yet: the holder is the `start` that is still setting the job up.
        return mayStillRun(holder)
    }
}

// ---------------------------------------------------------------- start

/**
 * The files whose content decides a promotion's verdict, and why each is on the list. The orchestrating
 * tree (the one this script runs from) judges the reading of the measured commit; when its copy of any of
 * them differs from the measured commit's, the verdict is made by a different tool than the code under
 * measurement: a copy without the absence classification fails a reading the measured commit's own
 * copy would pass.
 *   - scripts/promote.mjs                this script: the comparison, the absence classes, the verdict
 *   - scripts/lib/{job,fetched,list-backends}.mjs, scripts/common.js, test/tools/kill-tree.mjs
 *                                        what promote.mjs imports at run time
 *   - test/tools/run-tests.mjs           lists the cases of a plan tree (--list-cases) and names red statuses
 *   - scripts/test.js                    names the back ends a range needs (--list-backends)
 * Keep this the only place the list is written.
 */
const VERDICT_TOOLS = [
    'scripts/promote.mjs',
    'scripts/lib/job.mjs',
    'scripts/lib/fetched.mjs',
    'scripts/lib/list-backends.mjs',
    'scripts/common.js',
    'test/tools/kill-tree.mjs',
    'test/tools/run-tests.mjs',
    'scripts/test.js',
]

/** The VERDICT_TOOLS whose content in `orchestrator` differs from the one at `sha` in `repo` (line ends ignored). */
function toolsThatDiffer(orchestrator, repo, sha) {
    const norm = (buffer) => buffer.toString('utf8').replaceAll('\r\n', '\n')
    const differ = []
    for (const file of VERDICT_TOOLS) {
        const here = path.join(orchestrator, file)
        const mine = fs.existsSync(here) ? norm(fs.readFileSync(here)) : null
        const run = spawnSync('git', ['-C', repo, 'show', `${sha}:${file}`], { maxBuffer: 64 * 1024 * 1024 })
        const theirs = run.status === 0 ? norm(run.stdout) : null
        if (mine !== theirs) differ.push(file)
    }
    return differ
}

// The id an approval is named by, the same shape the runner takes: `D-`, the four-digit date, `-`, a
// sequence number.
const APPROVED_BY_PATTERN = /^D-\d{4}-\d+$/

/**
 * The layer a promotion reads is the whole fast layer, and that is not a default anybody may widen by
 * accident: the slow and milestone cases are hours of a shared host, and a promotion that read them
 * would take the host away from the lanes for work the owner did not ask for. `--layer` is a command
 * line rather than a tier, so the tier is read out of the command it carries, and a command that names
 * another tier -- `fast,slow`, `slow`, `all` -- is refused unless the owner's dispatch id comes with it.
 * A command that names no tier at all is refused the same way: a plan run with no tier reads the plan
 * file's own default, which is exactly the value nobody here can see.
 */
function tierNamedBy(command) {
    // The runner spells it `--tier`, the gate's wrapper `-Tier`: a command that names one of them
    // names a tier, and reading only the capital was a tier every stub layer read as unnamed.
    const hit = /(?:^|\s)-{1,2}[Tt]ier\s+(\S+)/.exec(command)
    return hit ? hit[1] : null
}

function refuseUnapprovedLayer(flags) {
    const template = flags.layer || DEFAULT_LAYER
    const layer = effectiveLayerOf(flags).command
    // `--layer` is a template, and a template that leaves a switch out does not fail: `camel-remote`
    // falls back to its own default, and the reading then answers a question nobody asked. A
    // promotion's red table is what every lane compares against, and a profile build reports cases
    // differently, so the switches a template leaves out are inherited from the default layer
    // (`layerWithDefaults`) and the ones it writes win -- except a build other than the promotion's
    // own, which is refused here, before any child runs, rather than being measured and discovered
    // afterwards.
    const namedBuild = switchesOf(template).find((sw) => sw.key === 'build')
    if (namedBuild && namedBuild.value !== 'release') {
        fail(
            2,
            `--layer names the '${namedBuild.value || '(no value)'}' build: this template is\n  ${template}\n` +
                'and a promotion reads `-Build release`. Drop the switch (the default layer carries it), ' +
                'or write `-Build release`.',
            { reason: 'layer-names-build', build: namedBuild.value || null },
        )
    }
    const namedConfig = switchesOf(template).find((sw) => sw.key === 'config')
    if (namedConfig && namedConfig.value !== 'Release') {
        fail(
            2,
            `--layer names the '${namedConfig.value || '(no value)'}' configuration: this template is\n  ${template}\n` +
                'and a promotion reads the Release configuration. Drop `-Config` and let the build name the ' +
                'configuration it is about.',
            { reason: 'layer-names-configuration', configuration: namedConfig.value || null },
        )
    }
    const tier = tierNamedBy(layer)
    const approved = flags['approved-by']
    if (approved !== undefined && !APPROVED_BY_PATTERN.test(String(approved))) {
        fail(2, `--approved-by needs a dispatch id such as D-1202-340, got '${approved}'`)
    }
    if (approved !== undefined && tier === 'fast') {
        say(`promote: approval id ${approved} not used: the whole fast layer needs no approval`)
        return
    }
    if (approved !== undefined) return
    if (tier === 'fast') return
    fail(
        2,
        `晋级只读整树快层：这一趟的 --layer 读的是 ${tier ?? '计划自己声明的层'}，需要负责人批准：--approved-by 只填转达负责人这一次批准的那条派工号；没有负责人的批准，决策者或协调者自己的派工号不能顶`,
    )
}

async function doStart(flags) {
    refuseUnapprovedLayer(flags)
    // The run's own head: a promotion's reading is compared with the previous promotion's by what was
    // run, so the template as given and the command that will actually run are both said before any
    // child starts. A template that writes only part of the switches is completed from the default
    // layer, and the completion is named -- a reading whose build came from a default nobody wrote
    // down is how two tables on one tip ended up answering two builds.
    const effectiveLayer = effectiveLayerOf(flags)
    if (flags.layer) say(`promote: layer template: ${flags.layer}`)
    say(`promote: effective layer: ${effectiveLayer.command}`)
    if (effectiveLayer.inherited.length > 0) {
        say(
            `promote: switches the template left out, taken from the default layer: ` +
                effectiveLayer.inherited.map((sw) => sw.text).join(' '),
        )
    }
    const repo = path.resolve(flags.repo || SCRIPT_REPO)
    const root = stateRootOf(flags, repo)
    const remote = flags.remote || 'origin'
    const develop = flags.develop || 'develop'

    let tip = null
    const refs = flags.tip ? [flags.tip] : [`${remote}/integration`, 'integration']
    for (const ref of refs) {
        tip = git(repo, ['rev-parse', '--verify', `${ref}^{commit}`], { allowFailure: true })
        if (tip) break
    }
    if (!tip) fail(2, `the tip ${refs.join(' / ')} does not resolve to a commit in ${repo}`)

    // A promotion of the commit develop already names measures nothing new, and would take a number
    // and leave a record for a publish that moves nothing.
    const developAt = git(repo, ['rev-parse', '--verify', '--quiet', `${remote}/${develop}^{commit}`], { allowFailure: true })
    if (flags.publish === true && developAt === tip) {
        fail(2, `${remote}/${develop} is already at ${tip.slice(0, 12)}; there is nothing to promote`)
    }
    // A publish is a fast-forward of develop to the tip. When develop is not an ancestor of the tip
    // the publish cannot happen, and finding that out after the layer ran left records of a
    // promotion that was never published, which the next comparison would take as its baseline.
    if (flags.publish === true && developAt && git(repo, ['merge-base', '--is-ancestor', developAt, tip], { allowFailure: true }) === null) {
        fail(2, `${remote}/${develop} (${developAt.slice(0, 12)}) is not an ancestor of ${tip.slice(0, 12)}, so a publish would not be a fast-forward; merge ${develop} into the integration branch first`)
    }

    // A publish needs the publish tree, and that need is known before the layer runs. Asking here
    // costs a second; not asking costs a whole measured layer and a promotion that cannot be
    // published. The tree is resolved the way `publish` resolves it, by the same function.
    if (flags.publish === true) {
        const why = publishTreeRefusal(publishTreeOf({ publishWorktree: flags['publish-worktree'] || null }, repo, path.join(root, 'job')))
        if (why) fail(2, `${why}; nothing was measured`)
    }

    // The tool that judges must be the one the measured commit carries.
    const differ = toolsThatDiffer(SCRIPT_REPO, repo, tip)
    if (differ.length > 0) {
        fail(2, `the orchestrating tree (${SCRIPT_REPO}) is not at the measured commit ${tip.slice(0, 12)} for the files that decide the verdict; these differ: ${differ.join(', ')}. Move the orchestrating tree to the measured commit first, or start from a checkout of the measured commit.`, {
            reason: 'verdict-tools-differ',
            files: differ,
            measured: tip,
        })
    }

    // A card row that names the wrong plan answers for nothing, and the red it was written for refuses
    // the promotion once the whole layer has been read. The plans of the measured commit say it now.
    const cards = cardTableOn((args) => git(repo, args, { allowFailure: true }), tip, flags.reports || 'internal/reports')
    if (cards.status === 'ok' && cards.rows.length > 0) {
        const { isBackEndName } = await import('../test/tools/run-tests.mjs')
        const found = git(repo, ['grep', '-E', '^(id|name) *= *[\'"]', tip, '--', '*.plan.toml'], { allowFailure: true })
        const wrong = misplacedCards(cards.rows, found, isBackEndName)
        if (wrong.length > 0) {
            fail(2, `${cards.file}: ${wrong.map((row) => `${row.item} names ${row.plan} ${row.entry}, which is in plan ${row.plans.join(' or ')}`).join('; ')}; nothing was measured`)
        }
    }

    const stamp = new Date().toISOString().replace(/[-:]/g, '').replace(/\..*/, '').replace('T', '-')
    const id = `${stamp}-${tip.slice(0, 8)}`
    const mine = { jobId: id, pid: process.pid, start: startTimeOf(process.pid) }
    const lockDir = path.join(root, 'lock')
    const got = acquireLock(lockDir, mine, holderAlive(root))
    if (!got.ok) {
        const holder = got.holder?.jobId
        fail(3, `a promotion is running (${holder ?? 'its lock is being taken'}): node scripts/promote.mjs status ${holder ?? ''}`.trim())
    }

    const dir = jobDirOf(root, id)
    try {
        const config = {
            repo,
            remote,
            develop,
            publish: flags.publish === true,
            layer: effectiveLayer.command,
            layerTimeout: Number(flags['layer-timeout'] || 7200),
            shortTimeout: Number(flags['short-timeout'] || 600),
            listCasesCommand: flags['list-cases-command'] || null,
        // A named re-read of the cases the last two promotions excused as "not comparable", run as
        // its own command over `{worktree}`, `{backends}`, `{jobs}` and `{entries}`. Without it a
        // twice-excused case is still disclosed (record section and sentence), just not re-read.
        reread: flags['reread-command'] || null,
        // The timed-out cases, re-run one at a time in the promotion's own tree: a command over
        // `{worktree}`, `{jobs}` (always 1 here), `{entries}` (one case) and the same values the
        // layer command gets. Without it a timeout is judged by its CPU share alone and the record
        // says no re-run was made -- the promotion does not know how to start a case by itself.
        rerunAlone: flags['rerun-alone-command'] || null,
            compile: flags['compile-command'] || DEFAULT_COMPILE,
            cleanup: flags.cleanup === undefined ? DEFAULT_CLEANUP : flags.cleanup,
            publishCommand: flags['publish-command'] || DEFAULT_PUBLISH,
            // The independent whole-tree daily reading, started only after a successful publish; `--daily-all-command ''` turns it off.
            dailyAllCommand: flags['daily-all-command'] === undefined ? DEFAULT_DAILY_ALL : flags['daily-all-command'],
            publishWorktree: flags['publish-worktree'] || null,
            treeMaker: flags['tree-maker'] || DEFAULT_TREE_MAKER,
            reports: flags.reports || 'internal/reports',
            reportsRef: flags['reports-ref'] || null,
            jobs: Number(flags.jobs || 16),
            heartbeatLimit: Number(flags['heartbeat-limit'] || 180),
            heartbeatInterval: Number(flags['heartbeat-interval'] || 20),
            fetch: flags['no-fetch'] !== true,
            // A sentence the record carries instead of the reading's counts: the run measured, and the
            // owner has not read it, so the record says that rather than four numbers nobody checked.
            unread: typeof flags.unread === 'string' ? flags.unread : null,
        }
        if (typeof config.unread === 'string' && config.unread.trim() && config.publish) {
            // A publish is made from a reading somebody read: it fast-forwards `develop` on the strength
            // of the counts. An unread record says the counts were not read, so it cannot carry that.
            fail(2, '--unread and --publish: an unread record is written to be pushed by hand, not published from a reading')
        }
        createJob(root, id, {
            kind: 'promotion',
            tip,
            tipRef: flags.tip || null,
            phase: 'queued',
            worker: null,
            children: [],
            config,
            paths: { root, dir, tree: path.join(root, 'tree'), compileTree: path.join(root, 'tree-debug-info'), dailyTree: path.join(root, 'tree-daily') },
        })
        const pid = startDetached([SCRIPT, 'run', '--job', id, '--state-dir', path.dirname(root)], {
            logFile: path.join(dir, 'worker.log'),
            cwd: repo,
        })
        // Written at once and without a start time: the worker records its own, and anything the
        // starter wrote after the worker began its phases would overwrite them.
        const worker = { pid, start: null }
        updateJob(dir, { worker })
        reassignLock(lockDir, { jobId: id, ...worker })
    } catch (error) {
        releaseLock(lockDir, id)
        fail(2, `could not start: ${error.message}`)
    }
    say(`promotion job ${id} started on ${tip.slice(0, 12)}${flags.publish ? ' (will publish develop)' : ''}`)
    say(`poll:   node scripts/promote.mjs status ${id}`)
    say(`cancel: node scripts/promote.mjs cancel ${id}`)
    say(`log:    ${path.join(dir, 'worker.log')}`)
}

// ---------------------------------------------------------------- status and cancel

function pickJob(root, wanted) {
    const ids = listJobs(root)
    const id = wanted || ids[ids.length - 1]
    if (!id || !readJob(jobDirOf(root, id))) fail(2, wanted ? `no job '${wanted}' under ${root}` : `no promotion job under ${root}`)
    return id
}

function elapsedOf(job) {
    const end = TERMINAL.has(job.phase) ? Date.parse(job.endedAt || job.updatedAt) : Date.now()
    const seconds = Math.max(0, Math.round((end - Date.parse(job.startedAt)) / 1000))
    return `${Math.floor(seconds / 60)}m${String(seconds % 60).padStart(2, '0')}s`
}

function doStatus(flags, positional) {
    const repo = path.resolve(flags.repo || SCRIPT_REPO)
    const root = stateRootOf(flags, repo)
    const id = pickJob(root, positional[0])
    const job = reap(root, id)
    const dir = jobDirOf(root, id)
    if (flags.json) {
        say(JSON.stringify(job, null, 2))
        return
    }
    say(`job ${job.id}  tip ${job.tip.slice(0, 12)}  phase ${job.phase}  elapsed ${elapsedOf(job)}`)
    if (job.phase === 'dead') say(`dead: ${job.endedBecause}`)
    if (job.phase === 'cancelled') say(`cancelled: ${job.endedBecause}`)
    if (job.phase === 'failed') say(`failed${job.failedPhase ? ` in ${job.failedPhase}` : ''}: ${job.error}`)
    if (job.publishError) say(`measured and judged; publish failed at ${job.publishError.at}: ${job.publishError.message} (node scripts/promote.mjs publish --job ${job.id})`)
    if (job.verdict) {
        say(`verdict: ${job.verdict}`)
        if (job.promotion) say(`promotion ${job.promotion}, compared with ${job.comparedWith}`)
        // Beside the verdict, because the verdict is about a reading and this says what the reading
        // read: "no new red" from a whole layer on every back end and "no new red" from fvm alone are
        // the same words for different answers.
        if (job.backends) {
            const names = job.backends.names ? ` (${job.backends.names.join(',')})` : ''
            say(`backends: ${job.backends.read} -- ${job.backends.why}${names ? `; back ends:${names}` : ''}`)
            if (job.backends.note) say(`  ${job.backends.note}`)
        }
        if (job.compile) say(`profile compile check: exit ${job.compile.exit ?? 'none'}${job.compile.error ? ` (${job.compile.error})` : ''}, ${job.compile.seconds} s`)
        for (const red of job.newReds || []) say(`  new red: ${red}`)
        for (const crash of job.newCrashes || []) say(`  new crash: ${crash}`)
        if ((job.turnedRedWithCard || []).length) {
            say(`${job.turnedRedWithCard.length} red(s) turned red this reading under an existing card: ${job.turnedRedWithCard.map((row) => `${row.case} (${row.card})`).join(", ")}`)
        }
        if ((job.newReds || []).length || (job.newCrashes || []).length) {
            say('merges in range (bisect these):')
            for (const merge of job.mergesInRange || []) say(`  ${merge}`)
        }
        if (job.files) for (const file of job.files) say(`  wrote ${file}`)
        if (job.published) say(`published ${job.published.sha.slice(0, 12)} to ${job.config.remote}/${job.config.develop}`)
    }
    for (const line of tailLog(dir, Number(flags.lines || 8))) say(`  | ${line}`)
}

function doCancel(flags, positional) {
    const repo = path.resolve(flags.repo || SCRIPT_REPO)
    const root = stateRootOf(flags, repo)
    const id = pickJob(root, positional[0])
    const dir = jobDirOf(root, id)
    const job = readJob(dir)
    if (TERMINAL.has(job.phase)) {
        say(`job ${id} already ended (${job.phase}); nothing to cancel`)
        releaseLock(path.join(root, 'lock'), id)
        return
    }
    // Mark first: the worker's own exit handler must not write over it, and a heartbeat that lands
    // while the trees are being ended must not look like life.
    markEnded(dir, 'cancelled', 'cancelled by the caller')
    cleanLeftovers(root, dir, job)
    say(`job ${id} cancelled; its processes (${[job.worker, ...(job.children || [])].filter(Boolean).map((p) => p.pid).join(', ')}) were ended and the lock released`)
}

// ---------------------------------------------------------------- the worker

const KEY = (plan, test) => `${plan}\t${test}`

/**
 * Where an entry that moved went, `old full name -> new full name`, from the tree's own
 * `test/selection/moved-entries.json` (empty when the tree keeps none). A `split` entry stays under
 * its old name too, so it is never absent and its mapping is harmless.
 */
function movedEntries(tree) {
    const file = path.join(tree, 'test', 'selection', 'moved-entries.json')
    const moved = new Map()
    if (!fs.existsSync(file)) return moved
    const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    for (const entry of doc.entries || []) if (entry.old && entry.new) moved.set(entry.old, entry.new)
    return moved
}

/**
 * The names the tree's own `test/selection/moved-entries.json` declares removed, `old full name ->
 * why`. One declaration, one reading: the table already says an entry left and why, so a promotion
 * that reads the `new` half of it (a rename) has no reason to make the operator repeat the `removed`
 * half on the command line. A row with both a `new` name and `removed` is a contradiction the table's
 * own check refuses; here it is read as a move, because a successor is the stronger statement.
 */
function removedEntries(tree) {
    const file = path.join(tree, 'test', 'selection', 'moved-entries.json')
    const removed = new Map()
    if (!fs.existsSync(file)) return removed
    const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    for (const entry of doc.entries || []) {
        if (entry.old && entry.removed === true && !entry.new) removed.set(entry.old, String(entry.why || '').trim())
    }
    return removed
}

/**
 * Every case the plan tree of `tree` holds, whatever tier or kind it is filed under, as the plan
 * runner lists them (`--list-cases`: its own plan loading, sweeps and tier filter, so there is no
 * second reading of the tree here). The default asks for `--tier all` over the whole tree and over
 * the perf and stress directories the whole tree leaves out. Returns `Map<full name, tier>`.
 */
function listPlanTree(config, tree, values) {
    let command = config.listCasesCommand
    if (!command) {
        const plans = 'test/plans'
        const targets = [plans, ...['perf', 'stress'].map((kind) => `${plans}/${kind}`).filter((dir) => fs.existsSync(path.join(tree, dir)))]
        command = `node test/tools/run-tests.mjs ${targets.join(' ')} --tier all --list-cases`
    }
    const [program, ...args] = splitCommand(fill(command, values))
    const ran = spawnSync(program, args, { cwd: tree, encoding: 'utf8', timeout: config.shortTimeout * 1000, maxBuffer: 1 << 28, windowsHide: true })
    if (ran.error || ran.status !== 0) {
        const said = (ran.stderr || '').trim().split('\n').slice(-2).join(' ')
        throw new Error(`the plan tree could not be listed (${ran.error ? ran.error.message : `exit ${ran.status}`}): ${said}`)
    }
    const cases = new Map()
    for (const line of ran.stdout.split(/\r?\n/)) {
        if (!line.startsWith('{')) continue
        const row = JSON.parse(line)
        if (row.name) cases.set(row.name, row.tier ?? '')
    }
    if (cases.size === 0) throw new Error('the plan tree listing held no case')
    return cases
}

/**
 * The plan files the whole fast layer is read from, as the list, the count and a content digest.
 *
 * A promotion reads the whole layer, not the plans a change selected: the merge gate is the place that
 * narrows a reading to the plans a batch touched, and a promotion that inherited a selection would call
 * every case the selection left out absent (or compare a partial reading against a whole one). The list
 * is read through the runner's own loading and tier filter (`loadPlans`), the same functions the layer
 * run uses, so the count here and the `[tier] fast: N plan file(s)` the run prints are two readings of
 * one rule rather than two rules; the job records whether they agreed (`count_matches_run`).
 *
 * The digest covers the list *and* each plan file's bytes, so a change inside a plan that leaves the
 * list the same still changes the hash: a job that says "the same 456 plans" about a tree whose plans
 * were edited would otherwise be right about the names and wrong about the reading.
 */
export async function layerPlans(tree) {
    const root = path.join(tree, 'test', 'plans')
    const list = []
    // A tree this script can measure without a plan tree is the fixture kind (the self-test's stub
    // repository): there is no layer to name, and saying `0 plan file(s)` with the reason is a fact,
    // while refusing here would make every stub promotion fail for a property of the stub.
    if (fs.existsSync(root)) {
        // The tree's own runner, not this worker's: a target that *is* the plans root is filtered of the
        // directories the whole tree leaves out (perf, stress), and `plansOfTarget` decides that by
        // comparing the target with *its own* module's plans root. Imported from this worker, the root is
        // this checkout's, so a target in the measuring tree never looked like the layer's root and the
        // list came back one plan longer than the run's own count (a perf plan the layer leaves out). The
        // runner in the measuring tree is the one the layer ran, so its rule is the run's rule.
        const runner = await import(pathToFileURL(path.join(tree, 'test', 'tools', 'run-tests.mjs')).href)
        const selected = runner.loadPlans([root], 'fast')
        for (const plan of selected.plans) list.push(path.relative(tree, plan.__planPath).split(path.sep).join('/'))
        list.sort()
    }
    const digest = crypto.createHash('sha256')
    for (const rel of list) {
        const content = crypto.createHash('sha256').update(fs.readFileSync(path.join(tree, rel))).digest('hex')
        digest.update(`${rel}\t${content}\n`)
    }
    return {
        scope: 'test/plans (the whole plan tree), tier fast',
        list,
        count: list.length,
        hash: digest.digest('hex'),
        ...(fs.existsSync(root) ? {} : { note: 'the tree has no test/plans, so there is no layer to name' }),
    }
}

/**
 * The plan count a layer run itself printed, from the worker's log (`[tier] fast: N plan file(s)`), so the
 * job can say whether reading the layer and reading the plan list agreed. Null when no layer run happened
 * (a promotion that reused the merge seat's reading) or when the line is not there: "not compared" is a
 * fact to record, not a pass.
 */
function layerRunPlanCount(dir) {
    const logPath = path.join(dir, 'worker.log')
    if (!fs.existsSync(logPath)) return null
    const text = fs.readFileSync(logPath, 'utf8')
    const found = [...text.matchAll(/\[tier\] fast: (\d+) plan file\(s\)/g)]
    return found.length ? Number(found[found.length - 1][1]) : null
}

/**
 * Writes one step's record into `job.json` under its own name. `updateJob` merges at the top level, so a
 * step that passed `{ steps: { measure: … } }` would replace the whole `steps` object and drop the other
 * step's record; this keeps the others and only rewrites its own, which is what "each step writes its own
 * record, the plan step and the report step do not write over each other" means in practice.
 */
function recordStep(dir, name, patch) {
    const job = readJob(dir)
    const steps = { ...((job && job.steps) || {}) }
    steps[name] = { ...((steps[name] || {})), ...patch, recordedAt: new Date().toISOString() }
    updateJob(dir, { steps })
}

function parseRedTable(text) {
    // A row whose class is `gpu` is a case of the gpu observation, not of the layer this comparison
    // reads: the observation is judged by the run's own gate and its exceptions file, so its rows are
    // neither known reds here nor names this reading can be said to have lost. A table written before
    // this rule existed holds them, and they are skipped rather than read as layer reds.
    const names = new Set()
    for (const raw of text.split(/\r?\n/)) {
        const line = raw.trimEnd()
        if (!line || line.startsWith('#')) continue
        const cells = line.split('\t')
        if (cells.length < 2) continue
        if (cells[2] === 'gpu') continue
        names.add(KEY(cells[0], cells[1]))
    }
    return names
}

/**
 * The names a red table holds under the class `signal` (a signal ended the case). A crash that is
 * already in the previous table is a known crash; one that is not, whatever else that table said
 * about the name, is a new one.
 */
function parseSignalReds(text) {
    const names = new Set()
    for (const raw of text.split(/\r?\n/)) {
        const line = raw.trimEnd()
        if (!line || line.startsWith('#')) continue
        const cells = line.split('\t')
        if (cells.length >= 3 && cells[2] === 'signal') names.add(KEY(cells[0], cells[1]))
    }
    return names
}

/**
 * The share of its own wall a timed-out case must have spent on CPU to be read as slowed rather than
 * hung. A case making no progress spends its wall waiting on something that is not the host's width
 * -- a lock, a peer, a poll -- and one the host slowed down spends it computing. A quarter of the
 * wall is the line between those two readings; the record carries the figure, the line and the
 * case's own numbers side by side, so a reader who disagrees with the line can see which cases it
 * moved and argue with the number rather than with a sentence.
 */
const HUNG_CPU_SHARE = 0.25

/**
 * How many times the wall of its last passing run a timed-out case may spend on CPU before it is
 * read as doing more work rather than as slowed. A busy host stretches a case's wall, not the CPU
 * the case needs, and the wall of the run that passed is what that run's CPU fitted in; a loop that
 * does not end spends CPU for as long as the bound lets it. The room left covers a back end that
 * computes on several threads and a core shared with another case.
 */
const RUNAWAY_CPU_TIMES = 3

/**
 * The signal that ended a red case, where one did: the row's own name for it, or `null` for a case
 * that ran and was judged. A case the runner's bound killed is a timeout first -- the bound, not the
 * signal, is what a reader needs to know -- so it is read as a timeout here and not as a crash; the
 * runner already re-ran it once at twice its limit.
 */
function deathOf(row) {
    if (!row || row.status !== 'fail') return null
    if (row.timed_out === true) return null
    return typeof row.signal === 'string' && row.signal ? row.signal : null
}

/**
 * The red table: a denominator line, a column line, then one line per red case,
 * `plan<TAB>test<TAB>class<TAB>evidence`. The denominator says how many cases failed in the layer,
 * how many of those a known-failure mark took in, and how many the table keeps.
 * Readers take the first two cells of a line and skip the lines that start with `#`.
 */
function redTableText(rows, red, hostFate = {}, unjudgeable = [], unread = []) {
    const count = (status) => rows.filter((row) => row.status === status).length
    const known = count('xfail')
    const passedAlone = hostFate.passed || []
    const byWindow = hostFate.load_induced || []
    const unmeasured = hostFate.unmeasured || []
    const taken = passedAlone.length + byWindow.length + unmeasured.length
    const byKey = new Map(rows.map((row) => [KEY(row.plan, row.test), row]))
    // A third state is not a fixed case: the baseline's reds this reading read as not comparable keep
    // their row, under the class the runner already prints for that verdict, so a red cannot leave the
    // table by becoming a reading nobody can judge. Nothing here decides anything -- the verdict is the
    // runner's, and this row is its name on the record.
    const third = [...new Set(unjudgeable)].filter((key) => !red.has(key)).sort()
    // A baseline red this reading did not read at all (a back end it was not asked for) is not fixed
    // either: it keeps its row, so the next promotion still holds it as a red of the baseline and
    // does not count it as new when a reading finds it red again.
    const carried = [...new Set(unread)].filter((key) => !red.has(key) && !third.includes(key)).sort()
    const lines = [
        ...[...red].sort().map((key) => {
            const { cls, evidence } = redClass(byKey.get(key))
            return { key, cls, evidence }
        }),
        ...third.map((key) => ({
            key,
            cls: 'notcomparable',
            evidence: 'the baseline held this as a red; this reading read it as not comparable, so it is neither confirmed nor refuted here',
        })),
        ...carried.map((key) => ({
            key,
            cls: 'unread',
            evidence: 'the baseline held this as a red; this reading did not read it, so it stays a red until a reading finds it green',
        })),
    ]
        .sort((a, b) => (a.key < b.key ? -1 : a.key > b.key ? 1 : 0))
        .map((one) => `${one.key}\t${one.cls}\t${one.evidence}`)
    const left = red.size + third.length + carried.length
    const notes = [
        third.length === 0 ? null : `${third.length} read as not comparable`,
        carried.length === 0 ? null : `${carried.length} not read here and carried from the baseline`,
    ].filter(Boolean)
    const leftSentence = notes.length === 0 ? `${left} left in this table` : `${left} left in this table, ${notes.join(', ')}`
    // The denominator says what happened to every case that failed, including the ones this table
    // does not hold: the host ended them and the record says which passed once they were alone and
    // which could not be read at all. A denominator that counted only this table would report a
    // reading smaller than the one the layer printed, and the difference would be exactly the cases
    // nobody can answer for.
    const header = [
        taken === 0
            ? `# ${red.size + known} failed in this layer; ${known} taken in as known; ${leftSentence}`
            : `# ${red.size + known + taken} failed in this layer; ${known} taken in as known; ` +
              `${taken} ended by the host and not reds here (${passedAlone.length} passed once alone, ` +
              `${byWindow.length} read as the window's, ${unmeasured.length} unmeasured); ` +
              leftSentence,
        '# plan\ttest\tclass\tevidence',
    ]
    return [...header, ...lines].join('\n') + '\n'
}

/** The name the per-case times of one promotion take, wherever they are read from. */
const DURATIONS_NAME = /-durations\.tsv$/

/**
 * The record branch of promotion `n` as a ref this repository can read, or null when it has none it
 * can find. The branch is `record/promotion-<n>-<tip>`: the local refs answer it when the publish ran
 * here, and otherwise `ls-remote` names it and one fetch brings it. `tip`, when the record names one,
 * decides between two branches of the same number -- a tip promoted twice has a branch per publish,
 * and only the one carrying this comparison's measured commit is the table to read.
 */
function recordBranchOf(repo, remote, n, tip) {
    const prefix = `record/promotion-${n}-`
    const wanted = tip ? `${prefix}${tip.slice(0, 12)}` : null
    const pick = (names) => (wanted ? names.find((name) => name.endsWith(wanted)) : null) || names.sort().at(-1) || null
    const local = (git(repo, ['for-each-ref', '--format=%(refname:short)', `refs/remotes/${remote}/${prefix}*`, `refs/heads/${prefix}*`], { allowFailure: true }) || '')
        .split('\n')
        .map((line) => line.trim())
        .filter(Boolean)
    if (local.length > 0) return pick(local)
    if (!remote) return null
    const listed = git(repo, ['ls-remote', '--heads', remote, `refs/heads/${prefix}*`], { allowFailure: true }) || ''
    const named = listed
        .split('\n')
        .map((line) => line.split(/\s+/)[1])
        .filter(Boolean)
    if (named.length === 0) return null
    const full = pick(named)
    const short = full.slice('refs/heads/'.length)
    const fetched = git(repo, ['fetch', '--quiet', remote, `${full}:refs/remotes/${remote}/${short}`], { allowFailure: true })
    return fetched === null ? null : `${remote}/${short}`
}

/** The path of promotion `n`'s per-case times on `branch`, or null when that branch has none. */
function durationsOn(ref, reports) {
    const listing = git(ref.repo, ['ls-tree', '-r', '--name-only', ref.branch, '--', reports], { allowFailure: true }) || ''
    return (
        listing
            .split('\n')
            .map((line) => line.trim())
            .filter((file) => DURATIONS_NAME.test(path.posix.basename(file)))
            .sort()
            .at(-1) || null
    )
}

/**
 * The back ends a record's `backends.read` names: `null` for every back end (`all`), the list for a
 * comma-joined answer, `undefined` when the record says nothing about it (a promotion recorded before
 * the reading named its back ends, which is compared as it always was).
 */
function backendsOfRecord(record) {
    const text = record?.backends?.read
    if (typeof text !== 'string' || !text.trim()) return undefined
    if (text.trim() === 'all') return null
    return text.split(',').map((name) => name.trim()).filter(Boolean)
}

/**
 * Whether a promotion that read `had` holds every case a reading of `wanted` holds. Both are a list
 * of back ends or `null` for all of them; `had` of `undefined` is unknown and is taken to cover.
 */
function backendsCover(had, wanted) {
    if (had === undefined || had === null) return true
    if (wanted === null) return false
    return wanted.every((name) => had.includes(name))
}

/**
 * The previous promotion, read from `ref`: its number, red table and (when it has one) record. Its
 * per-case times are a reading and are kept on that promotion's record branch, so they are read from
 * there when `ref` does not hold them; a branch that cannot be found is said once through `log` and
 * the comparison is made without them (`cases: null` -- not judged, not "no case went missing").
 *
 * `reading` is the back ends this reading reads (a list, or `null` for all of them). The promotion
 * compared against is the newest one whose record read at least those back ends: a promotion that read
 * fvm alone holds no row of nvm, jit or prl, and every red this reading finds there would be called
 * new. When no promotion read that much, the newest is used and `baselineNote` says which back ends
 * it lacks, so the reds there are counted as new on purpose and in the open. `latest` is the number of
 * the newest table whichever was chosen.
 */
function previousPromotion(repo, ref, reports, { remote = null, log = () => {}, reading = undefined } = {}) {
    const listing = git(repo, ['ls-tree', '-r', '--name-only', ref, '--', reports], { allowFailure: true })
    if (listing === null) throw new Error(`the tree ${ref} could not be listed`)
    const tables = new Map()
    const records = new Map()
    const durationFiles = new Map()
    for (const file of listing.split('\n').map((l) => l.trim()).filter(Boolean)) {
        const base = path.posix.basename(file)
        const d = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)-durations\.tsv$/.exec(base)
        if (d) durationFiles.set(Number(d[1]), file)
        let m = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)-reds\.tsv$/.exec(base)
        if (m) tables.set(Number(m[1]), { file, base })
        m = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)\.record\.json$/.exec(base)
        if (m) records.set(Number(m[1]), { file, base })
    }
    const highest = (map) => (map.size ? Math.max(...map.keys()) : 0)
    // The numbering counts every table, published or not: a refused promotion's number is taken.
    const numbered = highest(tables)
    // A baseline is what develop holds, so a promotion that did not publish is not one: its record
    // names no develop it pushed. The same rule as `newestPromotionTable` (scripts/lib/known-reds.mjs),
    // so a lane's reading and a promotion compare with the same table. A table with no record beside
    // it is judged by the check below, as before.
    for (const k of [...tables.keys()]) {
        if (!records.has(k)) continue
        let doc = null
        try {
            doc = JSON.parse(git(repo, ['show', `${ref}:${records.get(k).file}`]))
        } catch {
            doc = null
        }
        if (doc && !(typeof doc.pushed_develop_sha === 'string' && doc.pushed_develop_sha)) {
            log(`[baseline] promotion ${k} is not a baseline: its record names no develop it pushed (it did not publish)`)
            tables.delete(k)
            records.delete(k)
        }
    }
    const n = highest(tables)
    const recorded = highest(records)
    if (recorded > n) {
        // The comparison has to be with the promotion immediately before this one: a table of an
        // earlier promotion would call every red of the one in between "new" or hide it.
        throw new Error(
            `promotion ${recorded} has a record but no red table, so the immediately previous promotion cannot be compared against; ` +
                `write its table first (the newest table is promotion ${n})`,
        )
    }
    if (n === 0) return { n: 0, latest: 0, numbered, names: new Set(), signals: new Set(), table: null, tip: null, cases: null, baselineNote: null }
    const readRecord = (k) => {
        if (!records.has(k)) return null
        try {
            return JSON.parse(git(repo, ['show', `${ref}:${records.get(k).file}`]))
        } catch {
            return null
        }
    }
    const latest = n
    let chosen = n
    let baselineNote = null
    if (reading !== undefined) {
        const newestFirst = [...tables.keys()].sort((a, b) => b - a)
        const covering = newestFirst.find((k) => backendsCover(backendsOfRecord(readRecord(k)), reading))
        const sayBackends = (list) => (list === null ? 'all' : list.join(','))
        if (covering !== undefined) {
            chosen = covering
            if (covering !== latest) {
                const skipped = newestFirst.filter((k) => k > covering).map((k) => `promotion ${k} read ${sayBackends(backendsOfRecord(readRecord(k)))}`)
                baselineNote = `baseline is promotion ${covering}: ${skipped.join('; ')}, which does not cover this reading's back ends (${sayBackends(reading)})`
            }
        } else {
            const had = backendsOfRecord(readRecord(latest))
            const lacking = reading === null ? 'every back end it did not read' : reading.filter((name) => !(had ?? []).includes(name)).join(',')
            baselineNote = `baseline only read ${sayBackends(had)}, which does not cover ${lacking}; reds on ${lacking} count as new`
        }
        if (baselineNote) log(`[baseline] ${baselineNote}`)
    }
    const baseline = chosen
    const table = tables.get(baseline)
    const tableText = git(repo, ['show', `${ref}:${table.file}`])
    const names = parseRedTable(tableText)
    const signals = parseSignalReds(tableText)
    let tip = null
    // The whole record of that promotion, when there is one: the tip, the tier, and the cases it measured.
    let recordDoc = null
    // Records written before the tier was read from the summary all measured the fast layer.
    let tier = 'fast'
    {
        const record = readRecord(baseline)
        if (record) {
            recordDoc = record
            tip = record.tip || null
            if (typeof record.tier === 'string' && record.tier) tier = record.tier
        }
    }
    // Every case that promotion measured, with its plan id: what this reading has to still hold.
    let cases = null
    const inRef = durationFiles.get(baseline) || null
    if (inRef) {
        cases = parseRedTable(git(repo, ['show', `${ref}:${inRef}`]))
    } else {
        const branch = recordBranchOf(repo, remote, baseline, tip)
        const file = branch ? durationsOn({ repo, branch }, reports) : null
        if (file) {
            cases = parseRedTable(git(repo, ['show', `${branch}:${file}`]))
        } else {
            log(
                `[durations] promotion ${baseline}'s per-case times are not in ${ref}` +
                    `${branch ? ` nor on its record branch ${branch}` : ' and it has no record branch that could be found'}: ` +
                    'the cases it measured are not compared (nothing is called new or vanished for want of them)',
            )
        }
    }
    return { n: baseline, latest, numbered, baselineNote, names, signals, table: table.base, tip, cases, tier, record: recordDoc }
}

function readSummary(file) {
    let doc
    try {
        doc = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch (error) {
        throw new Error(`the layer left no readable summary.json at ${file}: ${error.message}`)
    }
    if (!Array.isArray(doc.test_timings) || doc.test_timings.length === 0) {
        throw new Error(`${file} holds no test_timings rows, so nothing was measured`)
    }
    // The layer the runner was asked for, as it wrote it: the record names what was measured, not
    // what this tool's default command asks for, since --layer may ask for another tier.
    const summary = doc.summary && typeof doc.summary === 'object' ? doc.summary : {}
    return {
        rows: doc.test_timings,
        tier: typeof doc.tier === 'string' && doc.tier ? doc.tier : null,
        // The build the runner actually measured with, as it wrote it (`release`, or the profile name
        // it fell back to). A promotion takes release readings only: another configuration answers
        // for cases this table does not hold.
        build: typeof doc.build === 'string' && doc.build ? doc.build : null,
        // What the run counted, and the window it was taken in. A re-run of one case is recorded
        // with that run's `total` and the sentence of its `load` block, so "it passed once it was
        // alone" is read beside the window it was alone under, not as a sentence of ours.
        total: typeof summary.total === 'number' ? summary.total : doc.test_timings.length,
        load: doc.load && typeof doc.load === 'object' ? doc.load : null,
        gpu: gpuReadingOf(doc),
    }
}

/**
 * What the run's gpu observation read. The layer run does not fail for a gpu red and the layer's red
 * table does not hold one, so this is the place a gpu red is said at all: the record lists them and
 * names the ones the last promotion that read the gpu plans did not have. It does not decide the
 * verdict. Null when the run says nothing about the gpu plans.
 */
function gpuReadingOf(doc) {
    const row = (Array.isArray(doc.checks) ? doc.checks : []).find((one) => one?.plan === 'gpu')
    const named = Array.isArray(doc.reading_record?.reds) ? doc.reading_record.reds.filter((one) => one?.plan === 'gpu').map((one) => one.test) : []
    const reds = [...new Set(named)].sort()
    if (!row && reds.length === 0) return null
    const lines = (Array.isArray(row?.excerpt) ? row.excerpt : []).map(String)
    const notRun = lines.filter((line) => line.startsWith('not run, the machine refused'))
    const counts = /^total=(\d+) .*\bskip=(\d+)\b/.exec(lines.find((line) => line.startsWith('total=')) ?? '')
    const counted = lines.some((line) => line.startsWith('total='))
    // A skipped row with no counts is a sweep that did not happen, not one that found nothing.
    if (reds.length === 0 && row.status === 'skipped' && !counted) return { read: false, why: lines[0] || 'the row gives no reason' }
    const skipped = counts ? Number(counts[2]) : 0
    return { read: true, reds, not_run: notRun, not_run_names: gpuNotRunNames(lines, skipped), ...(counts ? { total: Number(counts[1]), skipped } : {}) }
}

/**
 * The cases a reading did not run, by name: the skipped ones and the ones the machine refused. Null when
 * the row counts skipped cases and does not name them, so any earlier red may be one of them.
 */
function gpuNotRunNames(lines, skipped) {
    const named = lines.find((line) => line.startsWith('skipped: '))
    if (skipped > 0 && !named) return null
    const refused = lines.map((line) => /^not run, the machine refused its resources: ([^:]+):/.exec(line)?.[1].trim()).filter(Boolean)
    return [...(named ? named.slice('skipped: '.length).split(', ') : []), ...refused]
}

/**
 * `now` beside the last promotion whose record holds a gpu reading; that reading is carried on by one that
 * has none. An earlier red this reading did not run is listed as `unread`, and the next promotion still
 * knows it; one it ran and does not name is no longer red.
 */
function gpuCompared(now, before) {
    const last = before?.gpu?.read
        ? { promotion: before.promotion, reds: [...before.gpu.reds, ...(before.gpu.unread ?? [])] }
        : (before?.gpu?.last_read ?? null)
    if (!now?.read) return { read: false, why: now?.why ?? 'the run says nothing about the gpu plans', last_read: last }
    const known = new Set(last?.reds ?? [])
    const missing = [...known].filter((name) => !now.reds.includes(name)).sort()
    const { not_run_names: notRun, ...read } = now
    const unread = notRun === null ? missing : missing.filter((name) => notRun.includes(name))
    return {
        ...read,
        ...(unread.length ? { unread } : {}),
        against: last ? last.promotion : null,
        new_reds: last ? now.reds.filter((name) => !known.has(name)) : null,
        no_longer_red: last ? missing.filter((name) => !unread.includes(name)) : null,
    }
}

function gpuLine(gpu) {
    if (!gpu.read) return `[gpu] not read: ${gpu.why}`
    const list = (names) => (names.length ? `: ${names.join(', ')}` : '')
    const skipped = gpu.unread ? `; ${gpu.unread.length} earlier red(s) did not run here: ${gpu.unread.join(', ')}` : ''
    const refused = `${gpu.not_run.length ? `; ${gpu.not_run.length} did not run` : ''}${skipped}`
    if (gpu.new_reds === null) return `[gpu] ${gpu.reds.length} red, no earlier record to compare with${refused}${list(gpu.reds)}`
    return `[gpu] ${gpu.reds.length} red, ${gpu.new_reds.length} new against promotion ${gpu.against}${refused}${list(gpu.new_reds)} (reported, does not decide the verdict)`
}

/**
 * The per-case times of promotion `n`, read from `ref` or from that promotion's record branch: the
 * same two places `previousPromotion` looks in for the cases it measured. `null` when neither holds
 * them -- a reading that cannot be found is said, never read as "no case was excused there".
 */
function durationsTextOf(repo, ref, reports, n, remote, log) {
    const listing = git(repo, ['ls-tree', '-r', '--name-only', ref, '--', reports], { allowFailure: true }) || ''
    const inRef =
        listing
            .split('\n')
            .map((line) => line.trim())
            .find((file) => new RegExp(`-promotion-${n}-durations\\.tsv$`).test(path.posix.basename(file))) || null
    if (inRef) return { file: inRef, text: git(repo, ['show', `${ref}:${inRef}`]), where: ref }
    const branch = recordBranchOf(repo, remote, n, null)
    const file = branch ? durationsOn({ repo, branch }, reports) : null
    if (file && new RegExp(`-promotion-${n}-durations\\.tsv$`).test(path.posix.basename(file))) {
        return { file, text: git(repo, ['show', `${branch}:${file}`]), where: branch }
    }
    log(`[not-judgeable] promotion ${n}'s per-case times are not in ${ref} nor on a record branch: its excuses are not read`)
    return null
}

/** The rows of a durations table whose status is the runner's "not comparable". */
function notComparableRows(text) {
    const rows = []
    for (const line of String(text || '').split('\n')) {
        if (!line || line.startsWith('#')) continue
        const [plan, test, status] = line.split('\t')
        if (!plan || !test) continue
        if (status === 'notcomparable') rows.push({ plan, test, key: KEY(plan, test) })
    }
    return rows
}

/** The wall of every case a durations table reads as passed, by case key. */
function passedWalls(text) {
    const walls = new Map()
    for (const line of String(text || '').split('\n')) {
        if (!line || line.startsWith('#')) continue
        const [plan, test, status, childMs] = line.split('\t')
        const wall = Number(childMs)
        if (plan && test && status === 'pass' && wall > 0) walls.set(KEY(plan, test), wall)
    }
    return walls
}

/**
 * The names excused as "not comparable" by the promotion before this one **and** by the one before
 * that: two silent exemptions in a row. A name that reads same-status twice is not judged, and a
 * third silent exemption is what this list exists to prevent: it is re-read by name when a comparable
 * window can be found, and written into the record when it cannot.
 */
function twiceExcused(repo, ref, reports, n, remote, log) {
    if (!(n > 1)) return { names: [], excusedIn: [], missing: false }
    const last = durationsTextOf(repo, ref, reports, n, remote, log)
    const before = durationsTextOf(repo, ref, reports, n - 1, remote, log)
    if (!last || !before) return { names: [], excusedIn: [n - 1, n], missing: true }
    const inBefore = new Set(notComparableRows(before.text).map((row) => row.key))
    const names = notComparableRows(last.text).filter((row) => inBefore.has(row.key))
    return { names, excusedIn: [n - 1, n], missing: false, files: [before.file, last.file] }
}

function localDate() {
    const now = new Date()
    const two = (n) => String(n).padStart(2, '0')
    return `${now.getFullYear()}-${two(now.getMonth() + 1)}-${two(now.getDate())}`
}

/** The worker log as text, or '' when it is not there yet: the log is where a step says what it ran. */
function readLog(dir) {
    try {
        return fs.readFileSync(path.join(dir, 'worker.log'), 'utf8')
    } catch {
        return ''
    }
}

/**
 * What a finished measurement says: checks that the reading is complete, compares it with the promotion
 * before it, and writes the red table, the times and the record into the job's directory. It starts no
 * layer and publishes nothing; `compiled(needed)` answers the profile compile check, starting it
 * when a publish needs one. Throws when the reading cannot be judged.
 */
export async function judgeAndRecord({ config, repo, tree, dir, tip, children, values, setPhase, reading, backendsRead, layerPlanList, layer, summaryFile, hostName, compiled }) {
    // ---- the reading has to be complete
    // A run that finished exits 0 (every case green or known) or 1 (some case red, or the
    // checkout left a path behind): that is the plan runner's own exit code, and
    // `camel-remote.ps1` passes it through. 11 is also a finished run: the plan run was green (or
    // red on its own) and a check that decides came back red -- the reading is complete, and the
    // check's row in `checks` says which one. Every other code means no complete reading:
    // 2 nothing started, or the transcript is short of the count, or the transfer failed;
    // 3 the host is short of disk; 4 the guard refused before anything ran; 5 the gpu watch
    // read a news red; 6 the tree changed under the run; 7 the readings are there but the exit
    // code was never obtained; a signal or a kill leaves no code at all.
    const finished = layer.code === 0 || layer.code === 1 || layer.code === 11
    const problems = []
    if (!finished) {
        problems.push(`the layer command exited ${layer.code ?? `by signal ${layer.signal}`}; a finished run exits 0, 1 or 11, so this run was cut short or never ran`)
    }
    let rows = null
    let readTier = null
    let readBuild = null
    let readGpu = null
    try {
        const read = readSummary(summaryFile)
        readGpu = read.gpu
        rows = read.rows
        readTier = read.tier
        readBuild = read.build
    } catch (error) {
        problems.push(error.message)
    }
    // Which tier and which build: one pure list, so the question can be answered by a test with
    // a hand-written document (scripts/promote.test.mjs) instead of by a layer run.
    problems.push(...readingProblems({ file: summaryFile, rows, tier: readTier, build: readBuild }))
    const reportsRef = config.reportsRef || tip
    let previous = null
    let previousError = null
    try {
        previous = previousPromotion(repo, reportsRef, config.reports, {
            remote: config.remote,
            log: (line) => appendLog(dir, line),
            reading: reading.list ?? null,
        })
    } catch (error) {
        previousError = error
    }
    // The comparison is made over the layers both readings hold. A reading may hold a layer the
    // promotion before it did not (a layer run of `fast,slow` after one of `fast`): the cases of that
    // layer were never measured, so calling their reds new would be comparing against a table that
    // has no row for them -- they are a first reading of that layer. A reading that drops a layer is
    // refused, because every case of the dropped layer would read as fixed without being measured.
    const layers = rows && readTier && previous && previous.n > 0 ? layerChange(previous, readTier) : { refusal: null, kept: [], added: [] }
    if (layers.refusal) problems.push(layers.refusal)
    if (layers.added.length > 0) {
        appendLog(
            dir,
            `[layer] promotion ${previous.n} read ${previous.tier} and this reading reads ${readTier}: ` +
                `compared over ${layers.kept.join(', ')}; a red of the ${layers.added.join(', ')} layer is a first reading of it, not new`,
        )
    }
    // Cases of the previous reading that this one does not hold but the plan tree still does
    // (they left the layer), and cases found again under a new name.
    const leftLayer = []
    const renamedCases = []
    // Cases the tree's own table declares removed, with the reason it gives: they are not absent
    // from the reading, they are gone from the tree on purpose, and the reading is complete without
    // them. Kept as `{ case, why }` so the record can say who left and why.
    const declaredRemoved = []
    // The plan tree's layer for each case, as the runner lists it: what tells a red of a layer this
    // reading adds (a first reading of it) from a red of a layer both readings held (new).
    let inTree = new Map()
    // The cases of the previous reading that this one lacks and nothing explains: a report, listed by name.
    const absentCases = []
    if (rows && previous?.cases) {
        const present = new Set(rows.map((row) => KEY(row.plan, row.test)))
        // A case of one back end that this reading did not read is not missing from it: the list
        // chose among the copies of an entry, and the copy it left out was read by the promotion that
        // read every back end.
        // The runner says which names are back end copies and which of them the list leaves out.
        const runner = await import('../test/tools/run-tests.mjs')
        runner.limitBackends(reading.list)
        const unread = (key) => runner.backendCopyLeftOut(key.slice(key.lastIndexOf('.') + 1))
        const absent = [...previous.cases]
            .filter((key) => !present.has(key) && !unread(key))
            .map((key) => key.replace('\t', '/'))
            .sort()
        // Three kinds of absence. A case the tree's moved-entries table maps to a name this
        // reading holds was renamed or moved, not lost. A case (or its new name) that the plan tree
        // still holds under another tier or kind left this layer: it is listed, not judged. Only a
        // case the tree no longer has and nothing maps is gone.
        //
        // The table holds `<plan id>/<entry name>`, and a measured case of an entry that runs over
        // back ends is `<plan id>/<entry name>.<back end>`: asking for the whole name asks with the
        // back end still attached and always misses. The split is made on the runner's own back end
        // vocabulary (`run_<name>` of test/vars.toml, the names it appends), never on the last dot:
        // an entry name carries dots of its own (`editview.block_type_not_a_function`). A hit on the
        // two-part name gets its back end put back, because the entry moved and its copies did not.
        const moved = movedEntries(tree)
        const removed = removedEntries(tree)
        const movedTo = (name) => movedTarget(moved, name, runner.isBackEndName)
        // The declaration is read before anything else: a name the tree says it removed is gone on
        // purpose, whatever else the reading could call it.
        const declaredRemovedNames = absent.filter((name) => removed.has(name))
        for (const name of declaredRemovedNames) declaredRemoved.push({ case: name, why: removed.get(name) })
        const undeclared = absent.filter((name) => !removed.has(name))
        // An entry whose plan starts or stops naming its back ends is read under other names: one
        // plain name becomes one name per back end, or the copies become the plain name. The entry was
        // read, so its name of the previous reading is not missing. Only the listing is settled here;
        // the reds are compared by full name, so a red under the other form of the name is a new red.
        const entryOf = (name) => {
            const dot = name.lastIndexOf('.')
            return dot > name.indexOf('/') && runner.isBackEndName(name.slice(dot + 1)) ? name.slice(0, dot) : name
        }
        const copiesOf = new Map()
        for (const key of present) {
            const name = key.replace('\t', '/')
            const entry = entryOf(name)
            if (entry !== name) copiesOf.set(entry, [...(copiesOf.get(entry) || []), name])
        }
        const otherFormOf = (name) => {
            const entry = entryOf(name)
            if (entry === name) return copiesOf.get(name)?.sort().join(', ') ?? null
            return present.has(entry.replace('/', '\t')) ? entry : null
        }
        const lost = undeclared.filter((name) => {
            const to = movedTo(name)
            if (to && present.has(to.replace('/', '\t'))) {
                renamedCases.push(`${name} -> ${to}`)
                return false
            }
            const other = otherFormOf(name)
            if (other) {
                renamedCases.push(`${name} -> ${other}`)
                return false
            }
            return true
        })
        let gone = lost
        let listingFailed = null
        if (lost.length) {
            try {
                inTree = listPlanTree(config, tree, values)
            } catch (error) {
                // Without the listing nothing can be called "left the layer": the cases stay absent.
                listingFailed = error.message
            }
            gone = lost.filter((name) => {
                const where = [name, movedTo(name)].find((candidate) => candidate && inTree.has(candidate))
                if (!where) return true
                leftLayer.push({ case: name, now: where, tier: inTree.get(where) })
                return false
            })
        }
        if (leftLayer.length || renamedCases.length || declaredRemoved.length) {
            appendLog(
                dir,
                `[absent] ${renamedCases.length} found under a new name, ${leftLayer.length} left this layer (still in the plan tree), ${declaredRemoved.length} removed by the tree's own declaration, ${gone.length} gone`,
            )
            for (const entry of leftLayer) appendLog(dir, `[absent] left the layer: ${entry.case}${entry.now === entry.case ? '' : ` (now ${entry.now})`}, tier ${entry.tier || '?'}`)
            for (const entry of declaredRemoved) appendLog(dir, `[absent] removed by declaration: ${entry.case} -- ${entry.why || 'the table gives no reason'}`)
        }
        absent.length = 0
        absent.push(...gone)
        absentCases.push(...absent)
        if (absent.length) {
            appendLog(
                dir,
                `[absent] ${absent.length} case(s) of promotion ${previous.n}'s reading are absent from this one${listingFailed ? ` (${listingFailed}, so no case could be told to have left the layer)` : ''}`,
            )
            for (const name of absent) appendLog(dir, `[absent] missing: ${name}`)
            // A reading already refused for being cut short names what it lacks, so the refusal says how much was lost.
            if (problems.length) problems.push(`${absent.length} case(s) of promotion ${previous.n}'s reading are not in this one: ${absent.slice(0, 40).join(', ')}${absent.length > 40 ? `, and ${absent.length - 40} more` : ''}`)
        }
    }
    if (problems.length) throw new Error(`no complete reading, nothing was recorded or published: ${problems.join('; ')}`)
    if (previousError) throw previousError
    fs.copyFileSync(summaryFile, path.join(dir, 'layer-summary.json'))

    // ---- compare
    setPhase('compare')
    // The runner has already re-run every case that timed out (once, alone, at twice its
    // limit) and its row carries the final verdict; a case that timed out twice is a fail row.
    // The layer a case belongs to, from the reading's own rows: the runner writes the plan tier on
    // every row it measured, so a red of a layer this reading adds is placed without a second
    // reading of the tree. A row that does not say (an old summary) places nothing, and a red that
    // cannot be placed is judged as new: a defect is named, not excused.
    const tierOfRow = new Map(rows.map((row) => [KEY(row.plan, row.test), row.tier]))
    const tierOfCase = (key) => tierOfRow.get(key) ?? null
    // Only the layer's own rows are judged. The gpu observation is a second plan run, and its reds
    // are listed in the record's `gpu` field, beside those of the last promotion that read it. Reading them here as well is what made
    // one red arrive as two -- a case the layer measured counted once as a layer red and once as an
    // observation -- and made the observation's list follow this host's cards rather than the code.
    // A red of the previous table that the tree's moved-entries table renames is the same red under
    // its new name: known, not new. Without this a rename turns an owned red into a new one, and the
    // card that owns it has to be written again under the new name to let the promotion through.
    const knownNames = new Set(previous.names)
    // The previous table's reds under the names this tree gives them: a renamed red is looked for
    // under its new name, so a rename that is read green is gone and one that is not read is the
    // only kind left unread -- the old name is never read again, and kept as it was it would be
    // carried as unread for good.
    const baselineNames = new Set()
    {
        const renameRunner = await import('../test/tools/run-tests.mjs')
        const movedAll = movedEntries(tree)
        for (const key of previous.names) {
            const to = movedTarget(movedAll, key.replace('\t', '/'), renameRunner.isBackEndName)
            if (to) knownNames.add(to.replace('/', '\t'))
            baselineNames.add(to ? to.replace('/', '\t') : key)
        }
    }
    const judged = judgeReading(rows, {
        known: knownNames,
        added: layers.added,
        tierOfCase,
    })
    const red = judged.red
    const green = []
    const stillRed = []
    for (const row of rows.filter((one) => one.rerun)) {
        const name = `${row.plan}/${row.test}`
        if (row.red === false) green.push(name)
        else {
            stillRed.push({
                case: name,
                reason: row.timed_out === true ? 'timed out again at the doubled limit' : `the re-run ended ${row.status}`,
            })
        }
    }
// ---- a red the host ended: crashed, hung, or a bound that took a case mid-work ----------
    // The layer's rows answer three questions, in the order they can be answered.
    //
    //   `crashed`      a signal ended the case. The child was taken away, which is a different
    //                  answer from a case that ran and said something wrong: it is neither a
    //                  timeout nor the host's width. The record names the case and the signal,
    //                  and the red stands -- a crash is what this promotion is for.
    //   `hung`         the bound ended it while it was doing nothing: the row carries the case's
    //                  own CPU beside the wall it ran, and a case waiting on a lock, a peer or a
    //                  poll spends almost none of its wall on CPU.
    //   `runaway`      it spent `RUNAWAY_CPU_TIMES` times or more the wall of its last passing run
    //                  on CPU: a slow window does not add work, so the case does more than it did
    //                  -- a loop that does not end, or a cost that grew. A red.
    //   `load-induced` it spent most of its wall on CPU and the host took the rest -- the case
    //                  was working and the window was slow. Not judged, not dispatched.
    //   `unmeasured`   the host read no CPU for it: a null is not a zero, and a platform that
    //                  cannot read CPU is not evidence about a case, so the record says it was
    //                  unmeasured instead of choosing a side (`cpu_reason` says why).
    //
    // A timeout is answered twice over: by running the case again by itself at `--jobs 1` (when
    // the caller named a command for it), and by the share its CPU is of the wall it ran. The
    // re-run answers "was this window the problem"; the share answers "was it working at all". A
    // case that passes alone is the window's whatever the share says.
    const crashedRows = rows.filter((row) => row.status === 'fail' && deathOf(row))
    const timeoutRows = rows.filter((row) => row.status === 'fail' && row.timed_out === true)
    const crashed = []
    const hung = []
    const runaway = []
    const loadInducedList = []
    const unmeasured = []
    const rerunCases = []
    const loadInduced = new Set()
    const unmeasuredKeys = new Set()
    // The share is the case's own CPU against the wall it ran: `child_ms` is that wall on the
    // row (the child's, not the runner's wait), and `cpu_reason` says why there is no figure
    // where there is none.
    const shareOf = (row) => {
        const cpu = typeof row.cpu_ms === 'number' ? row.cpu_ms : null
        const wall = typeof row.child_ms === 'number' && row.child_ms > 0 ? row.child_ms : null
        return cpu === null || wall === null ? null : { cpu_ms: cpu, wall_ms: wall, share: cpu / wall }
    }
    for (const row of crashedRows) {
        const name = `${row.plan}/${row.test}`
        crashed.push({ case: name, signal: deathOf(row) })
        appendLog(
            dir,
            `[crashed] ${name}: a signal ended it (signal=${deathOf(row)}) -- a red of its own, not a timeout`,
        )
    }
    const passedBefore =
        timeoutRows.length > 0 && previous && previous.n > 0
            ? passedWalls(durationsTextOf(repo, reportsRef, config.reports, previous.n, config.remote, (line) => appendLog(dir, line))?.text)
            : new Map()
    const judgeTimeout = (row, how) => {
        const key = KEY(row.plan, row.test)
        const name = `${row.plan}/${row.test}`
        const share = shareOf(row)
        if (!share) {
            unmeasured.push({
                case: name,
                reason: row.cpu_reason || 'the row carries no CPU figure and no wall to divide it by',
                ...(how ? { after: how } : {}),
            })
            unmeasuredKeys.add(key)
            appendLog(dir, `[timeout] ${name}: unmeasured (${row.cpu_reason || 'no CPU reading'}) -- neither red nor green`)
            return
        }
        const pc = Math.round(share.share * 100)
        if (share.share < HUNG_CPU_SHARE) {
            hung.push({ case: name, cpu_ms: share.cpu_ms, wall_ms: share.wall_ms, share: Number(share.share.toFixed(4)) })
            appendLog(
                dir,
                `[timeout] ${name}: hung -- ${Math.round(share.cpu_ms)} ms of CPU in ${Math.round(share.wall_ms)} ms ` +
                    `(${pc}%), under the ${Math.round(HUNG_CPU_SHARE * 100)}% line`,
            )
            return
        }
        const before = passedBefore.get(key)
        if (before !== undefined && share.cpu_ms >= before * RUNAWAY_CPU_TIMES) {
            runaway.push({ case: name, cpu_ms: share.cpu_ms, wall_ms: share.wall_ms, passed_wall_ms: before })
            appendLog(
                dir,
                `[timeout] ${name}: runaway -- ${Math.round(share.cpu_ms)} ms of CPU, and promotion ${previous.n} passed it in ` +
                    `${Math.round(before)} ms of wall; at ${RUNAWAY_CPU_TIMES} times or more the case does more work than it did`,
            )
            return
        }
        loadInduced.add(key)
        loadInducedList.push({
            case: name,
            cpu_ms: share.cpu_ms,
            wall_ms: share.wall_ms,
            share: Number(share.share.toFixed(4)),
            ...(how ? { after: how } : {}),
        })
        appendLog(
            dir,
            `[timeout] ${name}: load-induced -- ${Math.round(share.cpu_ms)} ms of CPU in ${Math.round(share.wall_ms)} ms ` +
                `(${pc}%), over the ${Math.round(HUNG_CPU_SHARE * 100)}% line`,
        )
    }
    for (const row of timeoutRows) {
        const name = `${row.plan}/${row.test}`
        if (!config.rerunAlone) {
            judgeTimeout(row, null)
            continue
        }
        // One case, alone, in the promotion's own tree: the answer to "is this window the
        // problem" is the case itself, and it is taken before the share is read because a pass
        // is the stronger reading.
        const key = KEY(row.plan, row.test)
        const startedAt = Date.now()
        appendLog(dir, `[timeout] re-running ${name} alone at --jobs 1 (the bound ended it in the layer)`)
        const ran = await children.run(fill(config.rerunAlone, { ...values, jobs: 1, entries: name }), {
            label: 'rerun-alone',
            cwd: tree,
            limitSeconds: config.shortTimeout,
        })
        const file = ran.error ? null : fetchedSince(tree, 'summary.json', startedAt)
        let got = null
        let read = null
        if (file) {
            try {
                read = readSummary(file)
                got = read.rows.find((one) => KEY(one.plan, one.test) === key) || null
            } catch {
                got = null
            }
        }
        const caseRecord = {
            case: name,
            rerun: got ? got.status : 'not run',
            total: read ? read.total : null,
            load: read && read.load ? read.load.sentence || null : null,
            ...(read && read.load && read.load.comparable === false ? { load_comparable: false } : {}),
        }
        if (got && got.status === 'pass') {
            loadInduced.add(key)
            loadInducedList.push({ case: name, passed_alone: true, ...caseRecord })
            rerunCases.push({ ...caseRecord, verdict: 'passed alone' })
            appendLog(dir, `[timeout] ${name}: passed alone at --jobs 1 -- the window's, not a red`)
            continue
        }
        // Still red alone: the share decides between a case that hung and a host that was slow.
        const again = got ? `still red alone (${row.timed_out === true || (got.timed_out === true) ? 'the bound again' : got.status})` : 'no reading came back'
        rerunCases.push({ ...caseRecord, verdict: again })
        judgeTimeout(got || row, again)
    }
    let hostFate = null
    if (crashed.length > 0 || hung.length > 0 || runaway.length > 0 || loadInducedList.length > 0 || unmeasured.length > 0) {
        hostFate = {
            judged_by: "the layer's rows: `signal`, `timed_out`, and `cpu_ms` against `child_ms`",
            rule:
                `crashed: a signal ended it. hung: timed out with cpu/wall < ${HUNG_CPU_SHARE}. ` +
                `runaway: timed out with cpu >= ${RUNAWAY_CPU_TIMES} times the wall of its last passing run. ` +
                `load-induced: timed out with cpu/wall >= ${HUNG_CPU_SHARE} and not runaway, or passed once alone. ` +
                `unmeasured: no CPU reading on this host -- neither red nor green.`,
            hung_cpu_share: HUNG_CPU_SHARE,
            runaway_cpu_times: RUNAWAY_CPU_TIMES,
            // A crash in this shape is often the host's memory killing the child, and telling that
            // from a crash in the code needs the memory the host had at that moment. The runner
            // reports no such figure and this flow does not carry a new instrument for it (rule
            // 17), so the absence is written where the figure would be, the way `cpu_reason`
            // does it, instead of a number nobody measured.
            memory_reason: 'absent: the runner reports no memory figure, and a host memory reading would be a new instrument in this flow',
            crashed,
            hung,
            runaway,
            load_induced: loadInducedList,
            unmeasured,
            ...(rerunCases.length > 0
                ? { rerun: { rerun_by: 'the promotion: each timed-out case once, alone, at --jobs 1', jobs: 1, cases: rerunCases } }
                : {}),
        }
        if (loadInducedList.length > 0) {
            appendLog(
                dir,
                `[host-fate] ${loadInducedList.length} case(s) the window took, not reds of this reading: ` +
                    loadInducedList.map((one) => one.case).join(', '),
            )
        }
        if (unmeasured.length > 0) {
            const sentence =
                `[host-fate] ${unmeasured.length} case(s) the bound ended with no CPU reading on this host, so this ` +
                `promotion does not judge them: ${unmeasured.map((one) => one.case).join(', ')} -- neither red nor green.`
            appendLog(dir, sentence)
            say(sentence)
        }
    }
    // A card is what says a red is known, and a card is written in one place: the table in the
    // reports directory, read from the tip this reading measures. Nothing else is asked -- not a
    // list passed to the run, not a record an earlier run left behind -- so a red judged here is
    // judged against the same rows every reader of the record can see.
    // A red is known by the case it belongs to and the card that owns it, not by the back end the
    // runner happened to read it with. An entry that declares back ends is one case per back end
    // (`attempt.library.inline_opt.fvm`, `.jit`, `.nvm`, `.prl`), and one defect makes all of them
    // red: a promotion that recorded it per back end would count one card as four new reds, and the
    // three copies the previous reading did not hold would refuse the promotion. So the card of a
    // named red is held for its whole case, and a red of any copy of that case is known by it. The
    // widening stops at the case: a copy of a case no card names is still new, and a plan is never
    // exempt as a plan -- the card has to exist and has to name this case.
    //
    // A red known only because the previous table lists it, with no card behind it, keeps comparing
    // by its exact name: that table says a red, not who owns it. A card is the statement of who
    // owns one, and the card table is where that statement is written.
    //
    // A back end is what the runner's own vocabulary says (`run_<name>` in test/vars.toml): the
    // verdict tools are byte-identical at the tip by the check above, so this tool's runner is the
    // one the layer ran with.
    const caseRunner = await import('../test/tools/run-tests.mjs')
    const cardRows = promotionCardRows(repo, tip, dir, config.reports)
    const cardOfCase = cardsByCase(
        cardsStanding(repo, cardRows, previous, config.reports, dir, caseRunner.isBackEndName),
        caseRunner.isBackEndName,
    )
    // The reading's reds are the ones the code answers for. A case a signal ended and that
    // passed once it was alone is not a red of this reading at all (the window was the answer):
    // it goes neither to the card table nor to the red table the next promotion compares
    // against, and the record has it by name, which is where a reader who wants to argue with
    // that decision goes. A killed case that stayed red keeps its place in the table.
    for (const key of [...loadInduced, ...unmeasuredKeys]) red.delete(key)
    const found = judged.newReds.filter((key) => !loadInduced.has(key) && !unmeasuredKeys.has(key)).sort()
    const { newReds, knownByCard } = knownByCardOf(found, cardOfCase, caseRunner.isBackEndName)
    // A case a signal ended in this reading that the previous table did not hold under the class
    // `signal` is a new crash: a red that changed from a failed assertion or exit code to a
    // crash is a worse red under the same name, and a card that owns the name does not answer for
    // the crash. A case the previous table already held as a signal stays a known crash.
    const rowOfKey = new Map(rows.map((row) => [KEY(row.plan, row.test), row]))
    const newCrashes = [...red]
        .filter((key) => redClass(rowOfKey.get(key)).cls === 'signal' && !previous.signals.has(key))
        .sort()
    for (const row of knownByCard) appendLog(dir, `[card] ${row.case}: known by the card ${row.card} -- a copy of this case is registered with it, and one defect makes every back end of the case red`)
    const firstRead = judged.firstRead.slice().sort()
    // A red of the previous table this reading did not find gone: measured against every red it
    // did. The gpu observation's rows are not in that table any more (they are its own gate's), and
    // a table written before this rule held them without `parseRedTable` reading them as reds.
    // Only a copy this reading read again and found green is vanished; a copy it did not read (a back
    // end it was not asked for) is unread, listed by name and left out of the comparison; and a copy
    // it read as not comparable is unjudgeable -- neither gone nor unread, because a third state is
    // not a case that got fixed.
    const { vanished, unread: unreadReds, unjudgeable } = splitBaselineReds(baselineNames, judged.red, rows)
    const unreadSentence =
        unreadReds.length === 0
            ? null
            : `baseline read ${previous.record?.backends?.read ?? 'unknown'}, this reading read ${reading.text}; ` +
              `${unreadReds.length} red copies of the baseline were not read here and are not in the comparison`
    if (unreadSentence) {
        appendLog(dir, `[unread] ${unreadSentence}`)
        for (const key of unreadReds) appendLog(dir, `[unread] ${key.split('\t').join('/')}`)
    }
    const count = (status) => rows.filter((row) => row.status === status).length
    // A case excused as "not comparable" by this promotion and by the one before it is a red
    // nobody judged, twice. It is re-read here by name, and when no comparable window can be
    // found it is written into the record and said out loud: a publish that says nothing about
    // it can no longer happen. It does not block the publish -- a window we could not find is
    // not a red -- but it can no longer be silent, which is how one case stayed hidden for
    // two promotions behind two "not comparable" labels.
    let twice = { names: [], excusedIn: [], missing: false }
    if (previous && previous.n > 0) {
        try {
            twice = twiceExcused(repo, reportsRef, config.reports, previous.n, config.remote, (line) => appendLog(dir, line))
        } catch (error) {
            appendLog(dir, `[not-judgeable] the excused names of the last two promotions could not be read: ${error.message}`)
            twice = { names: [], excusedIn: [], missing: true }
        }
    }
    const excusedHere = new Set(rows.filter((row) => row.status === 'notcomparable').map((row) => KEY(row.plan, row.test)))
    const backlog = (twice.names || []).filter((row) => excusedHere.has(row.key))
    let reread = null
    if (backlog.length > 0) {
        reread = { reread_by: config.reread ? 'a named re-read of these cases' : 'nothing: no --reread-command was given' }
        if (config.reread) {
            const entries = backlog.map((row) => `${row.plan}/${row.test}`).join(',')
            const startedAt = Date.now()
            appendLog(dir, `[not-judgeable] re-reading ${backlog.length} case(s) by name: ${backlog.map((row) => `${row.plan}/${row.test}`).join(', ')}`)
            const ran = await children.run(fill(config.reread, { ...values, entries }), { label: 'reread', cwd: tree, limitSeconds: config.layerTimeout })
            const file = ran.error ? null : fetchedSince(tree, 'summary.json', startedAt)
            let readRows = []
            if (file) {
                try {
                    readRows = readSummary(file).rows
                } catch {
                    readRows = []
                }
            }
            const byKey = new Map(readRows.map((row) => [KEY(row.plan, row.test), row]))
            const statuses = backlog.map((row) => {
                const got = byKey.get(row.key)
                const status = got ? got.status : 'not run'
                return { plan: row.plan, test: row.test, status, comparable: status !== 'notcomparable' }
            })
            reread = {
                reread_by: 'a named re-read of these cases',
                exit: typeof ran.code === 'number' ? ran.code : null,
                run: file ? path.basename(path.dirname(file)) : null,
                comparable: statuses.some((row) => row.comparable),
                statuses,
            }
            appendLog(
                dir,
                `[not-judgeable] re-read: ` +
                    statuses.map((row) => `${row.plan}/${row.test} ${row.status}`).join(', ') +
                    `${reread.run ? ` (run ${reread.run})` : ' (no summary came back)'}`,
            )
        }
    }
    const rereadJudged = new Set(
        (reread && reread.statuses ? reread.statuses : []).filter((row) => row.comparable).map((row) => KEY(row.plan, row.test)),
    )
    const notJudged = backlog.filter((row) => !rereadJudged.has(row.key))
    const notJudgedSentence =
        notJudged.length === 0
            ? null
            : `[not-judgeable-twice] ${notJudged.length} case(s) excused as not comparable in promotions ` +
              `${(twice.excusedIn || []).join(' and ')}, and no comparable window could read them here: ` +
              `${notJudged.map((row) => `${row.plan}/${row.test}`).join(', ')} -- listed in the record, and not exempt a third time.`
    if (notJudgedSentence) {
        appendLog(dir, notJudgedSentence)
        say(notJudgedSentence)
    }
    const readings = {
        total: rows.length,
        pass: count('pass'),
        // The runner's own `fail:` of the [SUMMARY] line: the cases whose final verdict is
        // `fail`. `red` is the rows of the red table, which also holds the verdicts the runner
        // prints under their own names and leaves out the cases the host ended that passed alone,
        // so the two numbers differ by those cases and neither stands in for the other. The
        // `not_run` cases are not red: the red of their library is the run's own.
        fail: count('fail'),
        red: red.size,
        not_run: count('notrun'),
        skip: count('skip'),
        known: count('xfail'),
        // The cases the count above took in, named like the red table names them (plan, then case) and
        // sorted: a red taken in as known is easy to forget, and a count alone cannot be asked who.
        host: hostName,
        known_names: rows.filter((row) => row.status === 'xfail').map((row) => `${row.plan} ${row.test}`).sort(),
        // Apart from the semantic reds, by name: the cases a signal ended, which the layer
        // counted as red and this promotion re-ran alone. `fail` stays the count of the reds the
        // code answers for, so a reader of this record sees the same table the next promotion
        // will compare against, and the difference is here rather than missing.
        ...(hostFate
            ? {
                  crashed: crashed.length,
                  hung: hung.length,
                  runaway: runaway.length,
                  load_induced: loadInducedList.length,
                  unmeasured: unmeasured.length,
              }
            : {}),
    }
    const merges = previous.tip
        ? (git(repo, ['log', '--merges', '--first-parent', '--format=%h %s', `${previous.tip}..${tip}`], { allowFailure: true }) || '')
              .split('\n').filter(Boolean)
        : []
    const display = (key) => key.replace('\t', ' ')
    const verdict =
        newCrashes.length === 0
            ? newReds.length === 0
                ? 'no new red'
                : 'new red'
            : newReds.length === 0
              ? 'new crash'
              : 'new red and new crash'
    // The number is develop's, not the reports directory's: the records of a promotion land above
    // the tip they name and reach `integration` after it, so two promotions of one tip read the
    // same table and took the same number. develop moves only when a promotion publishes, so its
    // history -- the `promotion/<n>` tag every publish writes -- is where the last number is.
    // scripts/lib/promotion-number.mjs reads it there, and the reports directory of the measured
    // tip is the last resort for a checkout that carries no tag.
    // A promotion judged and not yet published has a number no tag shows, so the other jobs are read too.
    const jobs = path.dirname(dir)
    const held = listJobs(jobs)
        .filter((one) => one !== path.basename(dir))
        .map((one) => Number(readJob(jobDirOf(jobs, one))?.promotion))
        .filter(Number.isInteger)
    const numbering = nextPromotionNumber({
        read: (args) => git(repo, args, { allowFailure: true }) ?? '',
        remote: config.remote,
        develop: config.develop,
        tables: previous.numbered ?? previous.latest ?? previous.n,
        jobs: Math.max(0, ...held),
    })
    const promotion = numbering.number
    appendLog(
        dir,
        `[number] promotion ${promotion}: develop's tags ${numbering.from.tags}, ` +
            `reports of the measured tip ${numbering.from.tables}, other jobs ${numbering.from.jobs} (taken from ${numbering.source})`,
    )
    updateJob(dir, {
        verdict,
        promotion,
        promotionNumber: numbering.from,
        comparedWith: previous.table || 'nothing (no earlier promotion)',
        baselineNote: previous.baselineNote ?? null,
        newReds: newReds.map(display),
        newCrashes: newCrashes.map(display),
        turnedRedWithCard: knownByCard,
        mergesInRange: merges,
        // Travels to `publish`: a publish that would say nothing about cases excused twice is
        // what this field exists to make impossible, on both publish paths.
        notJudgeableTwice: notJudged.length
            ? { count: notJudged.length, names: notJudged.map((row) => display(row.key)), sentence: notJudgedSentence }
            : null,
    })

    // ---- records
    setPhase('records')
    const prefix = `${localDate()}-promotion-${promotion}`
    const out = path.join(dir, 'reports')
    fs.mkdirSync(out, { recursive: true })
    const redsName = `${prefix}-reds.tsv`
    const durationsName = `${prefix}-durations.tsv`
    const recordName = `${prefix}.record.json`
    fs.writeFileSync(
        path.join(out, redsName),
        redTableText(
            rows,
            red,
            {
                passed: loadInducedList.filter((one) => one.passed_alone).map((one) => one.case),
                load_induced: loadInducedList.filter((one) => !one.passed_alone).map((one) => one.case),
                unmeasured: unmeasured.map((one) => one.case),
            },
            unjudgeable,
            unreadReds,
        ),
    )
    const numeric = (value) => (typeof value === 'number' ? value : '')
    fs.writeFileSync(
        path.join(out, durationsName),
        '# plan_id\tcase\tstatus\tchild_ms\tslot_ms\n' +
            rows
                .map((row) => [row.plan, row.test, row.status, numeric(row.child_ms), numeric(row.slot_ms)].join('\t'))
                .sort()
                .join('\n') + '\n',
    )
    // A red the newest promotion does not list keeps a publish from happening on its own. The owner's
    // trade -- publish with the reds recorded -- is made by reading them first: a card in the table
    // says which case a work item owns, and that is what lets the red through.
    const unanswered = newReds
    const wouldPublish = config.publish && newReds.length === 0 && newCrashes.length === 0
    const compile = await compiled(wouldPublish)
    const notCompiled = wouldPublish ? compileRefusal(config, compile) : null
    const willPublish = wouldPublish && !notCompiled
    for (const key of newCrashes) appendLog(dir, `[new-crash] ${display(key)}`)
    for (const key of unanswered) appendLog(dir, `[unattributed] ${display(key)}`)
    const developBefore = willPublish ? remoteDevelop(config, repo) : null
    const unreadNote = typeof config.unread === 'string' && config.unread.trim() ? config.unread.trim() : null
    const gpu = gpuCompared(readGpu, previous.record)
    const record = unreadNote
        ? {
              // The reading was measured and nobody read it: the tip is to be
              // published before the reading of the layer was read. The record then states what it
              // can -- which promotion, which tip, which layer was run, and what it would have been
              // compared with -- and carries the sentence verbatim. It states no counts: an unread
              // reading has none, and four zeros would be a claim nobody made.
              kind: 'promotion',
              promotion,
              tip,
              tier: readTier,
              reading_source: 'layer run',
              scope: WHOLE_SCOPE,
              measured_at: new Date().toISOString(),
              unread: true,
              unread_note: unreadNote,
              comparison: { against: previous.table || 'nothing (no earlier promotion)', baseline_note: previous.baselineNote ?? null },
          }
        : {
        kind: 'promotion',
        promotion,
        tip,
        tier: readTier,
        reading_source: 'layer run',
        scope: WHOLE_SCOPE,
          // Which back ends this reading read, and why: ll when the layer holds entries that
          // declare more than one (every copy of them is read), else the selection's answer. A row
          // that said only the totals would let a reading on fvm alone and a reading on every back
          // end look the same to the next person comparing the two.
          backends: backendsRead,
          // The same list, count and digest the job records, so the record on the records branch and
          // the job's own account of the reading cannot say different things about what was read.
          plans: layerPlanList,            jobs: config.jobs,
        measured_at: new Date().toISOString(),
        readings,
        comparison: {
            against: previous.table || 'nothing (no earlier promotion)',
            baseline_note: previous.baselineNote ?? null,
            new_reds: newReds.length,
            // Apart from `new_reds`, because a card does not answer for it: the cases a signal ended
            // that the baseline did not hold as a signal.
            new_crashes: newCrashes.length,
            new_crash_names: newCrashes.map(display),
            // The cases nobody judged twice: not reds (a window that cannot be found is not a
            // red), but not silent either. A third exemption has to be said, and this count is
            // what the next promotion reads first.
            not_judged_twice: notJudged.length,
            // The same rule the push applies to a merge: a new red is a red a lane owns and has
            // named, not automatically a refusal. The names travel with the count so the record
            // checker refuses exactly the reds nobody answered for, and can say which and where.
            attributed_reds: newReds.length - unanswered.length,
            unattributed_reds: unanswered.map(display),
            vanished_reds: vanished.length,
            // The baseline's reds whose copy this reading did not read: counted and named here, and in
            // neither `vanished_reds` nor `new_reds`.
            unread_reds: unreadReds.length,
            // Always present, so a reader that asks for the key finds an empty list and no note, not a
            // missing field.
            unread_red_names: unreadReds.map(display),
            unread_note: unreadSentence || null,
            // The baseline's reds whose copy this reading read as not comparable: named here and in
            // neither `vanished_reds` nor `unread_reds` -- a third state is not a case that got
            // fixed -- and not in `new_reds` either, since nothing this promotion did made them.
            // The red table keeps their row, marked with the runner's own word for that verdict.
            unjudgeable_reds: unjudgeable.length,
            unjudgeable_red_names: unjudgeable.map(display),
            // The reds this reading found whose case a card already owns, with that card: neither
            // known by this table (it did not hold that exact name) nor new (the defect is
            // answered for).
            known_by_card: knownByCard,
            // The same rows seen from the other side: a red this reading found that the previous red table did
            // not hold, under a card that owns its case. Not counted in `new_reds` (the card answers for
            // it), but a case that was green in between and red again is a regression on the record, so it
            // is named here. Always present; empty when there is none.
            turned_red_with_card: knownByCard,
            red_names_file: `${config.reports}/${redsName}`,
            // What this reading measured that the one before it did not. A layer added is a first
            // reading of it: its reds are named, and they are neither known (nothing measured them
            // before) nor new (nothing made them so in this promotion).
            ...(layers.added.length > 0
                ? {
                      tier_previous: previous.tier,
                      tier_this_reading: readTier,
                      layers_compared: layers.kept,
                      layers_added: layers.added,
                  }
                : {}),
            // The first readings themselves are written whenever there are any: a red of a layer
            // this reading adds appears in neither count, and a red the record silently dropped is
            // what the next comparison would read as known.
            ...(firstRead.length > 0 ? { first_read_reds: firstRead.length, first_read_names: firstRead.map(display) } : {}),
        },
        gpu,
        // Read from the plan runner's rows. The promotion re-ran no plan: the timeout cases it
        // re-ran alone, one at a time, are in `host_fate` below.
        timeouts_rerun: {
            rerun_by: 'the plan runner: each timed-out case once, alone, at twice its limit',
            promotion_reran_plans: false,
            count: green.length + stillRed.length,
            run_alone: true,
            limit_factor: 2,
            green,
            still_red_not_timeout: stillRed,
        },
        // What the host answered for: the cases a signal ended (crashes, which stand), the ones
        // the bound ended while they were working (the window's, not judged) and the ones with
        // no CPU reading at all (neither). Absent when the layer had none of the three, so a
        // record that says nothing about it means exactly that.
        ...(hostFate ? { host_fate: hostFate } : {}),
        ...(absentCases.length ? { missing_cases: absentCases } : {}),
        // The cases excused twice and still not judged here, with what was tried: a re-read that
        // found a comparable window (and what it said), or the fact that no window was found.
        // Absent when nothing was excused twice, so a record that says nothing about it means
        // exactly that: nothing to say.
        ...(notJudged.length
            ? {
                  not_judgeable_twice: {
                      count: notJudged.length,
                      names: notJudged.map((row) => display(row.key)),
                      excused_in: twice.excusedIn || [],
                      reread: reread || { reread_by: 'nothing: no comparable window was sought' },
                      sentence: notJudgedSentence,
                  },
              }
            : {}),
        ...(renamedCases.length ? { renamed_cases: renamedCases } : {}),
        ...(leftLayer.length ? { left_this_layer_cases: leftLayer } : {}),
        ...(declaredRemoved.length ? { declared_removed_cases: declaredRemoved } : {}),
        ...(compile ? { compile } : {}),
        red_table: `${config.reports}/${redsName}`,
        red_table_rows: red.size,
        // The path inside the record branch, and the branch that carries it: the times are not in
        // the tree, so a path alone would point at nothing after the publish. `durations_file`
        // names a path that is inside the record branch, not a file of the measured tree.
        durations_file: `${config.reports}/${durationsName}`,
        durations_on: `record/promotion-${promotion}-${tip.slice(0, 12)}`,
        next_promotion_compares_against: `${config.reports}/${redsName}`,
        ...(newReds.length ? { new_red_names: newReds.map(display), merges_in_range: merges } : {}),
        ...(willPublish
            ? publishRecordFields({
                  config,
                  tip,
                  developBefore,
                  cardsReadAt: tip,
                  cardJudgement: { read_at: tip, known_by_card: knownByCard, unowned: newReds.map(display) },
                  publishedBy: 'promote.mjs start --publish, after the measurement',
              })
            : {}),
    }
    fs.writeFileSync(path.join(out, recordName), JSON.stringify(record, null, 2) + '\n')
    updateJob(dir, { files: [redsName, durationsName, recordName].map((name) => path.join(out, name)) })
    recordStep(dir, 'records', {
        plans: layerPlanList,
        promotion,
        red_table_rows: red.size,
        files: [redsName, durationsName, recordName],
    })
    appendLog(
        dir,
        unreadNote
            ? `[records] ${prefix}: unread (${unreadNote}); ${red.size} red, ${newReds.length} new -- no counts written`
            : `[records] ${prefix}: ${readings.total} cases, ${red.size} red, ${newReds.length} new, ${newCrashes.length} new crash` +
                  `${
                      firstRead.length > 0
                          ? `, ${firstRead.length} first read of ${layers.added.join(', ')} layer`
                          : ''
                  }` +
                  `, ${green.length}/${green.length + stillRed.length} re-run timeouts green`,
    )
    if (!unreadNote) {
        appendLog(dir, gpuLine(gpu))
        say(gpuLine(gpu))
    }
    if (absentCases.length > 0) {
        // The line the release page quotes: the cases the previous reading had and this one lacks,
        // by name, so the next reader sees them without opening the record.
        appendLog(dir, `[records] missing from this reading, by name: ${absentCases.join(', ')}`)
    }
    if (readings.known_names.length > 0) appendLog(dir, knownNamesLine(readings.known_names))
    if (knownByCard.length > 0) {
        appendLog(dir, `[records] ${knownByCard.length} red(s) turned red this reading under an existing card: ${knownByCard.map((row) => `${row.case} (${row.card})`).join(", ")}`)
    }
    for (const key of firstRead) appendLog(dir, `[first read] ${display(key)} (nothing before promotion ${previous.n} measured it by name)`)
    return {
        verdict,
        wouldPublish,
        willPublish,
        notCompiled,
        developBefore,
        promotion,
        out,
        files: [redsName, durationsName, recordName],
        blocked: unanswered.length > 0 || newCrashes.length > 0,
    }
}

async function runWorker(flags) {
    const root = path.join(path.resolve(flags['state-dir']), 'promotion')
    const id = flags.job
    const dir = jobDirOf(root, id)
    const first = readJob(dir)
    if (!first) fail(2, `no job '${id}' under ${root}`)
    const { config, paths, tip } = first
    const repo = config.repo
    const tree = paths.tree
    const lockDir = path.join(root, 'lock')
    const children = new Children(dir)
    updateJob(dir, { worker: { pid: process.pid, start: startTimeOf(process.pid) } })

    let ended = false
    // Which phase the worker is in, kept here so the line a signal writes can name it: `job.json` is
    // written by several steps, and the one thing a process that is about to die cannot do is read
    // them back.
    let phaseNow = null
    const abnormal = (why, ending) => {
        if (ended) return
        ended = true
        const job = readJob(dir)
        children.killAll()
        if (job && !TERMINAL.has(job.phase)) {
            cleanupRemote(dir, job)
            updateJob(dir, {
                phase: 'failed',
                failedPhase: job.phase,
                error: why,
                endedAt: new Date().toISOString(),
                children: [],
                // What the signal path adds: which phase it was in, which signal, when, and what it had
                // running. `phase: failed` alone says the job did not finish, not where it stopped.
                ...(ending ? { ended: ending } : {}),
            })
        }
        releaseLock(lockDir, id)
    }
    for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP']) {
        process.on(signal, () => {
            // Written before the exit, because the exit is what loses it: a worker ended by a signal
            // used to leave its log's last line as whatever the phase was doing, and the phase in
            // `job.json` as the one that never advanced -- so where it died could only be inferred by
            // counting which sections the log lacked.
            const live = [...children.live.values()]
            const ending = {
                signal,
                phase: phaseNow || 'none',
                at: new Date().toISOString(),
                child: live.length ? live.map((one) => `${one.pid}${one.label ? ` (${one.label})` : ''}`).join(', ') : 'none',
            }
            appendLog(dir, `[ended] phase=${ending.phase} signal=${ending.signal} at=${ending.at} child=${ending.child}`)
            abnormal(`worker received ${signal}`, ending)
            process.exit(2)
        })
    }
    process.on('uncaughtException', (error) => {
        appendLog(dir, `uncaught: ${error.stack || error}`)
        abnormal(`uncaught exception: ${error.message}`)
        process.exit(2)
    })
    process.on('exit', () => abnormal('the worker exited without a final phase'))

    const beat = setInterval(() => updateJob(dir, {}), config.heartbeatInterval * 1000)
    const setPhase = (phase) => {
        phaseNow = phase
        const job = readJob(dir)
        // The phase is on disk before the step it names starts, not after it ends: a worker ended
        // between the two -- on this host ended with no chance to run anything of its own -- leaves the
        // phase it had entered, and a writer that recorded the phase afterwards would leave the previous
        // one behind.
        const startedAt = new Date().toISOString()
        updateJob(dir, { phase, phase_started_at: startedAt, phases: { ...(job?.phases || {}), [phase]: { startedAt } } })
        appendLog(dir, `[phase] ${phase}`)
    }
    // The plan the layer is in, as the layer itself announces it (`[PLAN] <path>: <label>`): the same
    // name goes into the job, once, when it changes. A worker that stops in the middle of a layer then
    // leaves the plan it had reached on disk beside the phase, and the log's last case line says which
    // case of it was running.
    let planNow = ''
    let compiling = null
    const startCompile = () => {
        if (config.compile) compiling ??= compileCheck({ config, children, dir, repo, tree: paths.compileTree, tip })
        return compiling
    }
    const readingPlan = (line) => {
        const found = /\[PLAN\]\s+(\S+?):/.exec(line)
        if (!found || found[1] === planNow) return
        if (config.publish) startCompile()
        planNow = found[1]
        updateJob(dir, { plan: planNow, plan_started_at: new Date().toISOString() })
        appendLog(dir, `[plan] ${planNow}`)
    }
    // The runner writes its summary into its own run directory under test/results/log on the host;
    // `-FetchFile summary.json -FromThisRun` brings this invocation's own run's copy back to
    // test/results/fetched/<run>/; the layer run's file is the one written since it started.
    let summaryFile = null
    let hostName = null
    const values = { worktree: tree, readingTree: tree, tip, jobs: config.jobs, repo, remote: config.remote, develop: config.develop, sha: tip }

    try {
        // ---- tree
        if (!fs.existsSync(path.join(tree, '.git'))) {
            setPhase('tree')
            await makeTree({ config, children, dir, repo, tree, sha: tip, what: 'measuring' })
        }

        // ---- measure
        setPhase('measure')
        if (fs.existsSync(path.join(tree, '.git'))) {
            git(tree, ['checkout', '--quiet', '--detach', '--force', tip])
            git(tree, ['clean', '-fdq'])
        }
        const at = () => git(tree, ['rev-parse', 'HEAD'])
        if (at() !== tip) throw new Error(`the measuring tree is at ${at()}, not at the tip ${tip}`)
        // A tree that carries a build already is read as that build: whatever it was configured for,
        // that is what the layer would measure. The run builds Release below; a reused tree built for
        // something else stops here, and the refusal names the configuration it found.
        const offConfig = releaseRefusal(tree)
        if (offConfig) fail(2, offConfig)
        const reading = await layerBackends({ repo, tree, dir, tip, remote: config.remote, develop: config.develop })
        values.backends = reading.text
        // What this reading reads, in the job as well as in the record: a promotion that says only
        // "no new red" cannot be told from one that read fvm alone, and that is the difference a
        // later reader has to be able to see without the log. `why` is the header line the reading
        // itself prints (`backends: default (fvm)` / `backends: all (because ... changed)`), so the
        // record and the reading say the same sentence.
        const backendsRead = {
            read: reading.text,
            why: reading.why,
            note: reading.note,
            entries_declaring_more_than_one: reading.multi?.entries ?? 0,
            copies: reading.multi?.copies ?? 0,
            names: reading.multi ? reading.multi.names : reading.list,
        }
        updateJob(dir, { backends: backendsRead })
        appendLog(dir, `[layer] backends: ${reading.text} -- ${reading.why}`)
        if (reading.note) appendLog(dir, `[layer] back ends note: ${reading.note}`)
        // The reading is taken here, on the tip: the merge batch no longer takes one for a promotion to
        // reuse, so the layer run is the only source and there is no second path to keep in step.
        const layerStarted = Date.now()
        const layer = await children.run(fill(config.layer, values), { label: 'layer', cwd: tree, limitSeconds: config.layerTimeout, onLine: readingPlan })
        if (layer.error) throw new Error(`the layer command could not run: ${layer.error.message}`)
        appendLog(dir, `[layer] exit ${layer.code}`)
        // Which run the layer started, by the name the tool printed for it (before the plan, beside
        // the fetch: `[camel-remote] run name: <run>`). The reading is that run's file. The write
        // time is the fallback for a layer command that names no run, and the fallback is logged: a
        // post-stage runner can leave a later, shorter reading in the same tree, and "the newest
        // file" is not "this job's reading" -- a promotion that took the wrong one measured nothing.
        const layerRun = runNameOfLog(readLog(dir))
        // Which machine the layer ran on, as the host itself printed it. Absent is recorded as null.
        hostName = hostNameOfLog(readLog(dir))
        appendLog(dir, hostName ? `[layer] host: ${hostName}` : '[layer] the host name was not reported')
        if (layerRun) {
            summaryFile = summaryOfRun(tree, layerRun)
            if (!summaryFile) {
                throw new Error(
                    `this run's reading was not sent back: the layer ran as ${layerRun} and the tree has no test/results/fetched/${layerRun}/summary.json` +
                        ' (the run directory is gone or the fetch failed; another run\'s reading is not used in its place)',
                )
            }
            // The job record names the run, so a sweep of the fetched directory can tell a run a job
            // is about to read from a run nobody needs (`camel-remote.ps1` keeps the runs a job names).
            updateJob(dir, { layer: { run: layerRun, summary: path.relative(tree, summaryFile) } })
        } else {
            const byTime = fetchedSince(tree, 'summary.json', layerStarted)
            summaryFile = byTime ?? path.join(tree, 'test', 'results', 'fetched', '(no run fetched a summary.json)')
            appendLog(
                dir,
                `[layer] the layer command's log names no run; the summary was taken as the newest file written since the layer started (${byTime ? path.relative(tree, byTime) : 'none was written'}). A command that prints "[camel-remote] run name: <run>" is read by name.`,
            )
        }
        // The post-check lines below are a *copy*: `camel-remote` prints them and owns their meaning
        // ("report only: does not decide the run"); this tool repeats them under one heading so that
        // a red post check is not read as a broken reading. A copy, not a second judgement.
        try {
            const postChecks = fs
                .readFileSync(path.join(dir, 'worker.log'), 'utf8')
                .split('\n')
                .filter(
                    (line) =>
                        /--- .*: exit \d+ ---$/.test(line) ||
                        /exit \d+ \(report only: does not decide the run/.test(line),
                )
            if (postChecks.length > 0) {
                appendLog(dir, '[post checks] report only: does not decide the run')
                for (const line of postChecks) appendLog(dir, line)
            }
        } catch {
            // No worker log yet (or it went away): the copy is not the reading, so its absence is not a problem.
        }        if (at() !== tip) throw new Error('the measuring tree moved while the layer ran, so the reading is not about the tip')

        // ---- the plan list this reading stands for
        // What the promotion read, said as a list and a count, so `job.json` can be checked against the
        // run it claims to summarise: the whole fast layer, not a selection. The run's own
        // `[tier] fast: N plan file(s)` is the other side of that check.
        const layerPlanList = await layerPlans(tree)
        const layerPlanCount = layerRunPlanCount(dir)
        const countMatchesRun = layerPlanCount === null ? null : layerPlanCount === layerPlanList.count
        updateJob(dir, {
            plans: { ...layerPlanList, layer_count: layerPlanCount, count_matches_run: countMatchesRun },
        })
        recordStep(dir, 'measure', {
            plans: layerPlanList,
            layer_count: layerPlanCount,
            count_matches_run: countMatchesRun,
            backends: values.backends,
            reading_source: 'layer run',
        })
        appendLog(
            dir,
            `[plans] ${layerPlanList.count} plan file(s) in the whole fast layer${layerPlanCount === null ? ', not compared with a run this job started' : countMatchesRun ? `, the run printed ${layerPlanCount}` : `, but the run printed ${layerPlanCount}`}`,
        )

        const judged = await judgeAndRecord({ config, repo, tree, dir, tip, children, values, setPhase, reading, backendsRead, layerPlanList, layer, summaryFile, hostName, compiled: (needed) => (needed ? startCompile() : compiling) })
        const { verdict, wouldPublish, willPublish, notCompiled, developBefore, promotion, out, files, blocked } = judged

        // ---- publish
        // Ends like a publish that failed: the reading stands, and `publish --job` takes it from here.
        let publishFailure = wouldPublish && notCompiled ? new Error(notCompiled) : null
        if (willPublish) {
            setPhase('publish')
            try {
                await publish({ config, repo, tip, dir, out, names: files, promotion, recordBranch: `record/promotion-${promotion}-${tip.slice(0, 12)}`, children, values, setPhase, developBefore })
            } catch (error) {
                // The measurement and the verdict are complete; only the publish did not happen. The job
                // ends `done` and carries the publish's failure beside them, so `publish --job` can push
                // the reading it already has.
                publishFailure = error
            }
        }
        clearInterval(beat)
        const final = readJob(dir)
        if (publishFailure) {
            appendLog(dir, `[publish-error] ${publishFailure.message}`)
            if (!TERMINAL.has(final.phase)) {
                children.killAll()
                cleanupRemote(dir, final)
                updateJob(dir, { phase: 'done', endedAt: new Date().toISOString(), children: [], publishError: { message: publishFailure.message, at: new Date().toISOString() } })
            }
        } else if (!TERMINAL.has(final.phase)) {
            updateJob(dir, { phase: 'done', endedAt: new Date().toISOString(), children: [] })
        }
        ended = true
        releaseLock(lockDir, id)
        appendLog(dir, `[done] ${verdict}`)
        process.exit(publishFailure ? 2 : blocked ? 1 : 0)
    } catch (error) {
        clearInterval(beat)
        appendLog(dir, `[error] ${error.message}`)
        abnormal(error.message)
        updateJob(dir, { error: error.message })
        process.exit(2)
    }
}

/**
 * The remote's develop as this repository knows it (fetched first unless the job says not to), or
 * null when it has none.
 */
function remoteDevelop(config, repo) {
    if (config.fetch) git(repo, ['fetch', '--quiet', config.remote, config.develop], { allowFailure: true })
    return git(repo, ['rev-parse', '--verify', `${config.remote}/${config.develop}^{commit}`], { allowFailure: true })
}

/** Why pushing `tip` over `developBefore` would not be a fast-forward, or null when it would be. */
function notFastForward(config, repo, developBefore, tip) {
    if (!developBefore || git(repo, ['merge-base', '--is-ancestor', developBefore, tip], { allowFailure: true }) !== null) return null
    return `${config.remote}/${config.develop} (${developBefore.slice(0, 9)}) is not an ancestor of the measured commit ${tip.slice(0, 12)}, so the publish would not be a fast-forward`
}

/**
 * Starts the independent daily-all script after a successful publish. It is detached with its own log
 * under the job directory and is never awaited: a script that is not there, or cannot start, writes
 * one line to the job log and leaves the publication exactly as it was.
 */
function startDailyAll({ config, dir, repo, tip }) {
    // An older job's config predates the hook: undefined means the default, and only an explicit empty
    // string turns it off.
    const template = config.dailyAllCommand === undefined ? DEFAULT_DAILY_ALL : config.dailyAllCommand
    if (!template) return
    try {
        if (!template.trim()) throw new Error('the daily-all command is empty')
        const logFile = path.join(dir, 'daily-all.log')
        const fd = fs.openSync(logFile, 'a')
        // The detached process is this script, and it starts the command as an ordinary child: on
        // Windows a detached process has no console, and a PowerShell started that way ends at once
        // without running its script, printing nothing and failing nothing.
        const child = spawn(process.execPath, [SCRIPT, 'run-daily-all', dir, tip, repo], {
            cwd: repo,
            env: process.env,
            detached: true,
            stdio: ['ignore', fd, fd],
            windowsHide: true,
        })
        child.on('error', (error) => appendLog(dir, `[daily-all] could not start: ${error.message}`))
        child.unref()
        fs.closeSync(fd)
        appendLog(dir, `[daily-all] started after publish of ${tip.slice(0, 12)}; its output is in ${logFile}`)
    } catch (error) {
        appendLog(dir, `[daily-all] could not start: ${error.message}`)
    }
}

/**
 * The detached half of `startDailyAll`: puts the reading's own tree at `tip`, runs the command with
 * this process's output, which is the log, and writes there how it ended, since the worker that
 * started it is gone by then. The reading outlives the job that started it, so it does not run in the
 * measuring tree: the next job moves that tree to its own commit, and ends and drops what runs there
 * when it fails. One reading at a time holds the tree; a publish that finds it held starts none.
 */
function runDailyAll([dir, tip, repo]) {
    const job = readJob(dir)
    const { config } = job
    const tree = job.paths.dailyTree ?? path.join(job.paths.root, 'tree-daily')
    const lock = path.join(job.paths.root, 'daily-lock')
    const got = acquireLock(lock, { jobId: job.id, pid: process.pid, start: startTimeOf(process.pid) }, mayStillRun)
    if (!got.ok) {
        console.log(`[daily-all] not started: the reading of job ${got.holder?.jobId ?? '(unknown)'} is still running`)
        return
    }
    try {
        const run = (command, options = {}) => {
            const [program, ...args] = splitCommand(command)
            const done = spawnSync(program, args, { stdio: 'inherit', windowsHide: true, ...options })
            if (done.error) throw done.error
            return done
        }
        if (!fs.existsSync(path.join(tree, '.git'))) {
            const made = run(fill(config.treeMaker, { repo, tree, sha: tip }), { cwd: repo, timeout: config.shortTimeout * 1000 })
            if (made.status !== 0) throw new Error(`the tree ${tree} could not be made: the tree-maker exited ${made.status ?? made.signal}`)
        }
        git(tree, ['checkout', '--quiet', '--detach', '--force', tip])
        git(tree, ['clean', '-fdq'])
        const template = config.dailyAllCommand ?? DEFAULT_DAILY_ALL
        const ended = run(fill(template, { readingTree: tree, sha: tip, tip, dir, repo, remote: config.remote, develop: config.develop, jobs: config.jobs }), { cwd: tree })
        console.log(`[daily-all] ended with exit ${ended.status ?? ended.signal}`)
        process.exitCode = ended.status ?? 1
    } catch (error) {
        console.log(`[daily-all] could not start: ${error.message}`)
        process.exitCode = 1
    } finally {
        releaseLock(lock, job.id)
    }
}

/**
 * Publishes exactly `tip`. The push hook reads the promotion record from the tree it runs in, and a
 * record cannot be inside the commit it names, so the records are committed on top of the tip in the
 * publish tree and what is pushed is the tip itself, not that commit. `developBefore` is the remote
 * develop the push is a fast-forward of. `how` is added to the `published` entry of the job.
 */
async function publish({ config, repo, tip, dir, out, names, promotion, recordBranch, children, values, setPhase, developBefore, how = {} }) {
    const refused = notFastForward(config, repo, developBefore, tip)
    if (refused) throw new Error(refused)
    const tree = publishTreeOf(config, repo, dir)
    if (!fs.existsSync(path.join(tree, '.git'))) {
        setPhase('publish-tree')
        await makeTree({ config, children, dir, repo, tree, sha: tip, what: 'publish' })
        setPhase('publish')
    }
    // The publish checks out the tip in its tree. A main checkout -- a `.git` directory rather than
    // the `.git` file a linked worktree has -- is where a person works, and its HEAD is not the
    // promotion's to move: the publish runs only in a worktree made for it. The same questions `start`
    // asks before measuring are asked again here, because the tree can be taken between the two.
    const why = publishTreeRefusal(tree)
    if (why) throw new Error(why)
    git(tree, ['checkout', '--quiet', '--detach', tip])
    const reportsDir = path.join(tree, config.reports)
    fs.mkdirSync(reportsDir, { recursive: true })
    // The per-case times are a reading, not a record: they are committed above the records commit, on
    // the record branch, so the tree a comparison checks out carries two files per promotion and not
    // eight thousand lines. Only the landing names go into the commit that reaches `integration`.
    const durationsName = names.find((name) => DURATIONS_NAME.test(name)) || null
    for (const name of names) {
        if (name === durationsName) continue
        fs.copyFileSync(path.join(out, name), path.join(reportsDir, name))
    }
    // The retention rule for promotion records is the publish's, not a person's: the last three
    // promotions' records are kept -- this one and the two before it. It is applied here, with this
    // publish's own records already in the tree and before the commit that carries them, so the set
    // that goes leaves in that commit. A deletion made after the records are landed is a change no
    // commit carries, and the next checkout of this tree hands the file back.
    //
    // A publish that fails after this point leaves the repository's records alone: the commit that
    // holds the deletion is the one that is never pushed. A record that cannot be removed is said, not
    // thrown -- the promotion has happened and is not undone by a file it did not need to keep. Files
    // only: the one git operation is the commit that already carries these records.
    let retired = []
    try {
        retired = dropOldPromotionRecords(reportsDir, promotion).dropped
    } catch (error) {
        appendLog(dir, `[retention] the promotion records older than the kept three were not dropped: ${error.message}`)
    }
    git(tree, ['add', '--', config.reports])
    git(tree, ['-c', 'commit.gpgsign=false', 'commit', '--quiet', '-m', `promotion ${promotion}: records of the whole fast layer on ${tip.slice(0, 12)}`])
    const recordCommit = git(tree, ['rev-parse', 'HEAD'])
    // The branch names the commit it measured as well as the number, so a second promotion that
    // takes the same number leaves a branch of its own and nothing has to be pushed over another.
    // The reading's per-case times go on the record branch and nowhere else: this commit is above the
    // one that lands, so a records-only merge onto `integration` never carries them, and
    // `previousPromotion` reads them from the branch. A branch that cannot be written is said, not
    // thrown: the records have already landed and the promotion is not undone by a reading.
    let durationsCommit = null
    if (durationsName) {
        try {
            // The commit is made with plumbing, from the text in the run's own records directory: the
            // table is never copied into this worktree, so a failure here cannot leave eight thousand
            // lines where a later `git add -A` would carry them into the tree that lands.
            durationsCommit = commitDurationsOnBranch({
                worktree: tree,
                base: recordCommit,
                reportPath: path.posix.join(config.reports, durationsName),
                text: fs.readFileSync(path.join(out, durationsName), 'utf8'),
                message: `promotion ${promotion}: the per-case times of the reading on ${tip.slice(0, 12)}`,
            })
        } catch (error) {
            appendLog(dir, `[publish] ${durationsName} was not committed on ${recordBranch}: ${error.message}`)
        }
    }
    git(repo, ['branch', '-f', recordBranch, durationsCommit || recordCommit])
    appendLog(dir, `[publish] records committed as ${recordCommit.slice(0, 12)} on ${recordBranch}; publishing ${tip}`)
    // The worker runs detached and without a console, so an ssh that wants to ask anything (a
    // passphrase, a host key) cannot, and what it would have said goes to a console nobody has: the
    // push then fails with git's one line and no reason. BatchMode makes ssh refuse instead of ask,
    // on its own stderr, which the worker log keeps; a caller's own GIT_SSH_COMMAND is left alone.
    // BatchMode is added to the ssh the tree would use anyway: GIT_SSH_COMMAND outranks
    // core.sshCommand, so a bare 'ssh' here would replace the configured client, and with it the key
    // or agent only that client reaches -- the push would then fail although a fetch from the same
    // tree succeeds.
    // git's own trace of the push goes to a file beside the job: a push that fails after the hook has
    // said "allowed" prints only "failed to push some refs", and the trace is where the step that
    // failed (the transport, the remote's answer, a child's exit) is written down.
    // The second trace records every child git starts (the hook among them) with the code or signal
    // it ended with: the first one stops at the hook's shell and cannot say how the hook ended.
    const tracePath = path.join(dir, 'publish.trace')
    const exitsPath = path.join(dir, 'publish.exits')
    // The publish runs with no one at the keyboard: a credential helper that wants to ask (a password
    // prompt, a browser sign-in) must fail at once with its reason rather than wait for the time limit
    // with nothing in the log.
    const publishEnv = {
        ...process.env,
        GIT_SSH_COMMAND: process.env.GIT_SSH_COMMAND || publishSshCommand(tree),
        GIT_TERMINAL_PROMPT: '0',
        GCM_INTERACTIVE: 'never',
        GIT_TRACE: tracePath,
        GIT_TRACE2: exitsPath,
    }
    const logPath = path.join(dir, 'worker.log')
    const logStart = fs.existsSync(logPath) ? fs.statSync(logPath).size : 0
    const run = await children.run(fill(config.publishCommand, { ...values, worktree: tree, sha: tip }), { label: 'publish', cwd: tree, env: publishEnv, limitSeconds: config.shortTimeout })
    if (run.error || run.code !== 0) {
        // The failure names what the push itself printed, so the reason is in the error and not only
        // in a log the reader has to know to open. The tail is long enough to hold the hook's lines
        // and the remote's `remote:` lines after them: a protected branch refuses in those, and a
        // short tail showed only the hook and git's closing line, which reads as the hook's refusal.
        let said = ''
        try {
            said = fs.readFileSync(logPath, 'utf8').slice(logStart).trim().split(/\r?\n/).slice(-40).join('\n   ')
        } catch {
            said = ''
        }
        let traced = ''
        try {
            traced = fs.readFileSync(tracePath, 'utf8').trim().split(/\r?\n/).slice(-20).join('\n   ')
        } catch {
            traced = ''
        }
        let exits = ''
        try {
            exits = fs
                .readFileSync(exitsPath, 'utf8')
                .split(/\r?\n/)
                .filter((line) => /child_exit|signal|exit/.test(line))
                .slice(-12)
                .join('\n   ')
        } catch {
            exits = ''
        }
        // The environment the worker ran the push in, for the keys that decide which shell and which
        // node a hook gets: a push that passes from a console and fails here differs in one of them.
        const environmentPath = path.join(dir, 'publish.environment')
        const environment = ['PATH', 'HOME', 'USERPROFILE', 'MSYSTEM', 'SHELL', 'NODE_OPTIONS']
            .map((key) => `${key}=${process.env[key] ?? '(unset)'}`)
            .join('\n')
        try {
            fs.writeFileSync(environmentPath, environment + '\n')
        } catch {
            // The error below still says what the push printed; the environment file is the extra.
        }
        const identity = remoteIdentity(tree, config.remote, { ...publishEnv, GIT_TRACE: '', GIT_TRACE2: '' })
        throw new Error(
            `the publish command ${run.error ? `could not run: ${run.error.message}` : `exited ${run.code}`}` +
                `${identity ? `; it pushed as: ${identity}` : ''}${said ? `; it printed:\n   ${said}` : ''}` +
                `${traced ? `\n  git's trace (${tracePath}) ends:\n   ${traced}` : ''}` +
                `${exits ? `\n  the children git started ended (${exitsPath}):\n   ${exits}` : ''}` +
                `\n  the worker's environment is in ${environmentPath}`,
        )
    }
    // The develop the push actually left behind, read from the remote and compared with the measured
    // commit: the record says which commit was measured and this says where the branch now is, and a
    // publish command that answers success without moving develop is not a publish. There is no switch
    // that asks for the comparison to be skipped -- a promotion judged against a develop that is not
    // the commit it measured is the next reader's wrong table -- and the answer is left out of the
    // record only when it cannot be had: an empty or unreadable answer is not a develop tip, and
    // writing a guess here is worse than writing nothing.
    const developListed = git(repo, ['ls-remote', config.remote, `refs/heads/${config.develop}`], { allowFailure: true }) || ''
    const developTip = developListed.split(/\s+/)[0] || ''
    const pushedDevelop = /^[0-9a-f]{40}$/.test(developTip) ? developTip : null
    if (developTip !== tip) throw new Error(`after the publish ${config.remote}/${config.develop} is ${developTip || 'unreadable'}, not the measured ${tip}`)
    if (pushedDevelop) appendLog(dir, `[publish] ${config.remote}/${config.develop} is ${pushedDevelop}`)
    // Past this point develop has moved and nothing below can undo that, so nothing below may throw the
    // publish away: a step that runs past its limit (where `children.run` rejects) is a failed step,
    // said like any other, and the steps after it still run.
    const settled = (line, options) => children.run(line, options).catch((error) => ({ code: null, signal: null, error }))
    // The record is what the next merge and the next promotion compare against, and they find it in
    // the tree they read: a record left on a local branch is a promotion the next comparison never
    // hears of, and every batch after it is held to an older table. The branch goes to the remote with
    // the publish, for the merge seat to land on integration as a records-only merge; a failure here
    // does not undo the publish, and is said, not swallowed.
    const recordPush = await settled(`git -C "${repo}" push ${config.remote} ${recordBranch}:refs/heads/${recordBranch}`, { label: 'publish-record', cwd: tree, env: publishEnv, limitSeconds: config.shortTimeout })
    if (recordPush.error || recordPush.code !== 0) {
        appendLog(dir, `[publish] develop is ${tip.slice(0, 12)}, but the record branch ${recordBranch} did not reach ${config.remote}: push it by hand and land it on integration`)
    } else {
        appendLog(dir, `[publish] record branch ${recordBranch} pushed; land it on integration as a records-only merge`)
    }
    // The number goes onto develop with the promotion: the tag is read by the next promotion as the
    // last number develop took, so it cannot be derived from records that have not arrived yet. It is
    // written after the develop push, so it can only name a commit develop carries; a tag that does not
    // reach the remote is said, not swallowed, because the next promotion would then count from the
    // reports directory and could take a number this one already used.
    const tag = `promotion/${promotion}`
    git(repo, ['tag', '-f', tag, tip])
    // One small ref, so it is tried again: a remote that closes the connection mid-push leaves the push
    // hanging until its limit, and one more try usually goes through. Three tries, two minutes each.
    const tagLimit = Math.min(config.shortTimeout, 120)
    let tagPush = null
    for (let attempt = 1; attempt <= 3; attempt += 1) {
        tagPush = await settled(`git -C "${repo}" push ${config.remote} refs/tags/${tag}`, { label: 'publish-tag', cwd: tree, env: publishEnv, limitSeconds: tagLimit })
        if (!tagPush.error && tagPush.code === 0) break
        appendLog(dir, `[publish] the tag push, try ${attempt} of 3: ${tagPush.error ? tagPush.error.message : `exited ${tagPush.code}`}`)
    }
    const tagged = !tagPush.error && tagPush.code === 0
    if (tagged) {
        appendLog(dir, `[publish] ${tag} names ${tip.slice(0, 12)} on ${config.remote}; the next promotion counts from it`)
    } else {
        appendLog(dir, `[publish] develop is ${tip.slice(0, 12)}, but the tag ${tag} did not reach ${config.remote}: push it by hand, or the next promotion counts from the reports directory`)
    }
    // The records land on integration with the promotion, not after it. They are committed above the
    // measured tip, so a records-only merge whose first parent is integration's tip is exactly the
    // arrival the push hook asks for: one merge, on the tip it landed on, changing nothing the build
    // reads. That tip moves while a promotion publishes -- the merge seats land batches -- so the tip is
    // fetched again before every attempt and the merge is made on it; five attempts, then the record
    // branch is left standing for the merge seat and it is said, not thrown: the promotion itself has
    // already happened by this point and cannot be undone.
    const landing = await landRecords({
        recordBranch,
        promotion,
        remote: config.remote,
        measuredTip: tip,
        readIntegration: async () => {
            git(repo, ['fetch', '--quiet', config.remote, 'integration'], { allowFailure: true })
            const read = git(repo, ['rev-parse', '--verify', '--quiet', `${config.remote}/integration^{commit}`], { allowFailure: true })
            if (!read || !/^[0-9a-f]{40}$/.test(read)) return null
            // A merge on a tip that does not carry the measured commit would bring the promotion itself
            // into integration; that arrival needs a build record and is the merge seat's to make (see
            // `scripts/lib/records-landing.mjs`).
            const carries = spawnSync('git', ['-C', repo, 'merge-base', '--is-ancestor', tip, read], { encoding: 'utf8' }).status === 0
            return { tip: read, carries }
        },
        mergeOnto: (on) => mergeRecordsOntoTip({ tree, on, recordCommit, recordBranch, reports: config.reports }),
        push: (sha) =>
            settled(`git -C "${tree}" push ${config.remote} ${sha}:refs/heads/integration`, {
                label: 'publish-records',
                cwd: tree,
                env: publishEnv,
                limitSeconds: config.shortTimeout,
            }),
        log: (line) => appendLog(dir, line),
    })
    // Forced: a job that ended before its publish (see `publishLater`) is past the phase guard.
    // `pushedDevelop` is the develop the push left behind, and it is written only here, after the
    // push succeeded: a job that did not publish carries no such field, so the field never means
    // "the last place a push was tried".
    updateJob(
        dir,
        {
            published: {
                sha: tip,
                recordCommit,
                recordBranch,
                durationsCommit: durationsCommit || null,
                recordPushed: !recordPush.error && recordPush.code === 0,
                promotionTag: tagged ? tag : null,
                recordOnIntegration: landing.landed,
                ...how,
            },
            ...(pushedDevelop ? { pushedDevelop } : {}),
        },
        { force: true },
    )
    // Said only once the publish has happened: the commit that carries the deletion is the one that
    // just landed, so a line here is a deletion the tree will see, not one a tree dropped on the floor.
    for (const number of retired) appendLog(dir, `retention: dropped promotion ${number} (${RETENTION_KEEP} kept)`)
    // The daily whole-tree reading follows a published promotion, in its own detached run: this hook is
    // after the publication is complete, and nothing it does can change the verdict or the exit code.
    startDailyAll({ config, dir, repo, tip })
}

/**
 * The records-only merge for `integration` lives in `scripts/lib/records-landing.mjs` beside the
 * landing that drives it (`mergeRecordsOntoTip`): one place that makes the arrival, and the place
 * the test drives on a repository without a remote. It takes the record and the red list and no
 * per-case times -- see that function for what the merge refuses.
 */

// ---------------------------------------------------------------- publish later

/**
 * The exit code the job's layer ran to, read from its own log -- the file the post-check copy below
 * reads too. `publish --job` publishes a reading taken earlier, so the layer's exit code is not a
 * variable of this process: the job recorded it as `[layer] exit N` when it measured. A job whose log
 * is gone (or never reached the layer) answers null, and the verdict then says nothing about it.
 */
function loggedLayerExit(dir) {
    try {
        const lines = fs
            .readFileSync(path.join(dir, 'worker.log'), 'utf8')
            .split('\n')
            .map((line) => line.trim())
            .filter((line) => /^\[layer\] exit \d+$/.test(line))
        const last = lines[lines.length - 1]
        return last ? Number(last.slice('[layer] exit '.length)) : null
    } catch {
        return null
    }
}

/**
 * Whether the job's measurement and verdict are complete: `done`, or `failed` in the publish itself
 * (a job whose worker recorded the publish failure as the job's failure) with a verdict and records.
 */
function measurementComplete(job) {
    if (job.phase === 'done') return true
    return job.phase === 'failed' && /^publish/.test(job.failedPhase || '') && Boolean(job.verdict) && (job.files || []).length > 0
}

/**
 * The publish step of a finished job that was started without --publish, on the reading it already
 * has, including a job whose own publish failed after the measurement (its `publishError`). It
 * publishes only what `start --publish` would have published, so it refuses what that would
 * have refused (a reading that is not complete or not of the whole layer, another tier than the
 * previous promotion's, a new red, a develop that is not an ancestor of the measured commit) and a
 * job that already published. A failed publish is written to the job as `publishError`; a published
 * one clears it. The promotion lock is held while it publishes.
 */
async function publishLater(flags) {
    const repoHere = path.resolve(flags.repo || SCRIPT_REPO)
    const root = stateRootOf(flags, repoHere)
    if (!flags.job) fail(2, 'publish needs --job <id>')
    const id = flags.job
    const dir = jobDirOf(root, id)
    const lockDir = path.join(root, 'lock')
    const refuse = (why) => fail(2, `job ${id} is not published: ${why}`)
    if (!reap(root, id)) fail(2, `no job '${id}' under ${root}`)
    // The lock is the running job's own while it runs; a job that is not finished is refused first.
    const early = readJob(dir)
    if (!measurementComplete(early)) refuse(`it is not finished (phase ${early.phase}${early.ended ? `: the worker was ended by ${early.ended.signal} in phase ${early.ended.phase}` : ''})`)

    const busy = (holder) => fail(3, `a promotion is running (${holder?.jobId ?? 'its lock is being taken'}): node scripts/promote.mjs status ${holder?.jobId ?? ''}`.trim())
    // Compiled before the lock is taken, because it takes as long as a build: the lock is for the push.
    if (!early.published && (early.newCrashes || []).length === 0 && compileRefusal(early.config, early.compile)) {
        const holder = lockOwner(lockDir)
        if (holder && holderAlive(root)(holder)) busy(holder)
        say(`compile-checking ${early.tip.slice(0, 12)} before it is published`)
        await compileCheck({ config: early.config, children: new Children(dir), dir, repo: early.config.repo, tree: early.paths.compileTree, tip: early.tip })
    }

    const got = acquireLock(lockDir, { jobId: id, pid: process.pid, start: startTimeOf(process.pid) }, holderAlive(root))
    if (!got.ok) busy(got.holder)

    let outcome = null
    let recordFile = null
    let recordText = null
    // Read under the lock (another publish may have finished since the read above), and declared here
    // rather than inside the `try`: the verdict prints below ask the job what it already published, and
    // a `const` inside the block is not visible there.
    let job = null
    try {
        job = readJob(dir)
        const { config, tip } = job
        const repo = config.repo
        const recordPath = (job.files || []).find((file) => file.endsWith('.record.json'))
        let record = null
        try {
            recordText = fs.readFileSync(recordPath, 'utf8')
            record = JSON.parse(recordText)
            recordFile = recordPath
        } catch {
            record = null
        }
        const measuredNew = job.newReds || []
        // The measurement judged its reds against the card table of the tip it measured, which cannot
        // hold the card written after that reading. The publish reads the same table on the integration
        // tip it is about to build on, so a card written since the reading counts here, and the sha it
        // was read at is written into the record: whether a red had a card, and where that card was
        // read, are both checkable afterwards.
        let unaccepted = measuredNew
        let cardsReadAt = null
        let publishCardJudgement = null
        let cardsError = null
        // Read even when the measurement found no new red: the record then still says which card table
        // the publish stood on, with an empty judgement, rather than a null nobody can check.
        {
            const read = cardsAtPublish(config, repo, dir)
            // A table that cannot be read refuses only a publish that needed it: with no new red there is
            // nothing for a card to answer, and the record says the read failed instead.
            if (read.error) {
                if (measuredNew.length > 0) cardsError = read.error
                else publishCardJudgement = { read_error: read.error }
            }
            else {
                cardsReadAt = read.sha
                const caseRunner = await import('../test/tools/run-tests.mjs')
                // The baseline this publish is judged against, for the rows it leaves standing. One that
                // cannot be read leaves no row standing on it: the reds then need a card written since.
                let baseline
                try {
                    baseline = previousPromotion(repo, config.reportsRef || tip, config.reports, {
                        remote: config.remote,
                        reading: record ? backendsOfRecord(record) : undefined,
                    })
                } catch {
                    baseline = null
                }
                const cardOfCase = cardsByCase(
                    baseline ? cardsStanding(repo, read.rows, baseline, config.reports, dir, caseRunner.isBackEndName) : [],
                    caseRunner.isBackEndName,
                )
                // The job names a red the way a record reads it (`plan test`), and the card functions
                // take the key a table is written with (`plan<TAB>test`): one conversion, once, here.
                const measured = measuredNew.map((one) => String(one).replace(' ', '\t'))
                const sayKey = (key) => String(key).replace('\t', ' ')
                const judged = knownByCardOf(measured.slice().sort(), cardOfCase, caseRunner.isBackEndName)
                for (const row of judged.knownByCard) {
                    appendLog(dir, `[card] publish: ${sayKey(row.case)}: known by the card ${row.card} read at ${read.sha.slice(0, 12)}`)
                }
                appendLog(
                    dir,
                    `[card] publish: ${measured.length - judged.newReds.length} of ${measured.length} new red(s) owned by a card read at ${read.sha.slice(0, 12)}; ${judged.newReds.length} unowned`,
                )
                unaccepted = judged.newReds.map(sayKey)
                // The record carries this judgement beside the measurement's own `known_by_card`: that one was
                // read before a card written since the reading existed, this one is what the publish went by.
                publishCardJudgement = {
                    read_at: read.sha,
                    known_by_card: judged.knownByCard.map((row) => ({ ...row, case: sayKey(row.case) })),
                    unowned: unaccepted,
                }
            }
        }
        let previous = null
        if (record) {
            try {
                previous = previousPromotion(repo, config.reportsRef || tip, config.reports, {
                    remote: config.remote,
                    log: (line) => appendLog(dir, line),
                    reading: backendsOfRecord(record),
                })
            } catch (error) {
                previous = { error: error.message }
            }
        }
        const developBefore = remoteDevelop(config, repo)
        // A publish that says nothing about the cases excused twice is the one thing this path must
        // not do: the publish is not blocked (a window nobody could find is not a red), but the
        // record carries the section and the sentence is printed here, so the push is never silent
        // about them. When the reading was taken before this rule existed, the section is written
        // into the record now, from the job's own account of the comparison.
        const twiceBacklog =
            record?.not_judgeable_twice && record.not_judgeable_twice.count > 0
                ? record.not_judgeable_twice
                : job?.notJudgeableTwice && job.notJudgeableTwice.count > 0
                  ? job.notJudgeableTwice
                  : null
        if (twiceBacklog) {
            if (record && !record.not_judgeable_twice) record.not_judgeable_twice = twiceBacklog
            const said =
                twiceBacklog.sentence ||
                `[not-judgeable-twice] ${twiceBacklog.count} case(s) excused as not comparable twice and not read in a comparable window here: ` +
                    `${(twiceBacklog.names || []).join(', ')} -- listed in the record, and not exempt a third time.`
            say(said)
            appendLog(dir, said)
        }
        const notWhole = !record || record.kind !== 'promotion' || record.tip !== tip || record.scope !== WHOLE_SCOPE || !(record.readings?.total > 0) || !record.tier
        const why =
            job.published ? `it already published ${job.published.sha.slice(0, 12)}`
            : notWhole ? 'its reading is not a complete reading of the whole fast layer (no usable promotion record)'
            : cardsError ? cardsError
            : (job.newCrashes || []).length > 0 ? `it found ${job.newCrashes.length} new crash(es), which no card answers for: ${job.newCrashes.join(', ')}`
            : unaccepted.length > 0 ? `it found ${unaccepted.length} new red(s), and no card on the integration tip it would build on owns ${unaccepted.join(', ')}`
            : compileRefusal(config, job.compile) ? compileRefusal(config, job.compile)
            : previous.error ? previous.error
            : previous.n > 0 && layerChange(previous, record.tier).refusal ? layerChange(previous, record.tier).refusal
            : notFastForward(config, repo, developBefore, tip)
        if (why) {
            outcome = { refused: why }
        } else {
            const out = path.dirname(recordPath)
            const names = job.files.map((file) => path.basename(file))
            fs.writeFileSync(
                recordPath,
                JSON.stringify({ ...record, ...(job.compile ? { compile: job.compile } : {}), ...publishRecordFields({ config, tip, developBefore, cardsReadAt, cardJudgement: publishCardJudgement, publishedBy: 'promote.mjs publish, after the measurement' }) }, null, 2) + '\n',
            )
            const children = new Children(dir)
            const values = { worktree: job.paths.tree, readingTree: job.paths.tree, tip, jobs: config.jobs, repo, remote: config.remote, develop: config.develop, sha: tip }
            const setPhase = (phase) => appendLog(dir, `[publish] ${phase}`)
            try {
                await publish({
                    config, repo, tip, dir, out, names, promotion: record.promotion, recordBranch: `record/promotion-${record.promotion}-${tip.slice(0, 12)}`, children, values, setPhase, developBefore,
                    how: { later: true, by: 'promote.mjs publish' },
                })
                const layerExit = loggedLayerExit(dir)
                if (layerExit !== null && layerExit !== 0) {
                    // Green and red have separate sources, and this is the one place they can look
                    // like one: the layer exited non-zero (some case red) and the promotion still
                    // publishes because the reds are accounted for. Say which came from where.
                    say(`[verdict] layer exit ${layerExit}, verdict from the summary (the cases the summary names red are accounted for)`)
                }
                if (record.readings?.known_names?.length > 0) say(knownNamesLine(record.readings.known_names))
                say(`[verdict] published ${tip.slice(0, 12)} to ${config.remote}/${config.develop} (job ${id}, promotion ${record.promotion})`)
                outcome = { published: tip, record: record.promotion }
                const settled = readJob(dir)
                updateJob(dir, { phase: 'done', failedPhase: undefined, error: undefined, publishError: undefined, ...(settled.endedAt ? {} : { endedAt: new Date().toISOString() }) }, { force: true })
            } catch (error) {
                fs.writeFileSync(recordPath, recordText)
                throw error
            }
        }
    } catch (error) {
        outcome = { failed: error.message }
        updateJob(dir, { publishError: { message: error.message, at: new Date().toISOString() } }, { force: true })
    } finally {
        releaseLock(lockDir, id)
    }
    if (outcome.refused) {
        say(`[verdict] refused: ${outcome.refused}`)
        refuse(outcome.refused)
    }
    if (job?.published) say(`[verdict] nothing to publish (already published ${job.published.sha.slice(0, 12)})`)
    if (outcome.failed) fail(2, `job ${id} is not published: ${outcome.failed}`)
    say(`[verdict] published ${outcome.published.slice(0, 12)} to develop (job ${id}, promotion ${outcome.record})`)
    say(`published ${outcome.published.slice(0, 12)} to develop from job ${id} (promotion ${outcome.record})`)
}

/**
 * The card table of the measured tip: every statement of which case a work item owns. The newest table
 * in the reports directory is read -- it is the one place a card is written -- and a row it cannot read
 * is said out loud, because a card silently dropped is a card the promotion would count as a new red.
 */
function promotionCardRows(repo, tip, dir, reports) {
    const read = cardTableOn((args) => git(repo, args, { allowFailure: true }), tip, reports)
    if (read.status === 'no-table') {
        appendLog(dir, `[card] the card table read at ${String(tip).slice(0, 12)}: ${reports} holds no card table`)
    }
    if (read.status !== 'ok') return []
    for (const why of read.refused) appendLog(dir, `[card] ${read.file} refused: ${why}`)
    appendLog(dir, `[card] the card table read at ${String(tip).slice(0, 12)}: ${reports}/${read.file}, ${read.rows.length} statement(s)`)
    return read.rows
}

/**
 * The rows that still answer for a red against the baseline promotion `previous` (`standingCards`):
 * the card table at the baseline's own tip says which statements were already written then.
 */
function cardsStanding(repo, rows, previous, reports, dir, isBackEnd) {
    const before = previous?.tip
        ? cardTableOn((args) => git(repo, args, { allowFailure: true }), previous.tip, reports)
        : null
    const { standing, spent } = standingCards(rows, {
        baselineReds: previous?.names,
        rowsAtBaseline: before?.status === 'ok' ? before.rows : null,
        isBackEnd,
    })
    if (spent.length > 0) {
        appendLog(
            dir,
            `[card] ${spent.length} statement(s) are spent: promotion ${previous.n} read their case green, so a red there is new`,
        )
    }
    return standing
}

/**
 * The fields a record gains when its tip is published, the same set from `start --publish` and from
 * `publish`: where develop was and where it went, which card table the publish went by and what it
 * judged from it (`cardsReadAt` and `cardJudgement` are null when no red needed a card), and which
 * entry point published.
 */
function publishRecordFields({ config, tip, developBefore, cardsReadAt, cardJudgement, publishedBy }) {
    return {
        cards_read_at: cardsReadAt,
        cards_at_publish: cardJudgement,
        pushed_as: config.develop,
        develop_before: developBefore,
        pushed_develop_sha: tip,
        published_by: publishedBy,
    }
}

/**
 * The card table at the integration tip a publish builds on, and the sha it was read at, or the
 * reason it could not be read. A card is written after the reading that finds the red, so the table
 * that answers "does anything own this red" on the publish is the one on the tip develop is about to
 * be built on, not the one the measured tree carried. The same table and the same reading as the
 * measurement uses: only the ref changes. A table that cannot be read is a refusal and not an empty
 * table -- counting every red as new because the table was missing would look like a card that was
 * never written.
 */
function cardsAtPublish(config, repo, dir) {
    const remote = config.remote || 'origin'
    const ref = `${remote}/integration`
    if (config.fetch) {
        const fetched = git(repo, ['fetch', '--quiet', remote, `integration:refs/remotes/${remote}/integration`], { allowFailure: true })
        if (fetched === null) return { error: `the card table at ${ref} could not be read: fetching integration from ${remote} failed` }
    }
    const sha = git(repo, ['rev-parse', '--verify', '--quiet', `${ref}^{commit}`], { allowFailure: true })
    if (!sha) return { error: `the card table at ${ref} could not be read: ${ref} names no commit here` }
    const read = cardTableOn((args) => git(repo, args, { allowFailure: true }), sha, config.reports)
    const where = `the card table at ${ref} (${sha.slice(0, 12)}) could not be read`
    if (read.status === 'no-reports') return { error: `${where}: it has no ${config.reports} directory` }
    if (read.status === 'no-table') return { error: `${where}: ${config.reports} holds no card table` }
    if (read.status === 'no-text') return { error: `${where}: ${config.reports}/${read.file} did not come back` }
    const { file, rows, refused } = read
    for (const why of refused) appendLog(dir, `[card] ${file} refused: ${why}`)
    appendLog(dir, `[card] the card table read on the publish at ${ref} ${sha.slice(0, 12)}: ${config.reports}/${file}, ${rows.length} statement(s)`)
    return { sha, rows, file }
}

// ---------------------------------------------------------------- the tag of a promotion

/**
 * The tag a promotion publishes, pushed again when the publish could not deliver it.
 *
 * `promotion/<n>` is the machine-readable record of which tip a promotion published: the next
 * promotion counts from it, so a tag that never arrived leaves the record stopping at the last one
 * that did. The publish tries it three times and says so when all three fail; pushing it by hand
 * would work and is not allowed, because a tag written outside this entry point is a record no
 * check saw.
 *
 * It is reentrant by reading the answer rather than remembering it. A tag already on the remote is
 * reported and nothing is pushed, so a second run of the same promotion changes no ref; a tag on
 * the remote that names another commit is a refusal and not something to force, because which tip
 * a promotion published is not this subcommand's to move.
 *
 * No lock is taken. The lock guards develop and the record branch; this writes one tag ref, whose
 * value comes from a record that is already written, and two runs of it converge on the same sha.
 */
function doTag(flags) {
    const repoHere = path.resolve(flags.repo || SCRIPT_REPO)
    let settings = null
    try {
        settings = localSettings(repoHere)
    } catch {
        settings = null
    }
    const repo = path.resolve(flags.repo || SCRIPT_REPO)
    const remote = flags.remote || (settings && settings.remote) || 'origin'
    const reports = flags.reports || (settings && settings.reports) || 'internal/reports'
    const reportsRef = flags['reports-ref'] || (settings && settings.reportsRef) || `${remote}/integration`
    let wanted = null
    let tip = null
    let whence = ''
    if (flags.job) {
        const root = stateRootOf(flags, repoHere)
        const id = flags.job
        const job = readJob(jobDirOf(root, id))
        if (!job) fail(2, `no job '${id}' under ${root}`)
        const recordPath = (job.files || []).find((file) => String(file).endsWith('.record.json'))
        let record = null
        try {
            record = recordPath ? JSON.parse(fs.readFileSync(recordPath, 'utf8')) : null
        } catch {
            record = null
        }
        if (record && record.promotion !== undefined && record.promotion !== null) wanted = String(record.promotion)
        if (record && typeof record.tip === 'string' && record.tip) {
            tip = record.tip
            whence = `job ${id}'s record`
        } else if (typeof job.tip === 'string' && job.tip) {
            tip = job.tip
            whence = `job ${id}`
        }
    } else if (flags.promotion) {
        wanted = String(flags.promotion)
    } else {
        fail(2, 'tag needs --job <id> or --promotion <n>')
    }
    if (!/^[1-9][0-9]*$/.test(String(wanted || ''))) {
        fail(2, `the promotion number could not be read (${wanted === null ? 'the job names none' : `'${wanted}'`}): pass --promotion <n>`)
    }
    const tag = `promotion/${wanted}`
    // The local tag first: it is what the publish wrote, and it outlives the job directory -- the
    // case this subcommand exists for is a promotion whose job is long gone and whose tag is not.
    const atLocal = git(repo, ['rev-parse', '--verify', '--quiet', `refs/tags/${tag}^{commit}`], { allowFailure: true })
    if (atLocal) {
        if (tip && tip !== atLocal) {
            fail(2, `the tag ${tag} here names ${atLocal.slice(0, 12)}, and ${whence} names ${tip.slice(0, 12)}: one of the two is not this promotion's tip, and this subcommand does not choose`)
        }
        if (!tip) {
            tip = atLocal
            whence = `this tree's tag ${tag}`
        }
    }
    // A promotion that has neither a tag nor a job still has its record, and the record says which
    // tip it was: read from the reports directory of the ref the settings name, never from a guess.
    if (!tip) {
        const listing = git(repo, ['ls-tree', '--name-only', `${reportsRef}:${reports}`], { allowFailure: true }) || ''
        const file = listing
            .split('\n')
            .map((line) => line.trim())
            .filter((line) => line.endsWith('.record.json') && line.includes(`-promotion-${wanted}.`))
            .sort()
            .pop()
        const text = file ? git(repo, ['show', `${reportsRef}:${reports}/${file}`], { allowFailure: true }) : null
        let record = null
        try {
            record = text ? JSON.parse(text) : null
        } catch {
            record = null
        }
        if (!record || typeof record.tip !== 'string' || !record.tip) {
            fail(2, `${tag} cannot be pushed: this tree has no such tag, and ${reportsRef} holds no ${reports}/*-promotion-${wanted}.record.json to read its tip from`)
        }
        tip = record.tip
        whence = `the record at ${reportsRef}`
    }
    const listed = git(repo, ['ls-remote', '--tags', remote, `refs/tags/${tag}`], { allowFailure: true })
    if (listed === null) fail(2, `${remote} could not be read: git ls-remote failed, so where ${tag} stands is unknown`)
    const atRemote = listed.split(/\s+/)[0] || ''
    if (atRemote === tip) {
        say(`tag ${tag}: already there (${tip.slice(0, 12)} on ${remote}); nothing pushed`)
        return
    }
    if (atRemote) {
        fail(2, `${tag} is on ${remote} at ${atRemote.slice(0, 12)}, and ${whence} names ${tip.slice(0, 12)}: a promotion's tag is not moved by this subcommand`)
    }
    if (!atLocal) {
        git(repo, ['tag', tag, tip])
        say(`tag ${tag}: created here at ${tip.slice(0, 12)} (${whence})`)
    }
    // The push is one ref, and its own hook reads it: the checks answer `nothing judged` for it and
    // the lines git prints are passed on as they are, so a refusal is read where it happened.
    const pushed = spawnSync('git', ['-C', repo, 'push', remote, `refs/tags/${tag}`], {
        encoding: 'utf8',
        maxBuffer: 64 * 1024 * 1024,
    })
    for (const line of `${pushed.stderr || ''}${pushed.stdout || ''}`.split(/\r?\n/).map((one) => one.trim())) {
        if (line) process.stderr.write(`${line}\n`)
    }
    if (pushed.status !== 0) {
        fail(1, `${tag} did not reach ${remote}: the push failed (${pushed.error ? pushed.error.message : `git exited ${pushed.status}`}); the lines above are its own`)
    }
    const after = git(repo, ['ls-remote', '--tags', remote, `refs/tags/${tag}`], { allowFailure: true }) || ''
    const now = after.split(/\s+/)[0] || ''
    if (now !== tip) {
        fail(1, `${tag} was pushed but ${remote} reads ${now ? now.slice(0, 12) : 'nothing'} for it, not ${tip.slice(0, 12)}`)
    }
    say(`tag ${tag}: ${tip.slice(0, 12)} is on ${remote}`)
}

// ---------------------------------------------------------------- dispatch

if (process.argv[1] && path.resolve(process.argv[1]) === SCRIPT) {
    const [command, ...rest] = process.argv.slice(2)
    // A command whose output a program reads (`status`, `cancel`) and the detached worker (started by a run that
    // passed this check) do not print the version line; `start`, `publish` and `tag` do, on standard output.
    if (command === 'run-daily-all') {
        // started by the worker with the job directory, the commit and the repository: none is a flag
        runDailyAll(rest)
        process.exit()
    }
    if (command === 'run') {
        // started by a checked `start`: the worker does not decide again
    } else {
        guardToolVersion({ tool: 'promote', scriptPath: SCRIPT, argv: rest, refuseCode: 2, stream: process.stdout, quiet: command === 'status' || command === 'cancel' })
    }
    const { positional, flags } = parseArgs(rest)
    if (command === 'start') await doStart(flags)
    else if (command === 'status') doStatus(flags, positional)
    else if (command === 'cancel') doCancel(flags, positional)
    else if (command === 'publish') await publishLater(flags)
    else if (command === 'tag') doTag(flags)
    else if (command === 'run') await runWorker(flags)
}
