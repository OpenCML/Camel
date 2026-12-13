#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reports the test entries a batch adds, removes and moves: the tree before and the tree after, two
// git refs.
//
//   node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--map <path in --after>]
//
// The entries are the `[[tests]]` of every plan under `test/plans`, each named
// `<plan id>/<entry name>`. The two trees' name sets are compared and the answer is a list:
//
//   - added: a name the tree after holds and the tree before does not;
//   - removed: a name the tree before holds and the tree after does not;
//   - moved: a row of the move map (`test/selection/moved-entries.json`, read from `--after`, the
//     rows this range adds) that carries an `old` and a `new` name. The two names are listed as one
//     move, not as a removal and an addition. A row marked `added` or `removed` stays in its list,
//     and its `why` is printed beside the name.
//
// A moved row is also read: the entry text is cut the one way (`scripts/lib/plan-entry-text.mjs`)
// from both trees and its fields are read with what they inherit resolved into them -- a field the
// entry does not write is read from its plan's `[defaults]` table, and `tier` also from the plan's
// own layer -- and the two readings are compared field by field. Where a plan file spells a value is
// not a difference. `name` is the entry's address and `case` names the file it runs; a case that
// moved with the entry is the same run when the two files are the same bytes. A row whose entry
// differs, whose plan is not the one the map names, or whose name does not resolve to one entry on
// each side is printed as a `note` line under the lists (a `derived` or `merged` row is checked for
// presence only). A full name declared twice that was not declared twice before is a note too.
//
// The names the batch's rows declare are read against the plans after: a new name (an `added` row, or
// the `new` of a move) that no plan defines, and an old name (a `removed` row, or the `old` of a move
// that neither splits nor merges) that a plan still defines, are listed under their own heading.
//
// The output is a report. It is read by the person who pushes and by the promotion, and no count or
// note makes the run fail: exit 0 whatever the lists hold, exit 2 on a usage error.

import { execFileSync } from './lib/child-process.mjs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { cutPlanText } from './lib/plan-entry-text.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const MAP_PATH = 'test/selection/moved-entries.json'
const LAYERS = new Set(['fast', 'slow', 'milestone'])

