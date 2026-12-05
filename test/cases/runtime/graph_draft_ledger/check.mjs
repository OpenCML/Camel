#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The direct-connection ledger of graph-store step 2 b, as a check: three lists of the places still
 * wired to `GraphDraft`, and a gate that names whoever enters or leaves one of them.
 *
 * `GraphDraft` is going away. Until it does, the ledger in
 * `` records which places still connect to it
 * directly, "one row per commit", so that "deleted" is a name and not a claim. This file is the same
 * three lists as a gate, because a ledger nobody checks is a promise nobody keeps.
 *
 * ## Why these are lists and not numbers
 *
 * the rule (``): a count
 * that can drift while the behaviour stays the same protects nothing.
 *
 *   * The `references` count is **gone**. It counted how many times the whole word `GraphDraft`
 *     appears under `src/`, `include/` and `modules/`, comments included: turning a member into a
 *     free function wrote the type twice where the member wrote it once (+2), and one sentence
 *     explaining the type added one (+1). Neither is a connection, so the number described nothing.
 *   * `files`, `constructions` and `decode` are kept, and each is a **list of members**:
 *       - `files` -- the files that name the whole word at all. Membership is the question ("is this
 *         file still wired to the draft?"), not how many times a file says it.
 *       - `constructions` -- `make_unique<...GraphDraft>`: every place that makes a new editable
 *         graph. One member is one ownership action, so a new member is a new way to own a draft.
 *       - `decode` -- `GraphDraft::decode`: every place that turns a frozen graph into an editable
 *         copy. One member is one reading boundary.
 *
 * A member is a path (`files`) or a `file#symbol` (`constructions`, `decode`). Never a line number: a
 * line moves with every edit above it, and a check that renames its own evidence on a one-line
 * insertion is a check people learn to ignore.
 *
 * `files` is a list and not a count even though a machine can write the type into a comment and move
 * it: the rule keeps this list, and the report below prints the line a new member stands on, so a
 * reader sees whether a file entered because of code or because of prose.
 *
 * **Membership is decided on code, not on text.** A match inside a comment, a character literal or a
 * string literal is not a connection to the type and does not put a file on a list: a sentence saying
 * "a draft that is numbered anew (`GraphDraft::keepsNodeIds`)" is documentation, and a checker a
 * sentence can turn red is a checker the next sentence turns red again. So every candidate is re-read
 * from the file with comments and string literals blanked out (same length, newlines kept, so a line
 * number never moves) and only a match that survives that reading counts. What the check no longer
 * trusts `git grep` for is content -- only for which files are tracked; a match it found is re-checked
 * against the blanked text, and a line whose only occurrence was prose is simply not a member.
 *
 * **Membership is decided on the role, not on the spelling.** `files` asks which places must be
 * touched when the type is deleted, and in this tree a helper that *receives* the draft --
 * `int readersOf(const GraphDraft &draft, ...)`, `[](DraftWritings &, GraphDraft &) {}` -- is one of
 * them: the parameter's type is what the file holds on to, and deleting the type edits every such
 * line. So the ledger counts it, and a file does not leave a list because the name was hidden behind
 * `auto`: that leaves the same parameter, the same dependency and the same edit at deletion time, and
 * a list that paid for the hiding would be paid for twice. What a file may do instead is be *recorded*
 * as a resident -- `--record --force`, with the reason in the commit -- or be written so that it never
 * names the type in the first place (a local bound as `auto &draft = session.edit(graph).edit()` is
 * the house form of a read through a session, and this tree writes it that way everywhere).
 *
 * ## What the gate says
 *
 * Every list is compared both ways, and both ways are red:
 *
 *   * a member the tree has and the list does not -- **entered** -- is a new direct connection, named
 *     with the place it appears and that line's own text;
 *   * a member the list has and the tree does not -- **left** -- is a connection somebody removed,
 *     and it stays red until the same commit takes the member off the list: that deletion IS the
 *     record of the gain, and an unrecorded gain is spent again later by an equal-looking entry.
 *
 * `--record` writes the lists the tree has now. It refuses to add a member -- an addition needs
 * `--force`, loudly, and the diff of `baseline.json` then shows the new connection for a reviewer to
 * refuse -- and records a removal without friction, because removing one is the whole purpose of the
 * step. A check whose baseline can be refreshed without friction is not a check; a check that makes
 * every deletion an argument is one people stop running.
 *
 * A member the tree keeps needs a reason, and the reasons are `baseline.json`'s `residents`: one line
 * per member saying which step introduced it and why the connection is direct. `--record` carries the
 * map through and drops the lines whose member left the tree; a line whose member is gone is red,
 * because a justification nobody can check is a justification nobody re-read. A member with no line is
 * not red -- most of the lists are older than the map -- but a member added with `--force` is where the
 * next reader looks, and a line there is what makes the addition a fact about the design instead of a
 * refresh.
 *
 * ## The files that must name the type nowhere
 *
 * `ZERO_FILES` is the endpoint, and it was already a list: a handle names a transaction, a reader
 * reaches the draft through it, and the boundary does not name the type at all. It is checked apart
 * from the three lists, because the endpoint is a fact about those files and not a zero on a total.
 *
 * ## What this reads, and what it does not
 *
 * `git grep` reads the tracked tree, so a new file counts once it is `git add`ed -- the check
 * measures what the commit would ship. It does not read `test/`, `docs/` or `stdlib/`, so this file
 * and the ledger page can name `GraphDraft` as often as they like.
 *
 * Record the lists after a commit that removed a connection:
 *
 *     node test/cases/runtime/graph_draft_ledger/check.mjs --record
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'

import { scanDirs, ENGINE_PARTS } from '../../../../scripts/lib/source-roots.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
// test/cases/runtime/graph_draft_ledger -> the checkout root.
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const BASELINE_PATH = path.join(HERE, 'baseline.json')

// The roots the ledger reads: the engine's and the libraries' source roots (scripts/lib/source-roots.mjs,
// which follows the layout map in `docs/design/architecture/layout-map.cn.md`), and the names the
// same blocks had before the layout move.
// The rest of `test/`, `docs/` and the library's own `.cml` are deliberately absent: the ledger page and this
// checker talk about `GraphDraft` by name all day, and the engine's sources must not.
const SOURCE_ROOTS = [...scanDirs(ENGINE_PARTS, REPO_ROOT), 'kernel', 'parse', 'compile', 'lib']

// The transaction's own two files: the wall, not a resident (see the header).
const TRANSACTION_FILES = new Set(['graph_txn.h', 'graph_txn.cpp'])

// `-n` for every ledger: one output line per matching source line, carrying `path:line:text`. The
// member is derived from the path (and the symbol), so no ledger counts anything any more -- `-l`
// (one line per file) and `-o` (one line per match) were the two ways to turn a listing into a
// number, and both are gone with the numbers.
const LEDGERS = [
    {
        key: 'files',
        label: 'files',
        flags: ['-n', '-w'],
        pattern: 'GraphDraft',
        bySymbol: false,
    },
    {
        key: 'constructions',
        label: 'constructions',
        flags: ['-n'],
        pattern: 'make_unique<[^>]*GraphDraft>',
        bySymbol: true,
    },
    { key: 'decode', label: 'decode', flags: ['-n'], pattern: 'GraphDraft::decode', bySymbol: true },
]

// The files that must name the type nowhere: every place a handle is made and a graph is read.
// A non-zero count here is the end of the step coming undone, whatever the lists say.
const ZERO_FILES = [
    'lib/graph/handle.h',
    'lib/graph/handle.cpp',
    'lib/graph/read.cpp',
    'lib/rewrite/fact.cpp',
    'lib/rewrite/module.cpp',
]

const RECORD = process.argv.includes('--record')
const FORCE = process.argv.includes('--force')

function fail(message) {
    console.log(`[LEDGER] cannot read the lists: ${message}`)
    process.exit(2)
}

/**
 * `git grep`, from the checkout root. Exit 1 is "no match" (not an error); anything else is an
 * error, because a check that cannot read the tree must not answer "nothing entered".
 */
function gitGrep(flags, pattern, paths = SOURCE_ROOTS) {
    const args = ['grep', ...flags, pattern, '--', ...paths]
    const result = spawnSync('git', args, {
        cwd: REPO_ROOT,
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
    })
    if (result.error) fail(`git did not run (${result.error.message}); this check needs the checkout`)
    if (result.status === 1) return []
    if (result.status !== 0) {
        const detail = (result.stderr || '').trim()
        fail(`git ${args.join(' ')} exited ${result.status}${detail ? `: ${detail}` : ''}`)
    }
    return result.stdout.split('\n').filter((line) => line !== '')
}

function isTransactionFile(relative) {
    return TRANSACTION_FILES.has(path.posix.basename(relative))
}

/** `path:line:text`, the shape `git grep -n` prints. */
function parseLocation(line) {
    const first = line.indexOf(':')
    const second = line.indexOf(':', first + 1)
    return {
        path: line.slice(0, first),
        line: Number(line.slice(first + 1, second)),
        text: line.slice(second + 1),
    }
}

const sourceCache = new Map()

// Comments and string/character literals, blanked out with spaces so that every remaining offset and
// every newline is where it was: a member is found in the blanked text and printed against the
// original line, and a red that pointed at a shifted line would be worse than no red at all. Raw
// strings (`R"tag(...)tag"`) are handled because this tree uses them; a `//` inside a string is not a
// comment, and a quote inside a comment does not open a string.
function blankCommentsAndStrings(text) {
    const out = text.split("")
    const blank = (from, to) => {
        for (let index = from; index < to && index < out.length; index++) {
            if (out[index] !== "\n") out[index] = " "
        }
    }
    let index = 0
    const length = text.length
    while (index < length) {
        const two = text.slice(index, index + 2)
        if (two === "//") {
            const end = text.indexOf("\n", index)
            blank(index, end === -1 ? length : end)
            index = end === -1 ? length : end
            continue
        }
        if (two === "/*") {
            const end = text.indexOf("*/", index + 2)
            blank(index, end === -1 ? length : end + 2)
            index = end === -1 ? length : end + 2
            continue
        }
        const char = text[index]
        if (char === '"' || char === "'") {
            const before = index > 0 ? text[index - 1] : ""
            let end = index + 1
            if (before === "R" && char === '"') {
                const open = text.indexOf("(", index)
                const tag = open === -1 ? "" : text.slice(index + 1, open)
                const close = open === -1 ? -1 : text.indexOf(")" + tag + '"', open)
                end = close === -1 ? length : close + tag.length + 2
            } else {
                while (end < length && text[end] !== char) {
                    if (text[end] === "\\") end++
                    end++
                }
                end = Math.min(end + 1, length)
            }
            blank(index, end)
            index = end
            continue
        }
        index++
    }
    return out.join("")
}

/**
 * The lines of a file that still match with its comments and literals blanked. Reading the file beats
 * re-reading the grep output: a match that spans a line break (a signature wrapped after the type)
 * shows up here, and the blanking is per file, so a block comment opened on one line closes on the
 * right one.
 */
function codeLines(relative) {
    if (!sourceCache.has(relative)) {
        let text = null
        try {
            text = fs.readFileSync(path.join(REPO_ROOT, ...relative.split("/")), "utf8")
        } catch {
            text = null
        }
        sourceCache.set(relative, text === null ? null : blankCommentsAndStrings(text).split("\n"))
    }
    return sourceCache.get(relative)
}

/** Word-boundary test for the whole-word ledger, plain substring for the two symbol ones. */
function lineMatchesCode(ledger, codeText) {
    if (ledger.key === "files") return /(?:^|[^\w])GraphDraft(?!\w)/.test(codeText)
    if (ledger.key === "constructions") return /make_unique<[^>]*GraphDraft>/.test(codeText)
    return /GraphDraft::decode/.test(codeText)
}

function sourceLines(relative) {
    if (!sourceCache.has(relative)) {
        let lines = null
        try {
            lines = fs.readFileSync(path.join(REPO_ROOT, ...relative.split('/')), 'utf8').split('\n')
        } catch {
            lines = null
        }
        sourceCache.set(relative, lines)
    }
    return sourceCache.get(relative)
}

// A definition or declaration opens at column 0 in this tree; members and statements are indented.
// The nearest such line above a match names the function the match lives in. It is a heuristic, and
// it is only ever used to point a reader at a place: the member key falls back to `file#-` when
// nothing is found, and the verdict never depends on which symbol was picked.
const DEFINITION = /^[A-Za-z_~][\w:<>,\s*&]*?\b([A-Za-z_]\w*)\s*\(/
const NOT_A_DEFINITION = /^(?:if|for|while|switch|return|else|do|case|namespace|using)\b/

function symbolAt(relative, lineNumber) {
    const lines = sourceLines(relative)
    if (!lines) return null
    for (let index = Math.min(lineNumber, lines.length) - 1; index >= 0; index--) {
        const text = lines[index]
        if (!text || /^\s/.test(text)) continue
        if (text.trimEnd().endsWith(';')) continue
        if (NOT_A_DEFINITION.test(text)) continue
        const match = DEFINITION.exec(text)
        if (match) return match[1]
    }
    return null
}

/** The line a member stands on, cut short: a reader of a red needs the text, not the whole line. */
function lineText(entry) {
    const carried = sourceLines(entry.path)
    const text = carried ? carried[entry.line - 1] : entry.text
    return (text ?? '').trim().slice(0, 160)
}

/**
 * Reads the three lists. Each is a sorted array of members, and `where` keeps the first place each
 * member appears, so a red can name it without a second `git grep`.
 */
function measure() {
    const lists = {}
    const where = {}
    for (const ledger of LEDGERS) {
        // `git grep` still decides WHICH FILES are read -- it says what the commit would ship -- but
        // the entries come from the blanked text, so a match that only ever existed in prose is not a
        // member. `-n` stays in the flags because the paths come out of its output.
        const paths = [...new Set(gitGrep(ledger.flags, ledger.pattern).map((line) => parseLocation(line).path))]
        const entries = []
        for (const relative of paths.sort()) {
            if (isTransactionFile(relative)) continue
            const lines = codeLines(relative)
            if (!lines) continue
            for (let index = 0; index < lines.length; index++) {
                if (!lineMatchesCode(ledger, lines[index])) continue
                const original = sourceLines(relative)
                entries.push({
                    path: relative,
                    line: index + 1,
                    text: original && original[index] !== undefined ? original[index] : "",
                })
            }
        }
        const first = new Map()
        for (const entry of entries) {
            const member = ledger.bySymbol
                ? `${entry.path}#${symbolAt(entry.path, entry.line) || '-'}`
                : entry.path
            if (!first.has(member)) first.set(member, entry)
        }
        lists[ledger.key] = [...first.keys()].sort(byMember)
        where[ledger.key] = Object.fromEntries(first)
    }
    return { lists, where }
}

/** Path order, then symbol order: `path.posix` comparison, so three platforms agree. */
function byMember(a, b) {
    return a < b ? -1 : a > b ? 1 : 0
}

// True when the file on disk was written by the counted form of this check (the one with
// `numbers.references` in it). It is not read as a list -- a number is not a member, and reading it
// as one would report every member of the tree as having entered -- so `--record` replaces it and the
// gate refuses until somebody does.
let countedForm = false

function readBaseline() {
    if (!fs.existsSync(BASELINE_PATH)) return null
    let baseline
    try {
        baseline = JSON.parse(fs.readFileSync(BASELINE_PATH, 'utf8'))
    } catch (error) {
        fail(`baseline.json is not readable JSON (${error.message})`)
    }
    if (!baseline.lists || typeof baseline.lists !== 'object') {
        countedForm = true
        return null
    }
    for (const ledger of LEDGERS) {
        if (!Array.isArray(baseline.lists[ledger.key])) {
            fail(`${path.relative(REPO_ROOT, BASELINE_PATH)} has no \`lists.${ledger.key}\` array`)
        }
    }
    return baseline
}

/** The members one side has and the other does not, sorted, with where each stands. */
function difference(measured, baseline) {
    const entered = []
    const left = []
    for (const ledger of LEDGERS) {
        const now = new Set(measured.lists[ledger.key])
        const recorded = new Set(baseline.lists[ledger.key])
        for (const member of measured.lists[ledger.key]) {
            if (!recorded.has(member)) entered.push({ ledger, member, where: measured.where[ledger.key][member] })
        }
        for (const member of [...recorded].sort(byMember)) {
            if (!now.has(member)) left.push({ ledger, member })
        }
    }
    return { entered, left }
}

/**
 * The line that says whether the files the step is about are clean, and the red when one is not.
 * The lists can lose members while one of these gains a mention, which is why the endpoint is
 * written as a fact about these files rather than as an empty total.
 */
function zeroFilesLine() {
    const dirty = []
    for (const file of ZERO_FILES) {
        // The endpoint is a fact about these files’ CODE; a comment explaining why the type is gone
        // must not read like the type coming back.
        const lines = codeLines(file) || []
        const naming = lines.filter((line) => /(?:^|[^\w])GraphDraft(?!\w)/.test(line))
        if (naming.length > 0) dirty.push(`${file}: ${naming.length}`)
    }
    if (dirty.length === 0) {
        return `[LEDGER] zero files ok: ${ZERO_FILES.join(', ')} name the type nowhere`
    }
    for (const entry of dirty) console.log(`[LEDGER] RED ${entry} name the type, and must not`)
    console.log(
        '[LEDGER] RED these files are where the step ends: a handle names a transaction, a reader ' +
            'reaches the draft through it, and the boundary does not name the type at all',
    )
    process.exit(1)
}

function printDifference({ entered, left }) {
    for (const one of entered) {
        console.log(
            `[LEDGER] RED entered ${one.ledger.label}: ${one.member}  ` +
                `(first at ${one.where.path}:${one.where.line}: ${lineText(one.where)})`,
        )
    }
    for (const one of left) {
        console.log(`[LEDGER] RED left ${one.ledger.label}: ${one.member}`)
    }
    if (entered.length > 0) {
        console.log(
            '[LEDGER] RED an entered member is a new direct connection to the type this step removes: ' +
                'take it out, or record it with --record --force in a commit that says why it stays',
        )
    }
    if (left.length > 0) {
        console.log(
            `[LEDGER] RED a left member is a connection somebody removed: take it off the list in this ` +
                `commit (--record), because that deletion is the record of the gain`,
        )
    }
    console.log(
        `[LEDGER] RED the list is ${path.relative(REPO_ROOT, BASELINE_PATH)}: ` +
            `${entered.length} entered, ${left.length} left`,
    )
}

/** The reasons the baseline carries, as `member -> the step that introduced it, and why`. */
function recordedReasons(baseline) {
    const carried = baseline && baseline.residents
    return carried && typeof carried === 'object' && !Array.isArray(carried) ? carried : {}
}

/**
 * The reasons `--record` writes back: every line whose member the tree still has, in the file's own
 * order. A line whose member left the lists is dropped here rather than carried as a stale excuse.
 */
function keptReasons(baseline, now) {
    const present = new Set(Object.values(now).flat())
    const kept = {}
    for (const member of Object.keys(recordedReasons(baseline)).sort(byMember)) {
        if (present.has(member)) kept[member] = recordedReasons(baseline)[member]
    }
    return kept
}

/**
 * The lines a reason is recorded for whose member is not in the tree: a reason for a connection that
 * is gone cannot be checked, and a check that cannot be checked is not one.
 */
function staleReasons(baseline, measured) {
    const present = new Set(LEDGERS.flatMap((ledger) => measured.lists[ledger.key]))
    return Object.keys(recordedReasons(baseline))
        .sort(byMember)
        .filter((member) => !present.has(member))
}

const measured = measure()
const baseline = readBaseline()

if (RECORD) {
    const now = Object.fromEntries(LEDGERS.map((ledger) => [ledger.key, measured.lists[ledger.key]]))
    if (!baseline) {
        console.log(
            countedForm
                ? `[LEDGER] the baseline on disk is the counted form of this check (numbers, among them ` +
                      `the deleted \`references\`); replacing it with the three lists: ${summary(measured.lists)}`
                : `[LEDGER] no baseline at ${path.relative(REPO_ROOT, BASELINE_PATH)}; recording the first one: ` +
                      summary(measured.lists),
        )
    } else {
        const { entered, left } = difference(measured, baseline)
        if (entered.length > 0 && !FORCE) {
            printDifference({ entered, left })
            console.log(
                '[LEDGER] refusing to record a member that entered the list; --force records it anyway, ' +
                    'with the diff, so a reviewer can refuse it',
            )
            process.exit(2)
        }
        if (entered.length > 0 || left.length > 0) {
            if (entered.length > 0) {
                console.log('[LEDGER] --force: recording members that entered; the diff of baseline.json says so')
            }
            printDifference({ entered, left })
        }
    }
    const document = {
        comment:
            'The baseline of the direct-connection ledger (graph-store step 2 b), as the three lists the ' +
            'check compares member by member: `files` (paths that name the whole word `GraphDraft`), ' +
            '`constructions` (`file#symbol` of every `make_unique<...GraphDraft>`) and `decode` ' +
            '(`file#symbol` of every `GraphDraft::decode`). A member that enters the tree is a new direct ' +
            'connection and fails the check; a member that leaves it fails until the same commit takes it ' +
            'off this list. There is no count of references here: the author deleted it (rule), because a ' +
            'line of prose could move it while nothing was wired to the draft. `residents` gives the ' +
            'reason a member the tree keeps is still direct -- one line per member, which step introduced ' +
            'it and why that step reads the draft itself -- and a line whose member left the tree is red. ' +
            'Record the lists with check.mjs --record.',
        lists: now,
        residents: keptReasons(baseline, now),
    }
    // LF and a trailing newline: this file is read by the check on every platform, and a change to it
    // should diff as one line per member that entered or left.
    fs.writeFileSync(BASELINE_PATH, `${JSON.stringify(document, null, 2)}\n`, 'utf8')
    console.log(
        `[LEDGER] recorded ${summary(measured.lists)} in ${path.relative(REPO_ROOT, BASELINE_PATH)}`,
    )
    process.exit(0)
}

if (!baseline) {
    fail(
        countedForm
            ? `${path.relative(REPO_ROOT, BASELINE_PATH)} is the counted form of this check (numbers, ` +
                  'among them the deleted `references`): re-record it with --record, which writes the three lists'
            : `no baseline at ${path.relative(REPO_ROOT, BASELINE_PATH)}; record one with --record first`,
    )
}

function summary(lists) {
    return LEDGERS.map((ledger) => `${ledger.label} ${lists[ledger.key].length} member(s)`).join(', ')
}

console.log(`[LEDGER] ${summary(measured.lists)}, compared with the list member by member`)

console.log(zeroFilesLine())

const { entered, left } = difference(measured, baseline)

if (entered.length > 0 || left.length > 0) {
    printDifference({ entered, left })
    process.exit(1)
}

const stale = staleReasons(baseline, measured)
if (stale.length > 0) {
    for (const member of stale) {
        console.log(`[LEDGER] RED stale reason: ${member} is recorded in residents and is not in the tree`)
    }
    console.log(
        '[LEDGER] RED a reason for a connection the tree no longer has: a line nobody can check is not a ' +
            'justification, so take it off residents in the commit that took the member off the lists ' +
            '(--record does both)',
    )
    process.exit(1)
}

console.log('[LEDGER] ok: every member is on the list, and every member of the list is in the tree')
process.exit(0)