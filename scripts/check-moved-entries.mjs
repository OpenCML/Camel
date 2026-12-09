#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Proves a batch of moved test entries: the tree before and the tree after, two git refs.
//
//   node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--map <path in --after>]
//
// A test entry that moves from one plan to another must arrive as it left. Three things are
// checked, and a batch is accepted only when all three hold:
//
//   1. every entry of the move map (`test/selection/moved-entries.json`, read from `--after`) is
//      the same run as its source (an entry the map marks `derived` is a copy made from its source
//      with the time bound taken out, so only its presence is checked). The entry text is cut the
//      one way (`scripts/lib/plan-entry-text.mjs`) from both trees and its fields are read with
//      what they inherit resolved into them -- a field the entry does not write is read from its
//      plan's `[defaults]` table, and `tier` also from the plan's own layer -- and the two
//      readings are compared field by field. What a run reads is the comparison: where a plan file
//      spells a value, on the entry's own line or in the defaults table it inherits, is not. `name`
//      is the entry's address and `case` names the file it runs; the case may move with the entry,
//      but only when the file behind it did not change: the two files must be the same bytes, the
//      reading `git diff --find-renames=100% --name-status` calls a rename. A case whose file
//      gained or lost a byte is a substantive change, not a move;
//   2. the number of entries across every plan under `test/plans` is the same before and after,
//      plus one for each entry the map marks `split` (an entry that also stays where it was,
//      without its time bound, so the moved copy is an addition), minus one for each entry the map
//      marks `merged` (two entries that became one);
//   3. every old name of the map resolves to exactly one entry before, and every new name to
//      exactly one entry after; a moved (not split) entry's old name is gone, a split entry's old
//      name is still one entry; and the batch declares no full name (`<plan id>/<entry name>`) twice
//      that was not already declared twice before it;
//   4. every entry the map marks `added` is one entry the batch brings in and no entry that left: its
//      name is none before the batch and exactly one after it, in the plan the map names, and it says
//      why it is new. The mark is what makes the count rule a reconciliation and not a guess: a batch
//      that removes one entry and adds an unrelated one nets to zero, and the map says both halves;
//   5. every entry the map marks `removed` is one entry that left and has no successor: its old name
//      is exactly one entry before the batch and none after it, no entry of the after tree runs the
//      `case` file it ran (the mark is a claim about the tree, and the tree is what is asked -- a
//      "removed" entry some surviving entry still runs is a removal that did not happen), and it says
//      why it went in one sentence. A `new` name on a `removed` row is a contradiction: an entry
//      either moved or it did not.
//
// It is run by hand for each batch and is in no gate. Exit 0 when the batch holds, 1 when it does
// not (every problem is printed), 2 on a usage error.

import { execFileSync } from './lib/child-process.mjs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { cutPlanText } from './lib/plan-entry-text.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const MAP_PATH = 'test/selection/moved-entries.json'
const LAYERS = new Set(['fast', 'slow', 'milestone'])

function usage(message) {
    console.error(`check-moved-entries: ${message}`)
    console.error('usage: node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--map <path>] [--only-registration]')
    process.exit(2)
}

function git(args, quiet = false) {
    // `quiet` keeps a probe that is allowed to miss (`git show` of a file a ref does not have) from
    // printing git's fatal line, which would read as this check's own complaint.
    return execFileSync('git', args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 1 << 28, stdio: quiet ? ['ignore', 'pipe', 'ignore'] : undefined })
}

/** A value as it reads: surrounding quotes are spelling, not value. */
function valueOf(text) {
    const trimmed = text.trim()
    return trimmed.length >= 2 && trimmed.startsWith('"') && trimmed.endsWith('"') ? trimmed.slice(1, -1).trim() : trimmed
}

/**
 * The `key = value` lines of one entry, continuation lines folded into the value they belong to.
 * A line inside a `"""` or `'''` block is part of the value, a `key =` spelling inside it included.
 */
