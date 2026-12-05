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
//      byte-identical to its source (an entry the map marks `derived` is a copy made from its
//      source with the time bound taken out, so only its presence is checked), apart from where it
//      lives, its `name` line and its `case` line: the entry text is cut the one way
//      (`scripts/lib/plan-entry-text.mjs`) from both trees and compared. The `case` line is a
//      location as well, but only when the file behind it did not change: a batch that moves an
//      entry and its case file together is accepted when the two files are the same bytes -- the
//      reading `git diff --find-renames=100% --name-status` calls a rename. A `case` line whose
//      file gained or lost a byte is a substantive change, not a move;
//   2. the number of entries across every plan under `test/plans` is the same before and after,
//      plus one for each entry the map marks `split` (an entry that also stays where it was,
//      without its time bound, so the moved copy is an addition);
//   3. every old name of the map resolves to exactly one entry before, and every new name to
//      exactly one entry after; a moved (not split) entry's old name is gone, a split entry's old
//      name is still one entry; and the batch declares no full name (`<plan id>/<entry name>`) twice
//      that was not already declared twice before it.
//
// It is run by hand for each batch and is in no gate. Exit 0 when the batch holds, 1 when it does
// not (every problem is printed), 2 on a usage error.

import { execFileSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { cutPlanText } from './lib/plan-entry-text.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const MAP_PATH = 'test/selection/moved-entries.json'

function usage(message) {
    console.error(`check-moved-entries: ${message}`)
    console.error('usage: node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--map <path>]')
    process.exit(2)
}

function git(args) {
    return execFileSync('git', args, { cwd: ROOT, encoding: 'utf8', maxBuffer: 1 << 28 })
}

/** Every entry of every plan under test/plans at a ref, keyed by full name; a name declared twice keeps both. */
function readTree(ref) {
    const files = git(['ls-tree', '-r', '--name-only', ref, '--', 'test/plans'])
        .split('\n')
        .filter((file) => file.endsWith('.plan.toml'))
    const byName = new Map()
    let total = 0
    for (const file of files) {
        const text = git(['show', `${ref}:${file}`])
        const cut = cutPlanText(text)
        const top = cut.lines.slice(0, cut.headers[0] ?? cut.lines.length).join('\n')
        const id = (top.match(/^id[ \t]*=[ \t]*"([^"]*)"/m) || [])[1] || path.posix.basename(file, '.plan.toml')
        for (const entry of cut.entries) {
            total += 1
            const full = `${id}/${entry.name}`
            if (!byName.has(full)) byName.set(full, [])
            byName.get(full).push({ file, text: entry.text })
        }
    }
    return { byName, total }
}

const nameless = (text) => text.replace(/^name[ \t]*=.*$/m, 'name = <name>')
/** The `case` line's value: the file the entry runs, named relative to the plan the entry lives in. */
function caseOf(text) {
    const found = text.match(/^case[ \t]*=[ \t]*"([^"]*)"[ \t]*$/m)
    return found === null ? null : found[1]
}
const caseless = (text) => text.replace(/^case[ \t]*=[ \t]*"[^"]*"[ \t]*$/m, 'case = <case>')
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
    let map
    try {
        map = JSON.parse(git(['show', `${after}:${mapPath}`])).entries
    } catch (error) {
        usage(`cannot read the move map ${mapPath} at ${after}: ${error.message.split('\n')[0]}`)
    }
    // The batch is the map entries this range adds: those the map at `--before` already holds belong
    // to an earlier batch, proved against its own range.
    let earlier = []
    try {
        earlier = JSON.parse(git(['show', `${before}:${mapPath}`])).entries
    } catch {
        earlier = []
    }
    const known = new Set(earlier.map((entry) => `${entry.old}\0${entry.new}`))
    map = map.filter((entry) => !known.has(`${entry.old}\0${entry.new}`))
    const a = readTree(before)
    const b = readTree(after)
    const problems = []

    const splits = map.filter((entry) => entry.split === true).length
    const merges = map.filter((entry) => entry.merged === true).length
    if (b.total !== a.total + splits - merges) {
        problems.push(`entry count: ${a.total} before, ${b.total} after; expected ${a.total + splits - merges} (${a.total} + ${splits} split - ${merges} merged)`)
    }
    for (const entry of map) {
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
            if (nameless(olds[0].text) !== nameless(news[0].text)) {
                const oldCase = caseOf(olds[0].text)
                const newCase = caseOf(news[0].text)
                const apartFromTheCase = nameless(caseless(olds[0].text)) !== nameless(caseless(news[0].text))
                if (apartFromTheCase || oldCase === null || newCase === null) {
                    problems.push(`${entry.new}: differs from ${entry.old} as it was in ${olds[0].file} (a moved entry is byte-identical apart from its location, its name and the case file it names)`)
                } else {
                    // The case line moved; it is a location only when the file it names kept every
                    // byte. A `kind`, a `tier`, an `args`, a `desc` or a `verify_*` that changed
                    // above is already a problem, whatever the case did.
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
            }
        }
    }
    for (const [name, entries] of b.byName) {
        // A name that was already declared twice before the batch is not the batch's doing.
        if (entries.length > 1 && entries.length > (a.byName.get(name) || []).length) problems.push(`${name}: declared ${entries.length} times after the batch (${entries.map((e) => e.file).join(', ')})`)
    }

    for (const problem of problems) console.log(`[moved-entries] ${problem}`)
    console.log(
        `[moved-entries] ${map.length} map entr${map.length === 1 ? 'y' : 'ies'} (${splits} split, ${merges} merged), ` +
            `${a.total} entries before, ${b.total} after: ${problems.length === 0 ? 'the batch holds' : `${problems.length} problem(s)`}`,
    )
    return problems.length === 0 ? 0 : 1
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}
