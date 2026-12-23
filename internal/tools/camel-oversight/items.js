// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Work items as the repository records them (`internal/work/<id>/item.toml` and `history.md`), and
// everything computed from them: each item's branches against the integration and develop lines, how
// long it has stayed in its stage, and whether that overruns the stage's limit.
//
// This is the one implementation. `scripts/work.mjs` is a command-line shell around it and the
// oversight plugin calls it on every beat, so the two cannot disagree about what is overdue. It is
// loaded by the plugin from a copy of this single file, so it imports nothing but Node built-ins; for
// the same reason it carries its own reader for the part of TOML an `item.toml` uses (strings and
// arrays of strings) rather than importing the repository's parser from `test/tools`, which is not
// beside it when the plugin runs.
//
// Everything is asynchronous and takes its git runner as an argument: `git(args)` resolves with the
// trimmed standard output and rejects when git exits non-zero. A runner may also be synchronous.
//
// Who is working on an item is not stored in the item: it changes by the minute and lives in the
// plugin's binding table. `attachHands` joins the two.

import fs from 'node:fs'
import path from 'node:path'

export const STAGES = ['讨论', '设计', '开发', '合并', '验收', '完成', '搁置', '作废']
export const CLOSED = new Set(['完成', '作废'])
export const MINUTE = 60 * 1000
export const HOUR = 60 * MINUTE
export const DAY = 24 * HOUR
const WORK_DIR = 'internal/work'

// ---- reading item.toml ------------------------------------------------------------------------

// Where a value could not be read: the reader says what it could not take, and where it stands so the
// file, the line and the column can be named -- a broken file has to be findable, or the reader that
// named it has only moved the failure from a stack to a shrug.
class ReadError extends Error {
    constructor(message, offset) {
        super(message)
        this.offset = offset
    }
}

function readQuoted(text, start) {
    let out = ''
    let i = start + 1
    for (; i < text.length; i++) {
        const ch = text[i]
        if (ch === '\\') {
            const next = text[++i]
            out += next === 'n' ? '\n' : next === 't' ? '\t' : next
        } else if (ch === '"') {
            return { value: out, end: i + 1 }
        } else {
            out += ch
        }
    }
    throw new ReadError('unterminated string', start)
}

function readValue(text) {
    let i = 0
    const skip = () => {
        while (i < text.length && /\s/.test(text[i])) i++
    }
    skip()
    if (text[i] === '"') {
        const { value, end } = readQuoted(text, i)
        i = end
        skip()
        if (i < text.length && text[i] !== '#') throw new ReadError(`unexpected text after a string: ${text.slice(i)}`, i)
        return value
    }
    if (text[i] === '[') {
        i++
        const list = []
        for (;;) {
            skip()
            if (text[i] === ']') break
            if (text[i] !== '"') throw new ReadError(`an array here holds strings only: ${text.slice(i)}`, i)
            const { value, end } = readQuoted(text, i)
            list.push(value)
            i = end
            skip()
            if (text[i] === ',') i++
        }
        return list
    }
    throw new ReadError(`unsupported value: ${text}`, i)
}

/// The keys of an item.toml: `key = "string"` or `key = ["a", "b"]`, each on one line.
export function parseItemToml(text) {
    const data = {}
    const rows = text.split(/\r?\n/)
    for (let index = 0; index < rows.length; index++) {
        const raw = rows[index]
        const line = raw.trim()
        if (!line || line.startsWith('#')) continue
        const match = line.match(/^([A-Za-z0-9_-]+)\s*=\s*(.*)$/)
        // Where the reader stood, said in the file's own coordinates: the line, the column and the start
        // of that line, so the file that would not parse can be found and read.
        const place = (offset) => {
            const valueAt = match ? raw.indexOf(match[2]) : 0
            return { line: index + 1, column: Math.max(0, valueAt) + (offset || 0) + 1, excerpt: line.slice(0, 80) }
        }
        if (!match) {
            const said = new Error(`unsupported line: ${raw}`)
            Object.assign(said, place(0))
            throw said
        }
        try {
            data[match[1]] = readValue(match[2])
        } catch (error) {
            const said = new Error(error.message)
            Object.assign(said, place(error.offset))
            throw said
        }
    }
    return data
}