function usage(message) {
    console.error(`check-moved-entries: ${message}`)
    console.error('usage: node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--map <path>]')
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

/** A moved row read: what differs between the entry before and the entry after, as note lines. */
function notesOfMove(entry, a, b, before, after) {
    const notes = []
    const olds = a.byName.get(entry.old) || []
    const news = b.byName.get(entry.new) || []
    const oldAfter = b.byName.get(entry.old) || []
    if (olds.length !== 1) notes.push(`${entry.old}: ${olds.length} entries before, the map expects exactly one`)
    if (news.length !== 1) notes.push(`${entry.new}: ${news.length} entries after, the map expects exactly one`)
    if (entry.split === true ? oldAfter.length !== 1 : entry.merged !== true && oldAfter.length !== 0) {
        notes.push(`${entry.old}: ${oldAfter.length} entries after; the map says ${entry.split === true ? 'a split entry keeps exactly one' : 'a moved entry leaves none'}`)
    }
    if (olds.length !== 1 || news.length !== 1 || entry.derived === true || entry.merged === true) return notes
    if (news[0].file !== entry.plan) notes.push(`${entry.new}: found in ${news[0].file}, the map says ${entry.plan}`)
    const oldRun = effectiveFields(olds[0].plan, olds[0].text)
    const newRun = effectiveFields(news[0].plan, news[0].text)
    const changed = [...new Set([...oldRun.keys(), ...newRun.keys()])].filter(
        (key) => key !== 'name' && (oldRun.get(key) ?? null) !== (newRun.get(key) ?? null),
    )
    if (changed.length === 1 && changed[0] === 'case') {
        const oldCase = oldRun.get('case')
        const newCase = newRun.get('case')
        if (oldCase === undefined || newCase === undefined) {
            notes.push(`${entry.new}: differs from ${entry.old} as it was in ${olds[0].file}: one of the two names no case`)
        } else {
            const oldFile = caseFile(olds[0].file, oldCase)
            const newFile = caseFile(news[0].file, newCase)
            const oldBytes = blobAt(before, oldFile)
            const newBytes = blobAt(after, newFile)
            if (oldBytes === null || newBytes === null) {
                notes.push(`${entry.new}: its case is ${newFile}, and ${oldBytes === null ? `${oldFile} is not in the tree before` : `${newFile} is not in the tree after`}`)
            } else if (!oldBytes.equals(newBytes)) {
                notes.push(`${entry.new}: its case moved from ${oldFile} to ${newFile}, and the two files are not byte-identical`)
            }
        }
    } else if (changed.length > 0) {
        const detail = changed.slice(0, 3).map((key) => `${key} ${shown(oldRun.get(key))} -> ${shown(newRun.get(key))}`).join(', ')
        const more = changed.length > 3 ? ` and ${changed.length - 3} more` : ''
        notes.push(`${entry.new}: differs from ${entry.old} as it was in ${olds[0].file}: ${detail}${more}`)
    }
    return notes
}

function main(argv) {
    let before = null
    let after = null
    let mapPath = MAP_PATH
    for (let i = 0; i < argv.length; i += 1) {
        if (argv[i] === '--before') before = argv[++i]
        else if (argv[i] === '--after') after = argv[++i]
        else if (argv[i] === '--map') mapPath = argv[++i]
        else usage(`unknown argument '${argv[i]}'`)
    }
    if (!before || !after) usage('both --before and --after are required')
    let map = []
    try {
        map = JSON.parse(git(['show', `${after}:${mapPath}`], true)).entries
    } catch {
        map = []
    }
    // The batch is the map rows this range adds: those the map at `--before` already holds belong to
    // an earlier batch.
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

    const moves = map.filter((entry) => entry.added !== true && entry.removed !== true && typeof entry.old === 'string' && typeof entry.new === 'string')
    const whyOf = new Map()
    for (const entry of map) {
        if (typeof entry.why !== 'string' || entry.why.trim() === '') continue
        if (entry.added === true && typeof entry.new === 'string') whyOf.set(entry.new, entry.why.trim())
        if (entry.removed === true && typeof entry.old === 'string') whyOf.set(entry.old, entry.why.trim())
    }
    const movedFrom = new Set(moves.map((entry) => entry.old))
    const movedTo = new Set(moves.map((entry) => entry.new))
    const added = [...b.byName.keys()].filter((name) => !a.byName.has(name) && !movedTo.has(name)).sort()
    const removed = [...a.byName.keys()].filter((name) => !b.byName.has(name) && !movedFrom.has(name)).sort()
    const notes = []
    for (const entry of moves) notes.push(...notesOfMove(entry, a, b, before, after))
    for (const [name, entries] of b.byName) {
        // A name that was already declared twice before the batch is not the batch's doing.
        if (entries.length > 1 && entries.length > (a.byName.get(name) || []).length) notes.push(`${name}: declared ${entries.length} times after the batch (${entries.map((e) => e.file).join(', ')})`)
    }

    const mismatched = []
    for (const entry of map) {
        const keeps = entry.split === true || entry.merged === true
        if (typeof entry.new === 'string' && !b.byName.has(entry.new)) mismatched.push(`${entry.new} -- declared new, no plan defines it`)
        if (typeof entry.old === 'string' && !keeps && b.byName.has(entry.old)) mismatched.push(`${entry.old} -- declared gone, a plan still defines it`)
    }

    const out = []
    const list = (label, names, say) => {
        out.push(`[moved-entries] ${label} (${names.length})${names.length === 0 ? '' : ':'}`)
        for (const name of names) out.push(`[moved-entries]   ${say(name)}`)
    }
    list('added', added, (name) => `${name}${whyOf.has(name) ? ` -- ${whyOf.get(name)}` : ''}`)
    list('removed', removed, (name) => `${name}${whyOf.has(name) ? ` -- ${whyOf.get(name)}` : ''}`)
    list('moved', moves.map((entry) => `${entry.old} -> ${entry.new}`), (text) => text)
    for (const note of notes) out.push(`[moved-entries] note: ${note}`)
    if (mismatched.length > 0) list('names the table declares that the plans do not match', mismatched, (text) => text)
    out.push(`[moved-entries] ${a.total} entries before, ${b.total} after: ${added.length} added, ${removed.length} removed, ${moves.length} moved`)
    console.log(out.join('\n'))
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}