function fieldsOf(text) {
    const fields = new Map()
    let key = null
    let open = false
    for (const line of text.split('\n')) {
        const quoted = (line.match(/"""/g) || []).length + (line.match(/'''/g) || []).length
        if (!open && /^\[+[A-Za-z_]/.test(line)) continue
        const found = open ? null : line.match(/^([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[ \t]*(.*)$/)
        if (found !== null) {
            key = found[1]
            fields.set(key, valueOf(found[2]))
        } else if (key !== null) {
            fields.set(key, `${fields.get(key)}\n${line.trim()}`.trim())
        }
        if (quoted % 2 === 1) open = !open
    }
    return fields
}

/** A plan's `[defaults]` table, and the layer its own entries run in (`tier` on the plan, else `fast`). */
function planShape(text) {
    const defaults = new Map()
    let where = 'header'
    let tier = 'fast'
    for (const line of text.split('\n')) {
        if (/^\[+[A-Za-z_]/.test(line)) {
            where = line.trim() === '[defaults]' ? 'defaults' : 'other'
            continue
        }
        const found = line.match(/^([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[ \t]*(.*)$/)
        if (found === null) continue
        const value = valueOf(found[2])
        if (where === 'defaults') defaults.set(found[1], value)
        else if (where === 'header' && found[1] === 'tier') tier = LAYERS.has(value) ? value : 'fast'
    }
    return { defaults, tier }
}

/**
 * What a run reads of one entry: its own fields, each field it does not write taken from the
 * plan's `[defaults]`, and `tier` from the plan's layer when neither writes it.
 */
function effectiveFields(planText, entryText) {
    const { defaults, tier } = planShape(planText)
    const fields = new Map(defaults)
    for (const [key, value] of fieldsOf(entryText)) fields.set(key, value)
    if (!fields.has('tier')) fields.set('tier', tier)
    return fields
}

/**
 * The text of every named file at `ref`, read in one `git cat-file --batch` rather than one `git show`
 * per file.
 *
 * This check reads every plan under `test/plans` at two refs, which is more than a thousand files;
 * one process per file was the whole cost of the walk, and it is not a cost the answer pays for. One
 * batch reads them in the same order they were asked for.
 *
 * `null` when the batch cannot be read at all -- a git without `--batch`, an object a shallow clone
 * does not carry, a name git refuses. The walk then reads the plans one at a time: a tree this could
 * not read is not an empty tree, and the caller says so rather than answering about nothing.
 */
function blobsAt(ref, files) {
    if (files.length === 0) return new Map()
    let out = null
    let why = ''
    try {
        out = execFileSync('git', ['cat-file', '--batch'], {
            cwd: ROOT,
            input: `${files.map((file) => `${ref}:${file}`).join('\n')}\n`,
            maxBuffer: 1 << 30,
            stdio: ['pipe', 'pipe', 'ignore'],
        })
    } catch (error) {
        why = error.message.split('\n')[0]
    }
    if (!out) {
        process.stderr.write(`check-moved-entries: the plans at ${ref} could not be read in one batch (${why}); reading them one file at a time\n`)
        return null
    }
    const bytes = Buffer.isBuffer(out) ? out : Buffer.from(`${out}`)
    const texts = new Map()
    let at = 0
    const newline = (from) => bytes.indexOf(0x0a, from)
    for (const file of files) {
        const headerEnd = newline(at)
        if (headerEnd < 0) {
            process.stderr.write(`check-moved-entries: the batch read of ${ref} stopped after ${texts.size} of ${files.length} file(s); reading the rest one at a time\n`)
            return null
        }
        const header = bytes.toString('utf8', at, headerEnd)
        at = headerEnd + 1
        if (/ missing$| ambiguous$/.test(header)) continue
        const size = Number.parseInt(header.split(' ')[2], 10)
        if (!Number.isFinite(size) || size < 0) {
            process.stderr.write(`check-moved-entries: the batch read of ${ref} answered an unreadable header for ${file} (${header.slice(0, 60)}); reading the rest one at a time\n`)
            return null
        }
        texts.set(file, bytes.toString('utf8', at, at + size))
        at += size + 1
    }
    return texts
}

/** Every entry of every plan under test/plans at a ref, keyed by full name; a name declared twice keeps both. */
function readTree(ref) {
    const files = git(['ls-tree', '-r', '--name-only', ref, '--', 'test/plans'])
        .split('\n')
        .filter((file) => file.endsWith('.plan.toml'))
    const bulk = blobsAt(ref, files)
    const byName = new Map()
    let total = 0
    for (const file of files) {
        let text = bulk ? bulk.get(file) : undefined
        if (text === undefined) {
            const one = blobAt(ref, file)
            if (one === null) continue
            text = `${one}`
        }
        const cut = cutPlanText(text)
        const top = cut.lines.slice(0, cut.headers[0] ?? cut.lines.length).join('\n')
        const id = (top.match(/^id[ \t]*=[ \t]*"([^"]*)"/m) || [])[1] || path.posix.basename(file, '.plan.toml')
        for (const entry of cut.entries) {
            total += 1
            const full = `${id}/${entry.name}`
            if (!byName.has(full)) byName.set(full, [])
            byName.get(full).push({ file, text: entry.text, plan: text })
        }
    }
    return { byName, total }
}

/** The file a `case` line names, resolved the way the runner resolves it: beside its plan. */
function caseFile(planFile, value) {
    return path.posix.normalize(path.posix.join(path.posix.dirname(planFile), value))
}
/** The bytes of `file` at `ref`, or null when the ref has no such file. */
function blobAt(ref, file) {
    try {
        return execFileSync('git', ['show', `${ref}:${file}`], { cwd: ROOT, maxBuffer: 1 << 28 })
    } catch {
        return null
    }
}

/** A field's two readings, printed short enough to read in one problem line. */
function shown(value) {
    if (value === undefined) return '(none)'
    const text = JSON.stringify(value)
    return text.length > 48 ? `${text.slice(0, 47)}…` : text
}

function main(argv) {
    let before = null
    let after = null
    let mapPath = MAP_PATH
    let onlyRegistration = false
    for (let i = 0; i < argv.length; i += 1) {
        if (argv[i] === '--before') before = argv[++i]
        else if (argv[i] === '--after') after = argv[++i]
        else if (argv[i] === '--map') mapPath = argv[++i]
        else if (argv[i] === '--only-registration') onlyRegistration = true
        else usage(`unknown argument '${argv[i]}'`)
    }
    if (!before || !after) usage('both --before and --after are required')
    let map
    try {
        map = JSON.parse(git(['show', `${after}:${mapPath}`], true)).entries
    } catch (error) {
        usage(`cannot read the move map ${mapPath} at ${after}: ${error.message.split('\n')[0]}`)
    }
    // The batch is the map entries this range adds: those the map at `--before` already holds belong
    // to an earlier batch, proved against its own range.
    let earlier = []
    try {
        earlier = JSON.parse(git(['show', `${before}:${mapPath}`], true)).entries
    } catch {
        earlier = []
    }
    const keyOf = (entry) => `${entry.old ?? ''}\0${entry.new ?? ''}`
    const known = new Set(earlier.map(keyOf))
    map = map.filter((entry) => !known.has(keyOf(entry)))
    const a = readTree(before)
    const b = readTree(after)
    const problems = []

    // The registration check is the half a batch can fail without the map being wrong: a name the
    // tree held before and does not hold after is a removal or a rename, and each of them has to be
    // a row of the map this batch adds. A batch that declares nothing is the case this exists for --
    // the run that comes later cannot tell a deliberate removal from a lost entry, so the push is
    // where the name is still in hand.
    if (onlyRegistration) {
        const declared = new Map()
        for (const entry of map) {
            if (typeof entry.old === 'string' && entry.old !== '') declared.set(entry.old, entry)
        }
        for (const name of a.byName.keys()) {
            if (b.byName.has(name)) continue
            if (declared.has(name)) continue
            const row = `{"old": ${JSON.stringify(name)}, "new": "<the name it now has>", "plan": "<the plan file that holds it>", "split": false}`
            const gone = `{"old": ${JSON.stringify(name)}, "removed": true, "why": "<one sentence: why it left>"}`
            problems.push(
                `${name}: this batch removes or renames it and ${mapPath} declares no row for it -- write ${row} if it moved, or ${gone} if it is gone, in this batch's commits`,
            )
        }
        for (const problem of problems) console.log(`[moved-entries] ${problem}`)
        console.log(
            `[moved-entries] ${problems.length === 0 ? 'every entry this batch removes or renames is declared' : `${problems.length} entry(s) removed or renamed with no row`} ` +
                `(${a.total} entries before, ${b.total} after, ${map.length} row(s) this batch adds)`,
        )
        return problems.length === 0 ? 0 : 1
    }

    const splits = map.filter((entry) => entry.split === true).length
    const merges = map.filter((entry) => entry.merged === true).length
    const removeds = map.filter((entry) => entry.removed === true).length
    const addeds = map.filter((entry) => entry.added === true).length
    if (b.total !== a.total + splits - merges - removeds + addeds) {
        problems.push(
            `entry count: ${a.total} before, ${b.total} after; expected ${a.total + splits - merges - removeds + addeds} (${a.total} + ${splits} split - ${merges} merged - ${removeds} removed + ${addeds} added)`,
        )
    }
    for (const entry of map) {
        if (entry.added === true) {
            if (entry.old !== undefined) problems.push(`${entry.new}: an added entry has no source, and the map names ${entry.old}`)
            if (typeof entry.why !== 'string' || entry.why.trim() === '') problems.push(`${entry.new}: an added entry says why it is new ('why' is missing)`)
            const beforeRows = a.byName.get(entry.new) || []
            const afterRows = b.byName.get(entry.new) || []
            if (beforeRows.length !== 0) problems.push(`${entry.new}: ${beforeRows.length} entries before the batch; an added entry is new`)
            if (afterRows.length !== 1) problems.push(`${entry.new}: ${afterRows.length} entries after, expected exactly one`)
            if (afterRows.length === 1 && entry.plan !== undefined && afterRows[0].file !== entry.plan) problems.push(`${entry.new}: found in ${afterRows[0].file}, the map says ${entry.plan}`)
            continue
        }
        if (entry.removed === true) {
            if (entry.new !== undefined) problems.push(`${entry.old}: a removed entry has no successor, and the map names ${entry.new}`)
            if (typeof entry.why !== 'string' || entry.why.trim() === '') problems.push(`${entry.old}: a removed entry says why it went ('why' is missing)`)
            const olds = a.byName.get(entry.old) || []
            const after = b.byName.get(entry.old) || []
            if (olds.length !== 1) problems.push(`${entry.old}: ${olds.length} entries before, expected exactly one (a removed entry is one entry that leaves)`)
            if (after.length !== 0) problems.push(`${entry.old}: ${after.length} entries after the batch; a removed entry leaves none`)
            if (olds.length === 1) {
                const oldRun = effectiveFields(olds[0].plan, olds[0].text)
                const caseName = oldRun.get('case')
                if (caseName === undefined) {
                    problems.push(`${entry.old}: it ran no case before, so there is no writer whose absence could be checked`)
                } else {
                    const gone = caseFile(olds[0].file, caseName)
                    // A writer is an entry that runs the same program. A file the batch keeps running
                    // from an entry that ran it before the batch is not this entry's writer -- the
                    // case file is shared, and the entry that left is one of its callers. A name that
                    // did not run it before and runs it after is: the program was asked for again
                    // under another name while this map says the entry is gone.
                    const runners = (tree) => {
                        const names = []
                        for (const [full, entries] of tree.byName) {
                            for (const e of entries) {
                                const run = effectiveFields(e.plan, e.text)
                                const other = run.get('case')
                                if (other !== undefined && caseFile(e.file, other) === gone) names.push(full)
                            }
                        }
                        return names
                    }
                    const beforeErrors = runners(a).filter((full) => full !== entry.old)
                    const newcomers = runners(b).filter((full) => !beforeErrors.includes(full))
                    if (newcomers.length > 0) {
                        problems.push(
                            `${entry.old}: removed, and ${gone} is still run by ${newcomers.slice(0, 3).join(', ')}${newcomers.length > 3 ? ` and ${newcomers.length - 3} more` : ''} (a removed entry has no writer left)`,
                        )
                    }
                }
            }
            continue
        }
        const olds = a.byName.get(entry.old) || []
        const news = b.byName.get(entry.new) || []
        const oldAfter = b.byName.get(entry.old) || []
        if (olds.length !== 1) problems.push(`${entry.old}: ${olds.length} entries before, expected exactly one`)
        if (news.length !== 1) problems.push(`${entry.new}: ${news.length} entries after, expected exactly one`)
        if (entry.split === true ? oldAfter.length !== 1 : oldAfter.length !== 0) {
            problems.push(`${entry.old}: ${oldAfter.length} entries after; ${entry.split === true ? 'a split entry keeps exactly one' : 'a moved entry leaves none'}`)
        }
        if (olds.length === 1 && news.length === 1 && entry.derived !== true && entry.merged !== true) {
            if (news[0].file !== entry.plan) problems.push(`${entry.new}: found in ${news[0].file}, the map says ${entry.plan}`)
            const oldRun = effectiveFields(olds[0].plan, olds[0].text)
            const newRun = effectiveFields(news[0].plan, news[0].text)
            const changed = [...new Set([...oldRun.keys(), ...newRun.keys()])].filter(
                (key) => key !== 'name' && (oldRun.get(key) ?? null) !== (newRun.get(key) ?? null),
            )
            if (changed.length === 1 && changed[0] === 'case') {
                // The case moved with the entry; that is a location only when the file it names kept
                // every byte. Any other field that changed was already reported above.
                const oldCase = oldRun.get('case')
                const newCase = newRun.get('case')
                if (oldCase === undefined || newCase === undefined) {
                    problems.push(`${entry.new}: differs from ${entry.old} as it was in ${olds[0].file}: one of the two names no case (a moved entry runs the same case)`)
                } else {
                    const oldFile = caseFile(olds[0].file, oldCase)
                    const newFile = caseFile(news[0].file, newCase)
                    const oldBytes = blobAt(before, oldFile)
                    const newBytes = blobAt(after, newFile)
                    if (oldBytes === null || newBytes === null) {
                        problems.push(`${entry.new}: its case is ${newFile}, and ${oldBytes === null ? `${oldFile} is not in the tree before` : `${newFile} is not in the tree after`}`)
                    } else if (!oldBytes.equals(newBytes)) {
                        problems.push(`${entry.new}: its case moved from ${oldFile} to ${newFile}, and the two files are not byte-identical (a case line is a location only when the case is the same bytes)`)
                    }
                }
            } else if (changed.length > 0) {
                const detail = changed.slice(0, 3).map((key) => `${key} ${shown(oldRun.get(key))} -> ${shown(newRun.get(key))}`).join(', ')
                const more = changed.length > 3 ? ` and ${changed.length - 3} more` : ''
                problems.push(`${entry.new}: differs from ${entry.old} as it was in ${olds[0].file}: ${detail}${more} (a moved entry is the same run: every field's value, written or inherited, must be the same)`)
            }
        }
    }
    for (const [name, entries] of b.byName) {
        // A name that was already declared twice before the batch is not the batch's doing.
        if (entries.length > 1 && entries.length > (a.byName.get(name) || []).length) problems.push(`${name}: declared ${entries.length} times after the batch (${entries.map((e) => e.file).join(', ')})`)
    }

    for (const problem of problems) console.log(`[moved-entries] ${problem}`)
    console.log(
        `[moved-entries] ${map.length} map entr${map.length === 1 ? 'y' : 'ies'} (${splits} split, ${merges} merged, ${removeds} removed, ${addeds} added), ` +
            `${a.total} entries before, ${b.total} after: ${problems.length === 0 ? 'the batch holds' : `${problems.length} problem(s)`}`,
    )
    return problems.length === 0 ? 0 : 1
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}