/// The entries of a history.md: `## <time> <who>：<kind>`; the kind follows the last colon.
export function historyEntries(history) {
    const entries = []
    for (const line of history.split(/\r?\n/)) {
        const match = line.match(/^##\s+(\S+)\s+(.*?)[：:]\s*(\S+)\s*$/)
        if (!match) continue
        const at = Date.parse(match[1])
        if (!Number.isNaN(at)) entries.push({ at, who: match[2], kind: match[3] })
    }
    return entries
}

// ---- where the files are read from ------------------------------------------------------------

/// Items as a git ref holds them. The directory is listed once for a source, and a file's text is kept by
/// its blob: of the hundred files the table reads, a reading fetches the few that changed.
/// A git that fails is not "no item": a ref that cannot be read, or a file that cannot, throws, and the
/// caller reports the reading as unreadable. Only a ref that exists and does not have the directory (or
/// the file) reads as empty (or null).
const heldTexts = new Map() // blob -> text
export function gitSource(git, ref) {
    let listing = null
    const files = () =>
        (listing ??= git(['ls-tree', '-r', '--full-tree', ref, '--', `${WORK_DIR}/`]).then((out) => {
            const found = new Map()
            for (const line of out.split('\n').filter(Boolean)) {
                const [entry, where] = line.split('\t')
                found.set(where.slice(WORK_DIR.length + 1), entry.split(' ')[2])
            }
            return found
        }))
    return {
        label: ref,
        async ids() {
            const dirs = [...(await files()).keys()].filter((name) => name.includes('/')).map((name) => name.split('/')[0])
            return [...new Set(dirs)].sort()
        },
        async read(id, file) {
            const blob = (await files()).get(`${id}/${file}`)
            if (!blob) return null
            if (!heldTexts.has(blob)) heldTexts.set(blob, await git(['cat-file', 'blob', blob]))
            return heldTexts.get(blob)
        },
    }
}

/// Items as a checkout's working tree has them.
export function fsSource(root) {
    const base = path.join(root, WORK_DIR)
    return {
        label: 'working tree',
        async ids() {
            if (!fs.existsSync(base)) return []
            return fs
                .readdirSync(base, { withFileTypes: true })
                .filter((entry) => entry.isDirectory() && fs.existsSync(path.join(base, entry.name, 'item.toml')))
                .map((entry) => entry.name)
                .sort()
        },
        async read(id, file) {
            const target = path.join(base, id, file)
            return fs.existsSync(target) ? fs.readFileSync(target, 'utf8') : null
        },
    }
}

/// One item from its source, or null when it has no item.toml.
export async function readItem(source, id) {
    const raw = await source.read(id, 'item.toml')
    if (raw === null) return null
    const data = parseItemToml(raw)
    const history = (await source.read(id, 'history.md')) ?? ''
    const since = Date.parse(data.since ?? '')
    return {
        id,
        raw,
        history,
        title: data.title ?? '',
        owner: data.owner ?? '',
        stage: data.stage ?? '',
        sinceText: data.since ?? '',
        since: Number.isNaN(since) ? null : since,
        branches: data.branches ?? [],
        criteria: data.criteria ?? [],
        links: data.links ?? [],
    }
}

// ---- branches ---------------------------------------------------------------------------------

/// Every local and remote branch by short name -> ref: the one whose tip was committed last, so a
/// local branch that fell behind its remote (a tree that has not pulled) is not read as the branch.
/// On a tie a local one wins over `origin`'s, which wins over any other remote's. `tips` on the answer
/// holds each one's commit and its time, so that no branch is asked for them again.
export async function loadRefs(git) {
    const names = new Map()
    const rank = new Map()
    const when = new Map()
    const tips = new Map()
    const out = await git(['for-each-ref', '--format=%(refname) %(committerdate:unix) %(objectname)', 'refs/heads', 'refs/remotes'])
    for (const line of out.split('\n').filter(Boolean)) {
        const [ref, time, tip] = line.split(' ')
        const at = Number(time) || 0
        let short
        let score
        if (ref.startsWith('refs/heads/')) {
            short = ref.slice('refs/heads/'.length)
            score = 0
        } else {
            const rest = ref.slice('refs/remotes/'.length)
            const slash = rest.indexOf('/')
            short = rest.slice(slash + 1)
            score = rest.slice(0, slash) === 'origin' ? 1 : 2
            if (short === 'HEAD') continue
        }
        const newer = !names.has(short) || at > when.get(short) || (at === when.get(short) && score < rank.get(short))
        if (newer) {
            names.set(short, ref)
            rank.set(short, score)
            when.set(short, at)
            tips.set(short, { tip, committed: at * 1000 })
        }
    }
    names.tips = tips
    return names
}

/// Whether this git can merge trees: where it can, a merge that failed is one that conflicts.
let mergesTrees = null
async function treesMerge(git, target) {
    mergesTrees ??= await git(['merge-tree', '--write-tree', target.ref, target.tip]).then(() => true, () => false)
    return mergesTrees
}

async function targetInfo(git, ref) {
    try {
        const tip = await git(['rev-parse', '--verify', '-q', `${ref}^{commit}`])
        const tree = await git(['rev-parse', `${ref}^{tree}`])
        // Every branch the line holds as it stands, in one walk instead of a question for each.
        const held = await git(['for-each-ref', `--merged=${tip}`, '--format=%(objectname)', 'refs/heads', 'refs/remotes'])
        return { ref, tip, tree, merged: new Set(held.split('\n').filter(Boolean)) }
    } catch {
        return null
    }
}

/// The two lines work is merged into, by ref name, with their tip and tree (null when absent).
export async function loadTargets(git, lines) {
    return {
        integration: await targetInfo(git, lines.integration),
        develop: await targetInfo(git, lines.develop),
    }
}

// A branch is already in a line when it is an ancestor of it, or when merging it into the line gives
// back exactly the line's tree (the same change under other commits: a rebase, a cherry-pick).
// `merge-tree --write-tree` answers the second question exactly, and it is what git 2.38 added; a git
// without it (2.34 is what the build host has) refuses the option instead of answering, and the old
// answer `false` read as "not in the line", which reported a branch whose content had already landed
// as distance behind the line. The same question is asked of the patch ids `git cherry` compares: a
// `-` line is a commit the line carries under another id, a `+` line is one it does not, so a branch
// whose every commit is a `-` is carried whole. Null stays the one answer for "could not tell".
//
// The two questions after the first cost a second or more each, and one is asked of every branch at
// every beat, so an answer is kept: that a line holds a tip stays true, and that it does not is asked
// again when the line has moved -- for a branch nobody has touched in a week, at most every six hours,
// and without the patch ids, which have to walk everything the line gained since. The line moves every
// few minutes and there are hundreds of branches, so one reading of the table asks again for a few
// only (`asks`), the rest keeping the answer they had: a branch asked about an hour ago waits for those
// asked about longer ago, and one never answered reads as "could not tell".
const WEEK = 7 * 24 * 3600_000
const heldAnswers = new Map() // "<ref> <tip>" -> { yes, target, at }
let asksLeft = Infinity
async function contained(git, tip, target, idleMs, now) {
    if (!target) return null
    if (target.merged.has(tip)) return true
    const key = `${target.ref} ${tip}`
    const old = idleMs > WEEK
    const last = heldAnswers.get(key)
    if (last && (last.yes || last.target === target.tip || (old && now - last.at < 6 * 3600_000))) return last.yes
    if (asksLeft !== Infinity && ((last && now - last.at < 3600_000) || asksLeft <= 0)) return last ? last.yes : null
    asksLeft -= 1
    const yes = await carriedBy(git, tip, target, old)
    if (yes !== null) heldAnswers.set(key, { yes, target: target.tip, at: now })
    return yes
}

async function carriedBy(git, tip, target, old) {
    const merged = await git(['merge-tree', '--write-tree', target.ref, tip]).catch(() => null)
    if (merged !== null) return merged.split('\n')[0] === target.tree
    if (old && (await treesMerge(git, target))) return false
    const carried = await git(['cherry', target.ref, tip]).catch(() => null)
    if (carried === null) return null
    return carried
        .split('\n')
        .filter(Boolean)
        .every((line) => line.startsWith('-'))
}

// The commit that merged a branch this machine cannot see, from the message the merge seat writes:
// `Merge <branch> into integration`, as the subject of a first-parent commit of the line. A decision
// maker's `dm/` branches stay on its own machine, and a branch deleted after it landed leaves nothing
// else behind. Null when no such commit is found.
//
// The line's merges are read in one walk and kept until it moves: a walk per branch is most of a beat.
let mergeSubjects = { tip: null, by: new Map() }
async function mergedByMessage(git, name, integration) {
    if (!integration) return null
    if (mergeSubjects.tip !== integration.tip) {
        const out = await git(['log', '--first-parent', '--fixed-strings', '--grep=Merge ', '--format=%H%x09%s', integration.tip]).catch(() => null)
        if (out === null) return null
        const by = new Map()
        for (const line of out.split('\n')) {
            const [sha, text] = line.split('\t')
            if (sha && text && !by.has(text)) by.set(text, sha)
        }
        mergeSubjects = { tip: integration.tip, by }
    }
    return mergeSubjects.by.get(`Merge ${name} into integration`) ?? null
}

// How far behind the line a branch is. A branch the line holds is not counted again when it moves on.
const heldCounts = new Map() // tip -> { line, count }
async function behindOf(git, tip, line) {
    if (!line) return null
    const last = heldCounts.get(tip)
    if (last && (last.line === line.tip || line.merged.has(tip))) return last.count
    const count = Number(await git(['rev-list', '--count', `${tip}..${line.tip}`]))
    heldCounts.set(tip, { line: line.tip, count })
    return count
}

async function branchState(git, name, refs, targets, now) {
    // A name listed a moment ago can be gone by the time it is read (a branch deleted in between), and
    // is then the same as a name never listed: not found, looked for by its merge message.
    const ref = refs.get(name)
    const listed = refs.tips?.get(name)
    const tip = listed?.tip ?? (ref ? await git(['rev-parse', '--verify', '-q', `${ref}^{commit}`]).catch(() => '') : '')
    if (!tip) {
        const sha = await mergedByMessage(git, name, targets.integration)
        return sha ? { name, found: false, mergedByMessage: sha } : { name, found: false }
    }
    const committed = listed?.committed ?? Number(await git(['log', '-1', '--format=%ct', tip])) * 1000
    const behind = await behindOf(git, tip, targets.integration)
    return {
        name,
        found: true,
        ref,
        lastCommit: new Date(committed).toISOString(),
        lastCommitMs: committed,
        idleMs: now - committed,
        behind,
        inIntegration: await contained(git, tip, targets.integration, now - committed, now),
        inDevelop: await contained(git, tip, targets.develop, now - committed, now),
    }
}

/// The item a branch belongs to, by its name after `lane/` or `dm/`: the longest item id that the name
/// equals or starts with followed by a hyphen (`lane/<id>`, `lane/<id>-2`, `lane/<id>-a-description`).
/// The longest wins: with one item id that is a prefix of another's, a name that starts with the longer
/// belongs to the longer.
/// Null when no id matches: the branch is an orphan.
export function branchOwner(ids, rest) {
    let best = null
    for (const id of ids) {
        if ((rest === id || rest.startsWith(`${id}-`)) && (best === null || id.length > best.length)) best = id
    }
    return best
}

/// The branches an item owns: the ones it lists plus every `lane/` or `dm/` branch it is the owner of
/// among `ids`, every item id there is (the item's own when none is given).
export function branchNames(item, refs, ids = [item.id]) {
    const names = [...item.branches]
    for (const short of refs.keys()) {
        if (names.includes(short)) continue
        const m = /^(?:lane|dm)\/(.+)$/.exec(short)
        if (m && branchOwner(ids, m[1]) === item.id) names.push(short)
    }
    return names
}

// ---- dispatches, and the item each one is filed under -----------------------------------------

/// The item number a dispatch's title starts with: `[tools] …`, `tools …`, `tools：…`. The number is
/// read the way a branch name is (`branchOwner`), so `tools` and `tools-2` are told apart and a title
/// whose first word is not an item number names none.
/// Null when the title starts with no item number at all.
export function titleItem(text, ids) {
    const first = String(text ?? '').split(/\r?\n/, 1)[0].trim()
    const token = first.startsWith('[') ? first.slice(1).split(']', 1)[0].trim() : (/^[^\s:：·,，]+/.exec(first) ?? [''])[0]
    return token ? branchOwner(ids, token) : null
}

/// Why a dispatch may not be queued, as one line, or null when it may. The rule is the same whichever
/// client sends it: the dispatch names the item it is for, that item exists on the pushed line, and the
/// title starts with that item -- so the item a dispatch is filed under and the item its card names
/// cannot disagree. `ids` is every item on the pushed line.
export function sayProblem({ item, text, ids, ref = null }) {
    if (!item) return 'a dispatch must name the item it is for: "item": "<id under internal/work/>"'
    if (!ids.includes(item)) return `no item '${item}' on ${ref ?? 'the pushed line'} (internal/work/${item}/item.toml)`
    // A title need not carry the number -- dispatches are written as prose -- but one that does carry a
    // number must carry this one: a card and its filing that name two items are read by two people about
    // two things.
    const named = titleItem(text, ids)
    if (named !== null && named !== item) return `the title starts with item '${named}' but the dispatch is filed under '${item}': one dispatch, one item`
    return null
}

/// The status the channel answers with for `sayProblem`'s reading: 202 queued, 404 the item is not on
/// the line, 400 the dispatch does not name one or its title names another.
export function sayStatus(problem) {
    if (problem === null) return 202
    return problem.startsWith('no item ') ? 404 : 400
}

/// The dispatch numbers (`D-<date>-<n>`) in `entries` -- channel log rows -- that the item's history
/// does not record: `{ item, id }` per unrecorded dispatch. A dispatch is filed under its `item`, so
/// this is the reading of "the work was ordered but the item says nothing about it".
export function unrecordedDispatches(history, entries) {
    const recorded = new Set(String(history ?? '').match(/\bD-\d{4}-\d{3}\b/g) ?? [])
    const out = []
    for (const entry of entries || []) {
        if (!entry || entry.kind !== 'say' || !entry.id || !entry.item) continue
        if (!recorded.has(entry.id)) out.push({ item: entry.item, id: entry.id })
    }
    return out
}

// ---- who is on an item, from the channel's binding log ------------------------------------------

/// The binding rows a channel log leaves: `bind` sets a row for the agent, `unbind` removes it, and a
/// later binding of the same agent replaces the earlier one -- the same replay the plugin does at load,
/// so a reading of the log and the plugin's live table cannot disagree about who was bound.
export function bindingRows(entries) {
    const rows = new Map()
    for (const entry of entries || []) {
        if (!entry) continue
        if (entry.kind === 'bind' && entry.agent) {
            rows.set(String(entry.agent), {
                agent: String(entry.agent),
                slot: entry.slot || null,
                lane: entry.lane || null,
                worktree: entry.worktree || null,
                item: entry.item || null,
                at: entry.at || null,
            })
        } else if (entry.kind === 'unbind' && entry.agent) {
            rows.delete(String(entry.agent))
        }
    }
    return [...rows.values()]
}

/// The `{ item, who }` hands the binding rows name. The item is the row's own; a row written before the
/// item was required is read from the branch name it was given -- the same owner rule the branch table
/// uses -- so an older row counts for the item that branch belongs to.
export function handsFrom(rows, ids) {
    const out = []
    for (const row of rows || []) {
        let item = row.item || null
        if (!item && row.lane) {
            const m = /^(?:lane|dm)\/(.+)$/.exec(String(row.lane))
            if (m) item = branchOwner(ids, m[1])
        }
        if (item) out.push({ item, who: row.name || row.agent || row.id })
    }
    return out
}

export function describeBranch(state) {
    if (!state.found) return `${state.name} 不见`
    const parts = [state.name]
    parts.push(state.inIntegration ? '已在integration' : state.behind === null ? '' : `落后${state.behind}`)
    if (state.inDevelop) parts.push('已在develop')
    parts.push(`提交${span(state.idleMs)}前`)
    return parts.filter(Boolean).join(' ')
}

export function span(ms) {
    const minutes = Math.max(0, Math.floor(ms / MINUTE))
    if (minutes >= 24 * 60) return `${Math.floor(minutes / 1440)}d${Math.floor((minutes % 1440) / 60)}h`
    if (minutes >= 60) return `${Math.floor(minutes / 60)}h${String(minutes % 60).padStart(2, '0')}m`
    return `${minutes}m`
}

// ---- stage limits -----------------------------------------------------------------------------

/// The limits an item has overrun, as texts. Discussion and design: one day in the stage.
/// Development: two hours with no new commit (the stage's start counts when no branch moved since),
/// and an item two hours into development with no branch at all is said as that.
/// Merge: two hours after the last hand-over (a history entry of kind 交接 or 读数, else the start of
/// the stage). Acceptance and the parked stages have no mechanical limit.
export function overruns(item, branches, now) {
    if (item.since === null) return []
    const found = []
    const stay = now - item.since
    if ((item.stage === '讨论' || item.stage === '设计') && stay > DAY) {
        found.push(`${item.stage}超一天（停${span(stay)}）`)
    } else if (item.stage === '开发') {
        const commits = branches.filter((b) => b.found).map((b) => b.lastCommitMs)
        const lastActive = Math.max(item.since, ...commits)
        if (commits.length === 0 && stay > 2 * HOUR) found.push(`开发两小时还没有分支（已${span(stay)}）`)
        else if (now - lastActive > 2 * HOUR) found.push(`开发两小时无新提交（已${span(now - lastActive)}）`)
    } else if (item.stage === '合并') {
        const handed = historyEntries(item.history)
            .filter((entry) => entry.kind === '交接' || entry.kind === '读数')
            .map((entry) => entry.at)
        const from = handed.length ? Math.max(...handed) : item.since
        if (now - from > 2 * HOUR) found.push(`合并交回后超两小时（已${span(now - from)}）`)
    }
    return found
}

// ---- the whole table --------------------------------------------------------------------------

export async function evaluate(git, item, refs, targets, now, ids = [item.id]) {
    const states = []
    for (const name of branchNames(item, refs, ids)) states.push(await branchState(git, name, refs, targets, now))
    return {
        id: item.id,
        title: item.title,
        stage: item.stage,
        owner: item.owner,
        since: item.sinceText,
        stayMs: item.since === null ? null : now - item.since,
        overrun: overruns(item, states, now),
        branches: states.map((state) => {
            if (!state.found) return state.mergedByMessage ? { name: state.name, found: false, mergedByMessage: state.mergedByMessage } : { name: state.name, found: false }
            const { lastCommitMs, idleMs, ...rest } = state
            return rest
        }),
        branchTexts: states.map(describeBranch),
    }
}

/// Every open item (stage not 完成 or 作废) from the source, with its branch states and overruns.
/// `lines` names the refs of the two merge lines: `{ integration, develop }`. `asks` bounds how many
/// branches are asked anew whether a line carries them under other commits; a reading taken once asks all.
export async function readAll(git, source, lines, now, asks = Infinity) {
    asksLeft = asks
    const refs = await loadRefs(git)
    const targets = await loadTargets(git, lines)
    const rows = []
    const broken = []
    const listed = new Set()
    const ids = await source.ids()
    for (const id of ids) {
        let item
        try {
            item = await readItem(source, id)
        } catch (error) {
            // One item file that cannot be read is one item's problem, not the table's: the rest of the
            // table stands, and the file that would not parse is named with what it said.
            broken.push({
                id,
                file: `${WORK_DIR}/${id}/item.toml`,
                line: error && error.line ? error.line : null,
                column: error && error.column ? error.column : null,
                excerpt: (error && error.excerpt) || '',
                problem: String((error && error.message) || error),
            })
            continue
        }
        if (!item) continue
        for (const name of item.branches) listed.add(name)
        if (CLOSED.has(item.stage)) continue
        rows.push(await evaluate(git, item, refs, targets, now, ids))
    }
    const order = new Map(STAGES.map((stage, index) => [stage, index]))
    rows.sort(
        (a, b) =>
            (order.get(a.stage) ?? 99) - (order.get(b.stage) ?? 99) ||
            b.overrun.length - a.overrun.length ||
            (b.stayMs ?? 0) - (a.stayMs ?? 0) ||
            a.id.localeCompare(b.id),
    )
    return { rows, ids, broken, listed, refs, targets }
}

/// The `lane/*` and `dm/*` branches that belong to nothing and are not yet in the integration line:
/// the name starts with the id of no card and no item, and no item lists it.
export async function orphanBranches(git, { ids, listed, refs }, lines) {
    const merged = new Set(
        (await git(['for-each-ref', '--merged', lines.integration, '--format=%(refname)', 'refs/heads', 'refs/remotes']).catch(() => ''))
            .split('\n')
            .filter(Boolean),
    )
    const cards = String(await git(['grep', '-h', '-E', '^id *=', lines.integration, '--', 'internal/work/lines']).catch(() => ''))
    const owners = [...ids, ...[...cards.matchAll(/"([^"]+)"/g)].map((m) => m[1])]
    const found = []
    for (const [short, ref] of refs) {
        if (!/^(lane|dm)\//.test(short) || merged.has(ref) || listed.has(short)) continue
        const rest = short.replace(/^(lane|dm)\//, '')
        if (branchOwner(owners, rest) !== null) continue
        found.push(short)
    }
    return found.sort()
}

/// Add who is working on each item. `holders` are `{ item, who }`: the binding table's rows.
export function attachHands(rows, holders) {
    return rows.map((row) => ({ ...row, hands: holders.filter((h) => h.item === row.id).map((h) => h.who) }))
}
