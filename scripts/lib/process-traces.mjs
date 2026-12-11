// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The traces a segment publishes, read in two layers by one call.
 *
 * A commit message is read per commit. A message is the one line of a commit that cannot be repaired
 * once it is public, so a trace in it is judged where it is written, and the published ledger
 * (`scripts/process-traces-published.txt`) exempts that message and nothing else.
 *
 * The lines a segment adds are read once, over `<base>..<tip>`. A line one commit writes and a later
 * commit takes back is not among the lines the segment adds, and a segment is what arrives: judging
 * the lines commit by commit refuses a branch for a step it recorded and removed, which is a reading
 * of the road rather than of the arrival.
 *
 * Both halves are `scripts/check-process-traces.mjs`, asked for one half each (`--messages-only`,
 * `--lines-only`), so one pattern and one verdict decide both and no caller holds a reading of its
 * own. Two callers ask this function: the merge batch reads a lane before it merges it
 * (`scripts/merge-batch.mjs`), and the walk a push takes reads the branch it pushes
 * (`scripts/check-process-traces-commits.mjs`, called by `scripts/hooks/pre-push`) -- the two places
 * a trace would otherwise be judged differently.
 */
import fs from 'node:fs'
import path from 'node:path'
import { execFileSync } from './child-process.mjs'
import { fileURLToPath } from 'node:url'

// The tree this file belongs to, which is the tree whose checker and ledger a reading uses when the
// caller names none: `<tree>/scripts/lib/process-traces.mjs` is two directories below it.
const moduleTree = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')

// The empty tree, as `git rev-list` and the hook use it: a root commit has no first parent, and the
// lines it wrote are every line it has.
export const EMPTY_TREE = '4b825dc642cb6eb9a060e54bf8d69288fbee4904'

function git(root, ...args) {
    return execFileSync('git', ['-C', root, '-c', 'core.quotepath=false', ...args], {
        encoding: 'utf8',
        maxBuffer: 1 << 28,
        stdio: ['ignore', 'pipe', 'pipe'],
    })
}

// One answer from the checker, as the half it was asked about. A finding is a line the checker prints
// with two spaces in front of it, and the sentence above those lines says which reading it belongs
// to: the caller prints the lines as they are, so what a refusal lists is the checker's own words.
function askHalf({ tree = moduleTree, root, range, half, ledger }) {
    const checker = path.join(tree, 'scripts', 'check-process-traces.mjs')
    const args = [checker, '--root', root, '--range', range, half]
    if (ledger) args.push('--ledger', ledger)
    let output = ''
    try {
        output = execFileSync(process.execPath, args, {
            encoding: 'utf8',
            maxBuffer: 1 << 28,
            stdio: ['ignore', 'pipe', 'pipe'],
        })
    } catch (error) {
        const state = error.status ?? -1
        output = `${error.stdout ?? ''}${error.stderr ?? ''}`
        // A finding is a verdict; anything else is a reading that did not happen, and a segment whose
        // half could not be read is not a clean one.
        if (state !== 1) return { unreadable: `the ${half} half of ${range} could not be read (exit ${state}): ${output.trim().split('\n')[0] || 'no output'}`, lines: [] }
    }
    const lines = output.split('\n').filter((one) => one.trim())
    const hits = lines.filter((one) => /^ {2}\S/.test(one)).map((one) => one.trim())
    const head = lines.find((one) => /^process traces in/.test(one)) ?? ''
    const exempted = Number((lines.find((one) => /message\(s\) exempt as published/.test(one)) ?? '').match(/(\d+) message\(s\)/)?.[1] ?? 0)
    return { hits, head, exempted, lines }
}

/**
 * Reads a segment: `base` is the commit it grows from, `tip` the commit it ends at.
 *
 * Returns `{ ok: true, base, tip, commits, added, messages }` when both halves were read, and
 * `{ ok: false, why }` when they were not -- an unreadable reading is a refusal, never an empty one.
 * `base` in the answer is the merge base of the two, which is the commit the segment really grows
 * from when the caller hands a ref that moved after the branch was cut.
 *
 * `commits` counts the walk: every commit the segment carries, minus the merges, whose sides are
 * commits of their own and are in the walk. `added` and `messages` each hold the checker's finding
 * lines and its sentence about what it scanned.
 */
export function readProcessTraces({ tree = moduleTree, root, base, tip, ledger }) {
    const checker = path.join(tree, 'scripts', 'check-process-traces.mjs')
    if (!fs.existsSync(checker)) {
        return { ok: false, missing: true, why: `the tree has no ${path.join('scripts', 'check-process-traces.mjs')}` }
    }
    // A base that is not an ancestor of the tip is a ref that moved: reading `<base>..<tip>` would
    // then list a line the segment never wrote and miss the ones it did.
    let segmentBase = base
    if (base !== EMPTY_TREE) {
        try {
            segmentBase = git(root, 'merge-base', base, tip).trim()
        } catch (error) {
            const why = `${error.stderr ?? error.message ?? error}`.trim().split('\n')[0]
            return { ok: false, why: `the segment ${base}..${tip} has no merge base: ${why}` }
        }
    }
    let walk
    try {
        walk = segmentBase === EMPTY_TREE
            ? git(root, 'rev-list', '--reverse', '--parents', tip)
            : git(root, 'rev-list', '--reverse', '--parents', tip, '--not', segmentBase)
    } catch (error) {
        const why = `${error.stderr ?? error.message ?? error}`.trim().split('\n')[0]
        return { ok: false, why: `the commits of ${segmentBase}..${tip} could not be listed: ${why}` }
    }
    const commits = []
    let merges = 0
    for (const line of walk.split('\n')) {
        const words = line.trim().split(/\s+/).filter(Boolean)
        if (!words.length) continue
        if (words.length > 2) {
            merges += 1
            continue
        }
        commits.push({ sha: words[0], parent: words[1] ?? EMPTY_TREE })
    }
    const messages = []
    let exempted = 0
    for (const commit of commits) {
        const half = askHalf({ tree, root, range: `${commit.parent}..${commit.sha}`, half: '--messages-only', ledger })
        if (half.unreadable) return { ok: false, why: half.unreadable }
        exempted += half.exempted
        if (!half.hits.length) continue
        messages.push({ sha: commit.sha, subject: subjectOf(root, commit.sha), lines: half.hits })
    }
    const addedHalf = askHalf({ tree, root, range: `${segmentBase}..${tip}`, half: '--lines-only', ledger })
    if (addedHalf.unreadable) return { ok: false, why: addedHalf.unreadable }
    return {
        ok: true,
        base: segmentBase,
        tip,
        commits: { total: commits.length + merges, read: commits.length, merges },
        added: { hits: addedHalf.hits, head: addedHalf.head, range: `${segmentBase}..${tip}` },
        messages: { traced: messages, exempted, read: commits.length },
    }
}

function subjectOf(root, sha) {
    try {
        return git(root, 'log', '-n', '1', '--format=%s', sha).trim()
    } catch {
        return ''
    }
}

/** Whether both halves are clean: no message of the segment, and no line it adds, carries a trace. */
export function processTracesClean(reading) {
    return reading.ok && reading.messages.traced.length === 0 && reading.added.hits.length === 0
}

/**
 * The findings as the lines a reader reads, grouped by what they belong to: the commit whose message
 * carries a trace, then the segment whose added lines do. Up to `limit` finding lines are kept per
 * group, because a caller's report names what to fix and the whole list is the checker's to print.
 */
export function processTracesFindings(reading, { limit = 3 } = {}) {
    const groups = []
    for (const commit of reading.messages.traced) {
        groups.push({ what: `${commit.sha.slice(0, 12)} ${commit.subject}`.trim(), lines: commit.lines.slice(0, limit) })
    }
    if (reading.added.hits.length) {
        groups.push({ what: `the lines ${reading.added.range} adds`, lines: reading.added.hits.slice(0, limit) })
    }
    return groups
}

/**
 * The sentence a caller that only prints one line hands back: what carried a trace, up to `limit`
 * findings of it, joined. Empty when the segment is clean.
 */
export function processTracesReason(reading, { limit = 3 } = {}) {
    if (!reading.ok) return reading.why
    const parts = []
    for (const group of processTracesFindings(reading, { limit })) {
        for (const line of group.lines) parts.push(`${group.what}: ${line}`)
    }
    return parts.slice(0, limit).join('; ')
}