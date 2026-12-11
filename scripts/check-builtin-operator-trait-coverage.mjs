#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every built-in operator says what it does with the resources it touches, and one statement says it.
 *
 * `registerBuiltinOperatorTraits` (`src/kernel/builtin/executors/builtin.cpp`) writes a record per
 * operator. An operator's purity comes from one of two lists: `kAccessFree` (the ones that touch no
 * resource at all) and `kConversions` (one value in, one value out, read from `kConversions` rather
 * than listed again). An operator in neither list is state-only or effectful, and
 * `OperatorTable::set` resets its access list (`src/kernel/core/operator_table.cpp`: "the word
 * replaces an empty access list"), so what it really touches must be itemized by
 * `declareBuiltinOperatorResources` (`builtin_semantics.cpp`): the assignment family through
 * `storesIntoCell`, the rest by its own `declareResources`. A handful of operators (`op/copy`,
 * `op/cast`, `op/enter`, `op/fill`, `op/access`, `op/access_key`) say it with a statement of their
 * own instead, `registry.set(uri, {...})` beside the kernel that runs them.
 *
 * An operator that ends up in none of those places is refused at load by
 * `requireDeclaredBuiltinAccesses` ("an operator that itemizes none was read as writing the global
 * resource", `builtin.cpp`). That refusal is a load-time reading: it needs a build, it names the
 * first offender only, and it cannot be asked of a tree without one. This check reads the same
 * invariant off the sources, so "is any operator missing its declaration" is answerable before a
 * build and the whole difference can be listed instead of met one failure at a time.
 *
 *   node scripts/check-builtin-operator-trait-coverage.mjs [--root <dir>] [--list-all]
 *   node scripts/check-builtin-operator-trait-coverage.mjs --explain <uri>
 *   node scripts/check-builtin-operator-trait-coverage.mjs --selftest
 *
 * The key set is read from the code, never written here: the operators the built-in executor
 * implements (`makeOpsImplMap`'s own rows plus the conversions `kConversions` contributes) are the
 * rows the load walks. Each key must be declared once. The readings are --
 *
 *   - missing     a key in none of the statements above (the load would refuse it),
 *   - twice       a key two statements declare. The record keeps the first statement it is given,
 *                 so the second one either does nothing or disagrees with the first. A twice entry
 *                 is **known** when the table below names it and **new** otherwise: known entries
 *                 are accepted readings with a reason, new ones are findings.
 *   - extra       a name a statement declares that no implementation has. Informational: a few are
 *                 deliberate, such as `std:mark/isolate` (the fault boundary's own URI) and
 *                 `std:op/extent_of` (an operator answered where it is built, so it has no kernel).
 *
 * The reading is "0 missing, 0 new twice". A known entry does not fail the run: it is a statement
 * about the tree that the tree still matches, and the way an entry leaves the table is the way it
 * enters it -- by hand, with the line it names gone. A known entry whose line is gone is reported
 * as `stale` so the next reader drops it instead of carrying it. The table holds only entries a
 * card or a design note explains, and every entry names the one that explains it; an entry is
 * never added to make a run green, because **adding one is opening a card**.
 *
 * The rule behind both lists is one sentence, and it is why this check reads statements rather than
 * names: **a row in the pure list states the record's `uses` clause**, and `stateUsesInRecord`
 * keeps the first clause written (`operator_table.cpp`, "A record that already states a clause
 * keeps it"). So a line that looks dead can be the line that speaks first, and the statement below
 * it never reaches the record. `op/set_index_in_place` is exactly that shape today.
 *
 * `--explain <uri>` prints where one operator is written -- each list and statement that names it,
 * with its `file:line` -- and what the classification above makes of it. It prints at most five of
 * those places and says how many more there are, so the answer fits one screen however many
 * statements an operator has; `--list-all` prints every one. It changes no reading and exits 0
 * whatever it finds. `--root` reads another checkout. `--list-all` prints every line of each class
 * in the reading; by default the first few are printed, because the counts are the reading and the
 * list is for whoever fixes one. `--selftest` runs the three cases for the card rule above and
 * exits without reading the tree.
 *
 * This is a reading, not a gate: nothing calls it, `scripts/guards-baseline.json` holds no number
 * for it, and it prints no `guard-count:` line (design rule 17: a new gauge runs on request).
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const NAME = 'check-builtin-operator-trait-coverage'
const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

const BUILTIN = 'src/kernel/builtin/executors/builtin.cpp'
const SEMANTICS = 'src/kernel/builtin/executors/builtin_semantics.cpp'
/** The prefix `storesIntoCell` recognizes: the assignment family is itemized by its loop. */
const CELL_PREFIX = 'op/assn'
/** The one subexpression whose prefix `storesIntoCell` tests, read rather than assumed. */
const STORES_INTO_CELL = /name\.starts_with\(\s*"([^"]+)"\s*\)/

/**
 * The twice entries the tree is allowed to have, each with the reason it is allowed. A known entry
 * that the tree no longer shows is reported as stale; a twice entry that is not here is a finding.
 *
 * The table holds entries a card or a design note explains, and every entry names the one that
 * explains it (the script refuses to run with an entry that names none). An entry is never added to
 * make a run green: **adding one is opening a card**. This is the difference between a known
 * failure and a suppressed one -- the entry has to stand up on its own, which is what the stale
 * reading is for.
 */
const KNOWN_TWICE = new Map([
    [
        'op/set_index_in_place',
        'the pure list states the record\'s uses clause first, so the RMW statement below never ' +
            'reaches the record (C-1210-1007: the declaration layer reads "touches nothing", the ' +
            'facts layer reads ReadModifyWrite)'
    ]
])

/**
 * The known entries that name no card. Adding a known entry is opening a card, so the reason it
 * carries is where the number belongs; an entry without one is a suppression, and this says so.
 */
function knownEntriesWithoutCard(table) {
    const bare = []
    for (const [uri, reason] of table) {
        if (!/[A-Z]-\d{4}-\d{3,4}/.test(reason)) {
            bare.push(uri)
        }
    }
    return bare
}

const wantsSelftest = process.argv.includes('--selftest')
const bareKnown = knownEntriesWithoutCard(KNOWN_TWICE)
if (bareKnown.length > 0 && !wantsSelftest) {
    for (const uri of bareKnown) {
        console.error(
            `[${NAME}] known entry ${uri} names no card (C-YYYY-NNN): adding a known entry is ` +
                'opening a card, so the reason carries its number'
        )
    }
    process.exit(2)
}

/**
 * The cases for the reading this file makes of itself. They are here because a rule about the
 * table has to be checkable without editing the table: a copy of this script with the card number
 * removed is what proved the rule by hand, and that proof does not survive in the tree.
 */
if (wantsSelftest) {
    const cases = [
        {
            what: 'an entry whose reason names no card is refused',
            got: knownEntriesWithoutCard(new Map([['op/x', 'it was always like this']])),
            want: ['op/x']
        },
        {
            what: 'an entry whose reason names its card passes',
            got: knownEntriesWithoutCard(new Map([['op/x', 'the record speaks first (C-1210-1007)']])),
            want: []
        },
        {
            what: 'every entry in this file names a card',
            got: knownEntriesWithoutCard(KNOWN_TWICE),
            want: []
        }
    ]
    let failed = 0
    for (const item of cases) {
        const same = JSON.stringify(item.got) === JSON.stringify(item.want)
        if (!same) {
            failed += 1
            console.log(
                `[${NAME}] selftest FAILED: ${item.what}: got ${JSON.stringify(item.got)}, ` +
                    `want ${JSON.stringify(item.want)}`
            )
        }
    }
    if (failed > 0) {
        console.log(`[${NAME}] selftest: ${failed} of ${cases.length} case(s) failed`)
        process.exit(1)
    }
    console.log(`[${NAME}] selftest: ${cases.length} of ${cases.length} case(s) pass`)
    process.exit(0)
}

const argv = process.argv.slice(2)
let rootArg = HERE
let listAll = false
let explainUri = null
for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === '--root') {
        rootArg = argv[i + 1]
        i += 1
    } else if (argv[i] === '--list-all') {
        listAll = true
    } else if (argv[i] === '--explain') {
        explainUri = argv[i + 1]
        i += 1
        if (!explainUri) {
            console.error(`[${NAME}] --explain takes a uri, for example --explain op/add_i`)
            process.exit(2)
        }
    } else if (argv[i] === '--help' || argv[i] === '-h') {
        console.log(
            `usage: node scripts/${NAME}.mjs [--root <dir>] [--list-all] ` +
                '[--explain <uri>] [--selftest]'
        )
        process.exit(0)
    } else {
        console.error(`[${NAME}] unknown argument: ${argv[i]}`)
        process.exit(2)
    }
}
const ROOT = path.resolve(rootArg)

function read(rel) {
    const file = path.join(ROOT, rel)
    if (!fs.existsSync(file)) {
        console.error(`[${NAME}] missing source: ${rel}`)
        process.exit(2)
    }
    return fs.readFileSync(file, 'utf8')
}

/**
 * The text with comments blanked, offsets preserved. A URI in a comment is an explanation, not a
 * declaration: several operators are named in the prose around them, some of them as "the entry
 * that was here was wrong", and counting those would read the prose as code.
 */
function withoutComments(text) {
    const out = text.split('')
    let i = 0
    let quote = null
    while (i < out.length) {
        const c = out[i]
        const d = out[i + 1]
        if (quote) {
            if (c === '\\') {
                i += 2
                continue
            }
            if (c === quote) {
                quote = null
            }
            i += 1
            continue
        }
        if (c === '"' || c === "'") {
            quote = c
            i += 1
            continue
        }
        if (c === '/' && d === '/') {
            while (i < out.length && out[i] !== '\n') {
                out[i] = ' '
                i += 1
            }
            continue
        }
        if (c === '/' && d === '*') {
            out[i] = ' '
            out[i + 1] = ' '
            i += 2
            while (i < out.length && !(out[i] === '*' && out[i + 1] === '/')) {
                if (out[i] !== '\n') {
                    out[i] = ' '
                }
                i += 1
            }
            if (i < out.length) {
                out[i] = ' '
                out[i + 1] = ' '
                i += 2
            }
            continue
        }
        i += 1
    }
    return out.join('')
}

/** The offsets of the braced body that follows `needle`. */
function bracedRange(code, needle) {
    const at = code.indexOf(needle)
    if (at < 0) {
        console.error(`[${NAME}] could not find ${needle}`)
        process.exit(2)
    }
    const open = code.indexOf('{', at)
    if (open < 0) {
        console.error(`[${NAME}] ${needle} has no body`)
        process.exit(2)
    }
    let depth = 0
    for (let i = open; i < code.length; i += 1) {
        if (code[i] === '{') {
            depth += 1
        } else if (code[i] === '}') {
            depth -= 1
            if (depth === 0) {
                return { from: open + 1, to: i }
            }
        }
    }
    console.error(`[${NAME}] ${needle}'s body is not closed`)
    process.exit(2)
}

const builtinRaw = read(BUILTIN)
const semanticsRaw = read(SEMANTICS)
const builtin = withoutComments(builtinRaw)
const semantics = withoutComments(semanticsRaw)

/** The body text of a range, as the extractors below want it. */
const bodyOf = (code, needle) => {
    const r = bracedRange(code, needle)
    return code.slice(r.from, r.to)
}

// The operators the built-in executor implements: its own rows ...
const implKeys = []
for (const m of bodyOf(builtin, 'makeOpsImplMap()').matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)) {
    implKeys.push(m[1])
}
// ... plus the conversions, which `makeOpsImplMap` adds from `kConversions`.
const conversionRows = []
for (const m of bodyOf(builtin, 'kConversions[]').matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)) {
    conversionRows.push(m[1])
}
// The operators that touch no resource at all.
const accessFree = []
for (const m of bodyOf(builtin, 'kAccessFree').matchAll(/^\s*"([^"]+)"\s*,?\s*$/gm)) {
    accessFree.push(m[1])
}

// The operators the resources entry itemizes, by name; the assignment family arrives by prefix.
const itemized = new Map()
const resourcesBody = bodyOf(semantics, 'void declareBuiltinOperatorResources(')
for (const m of resourcesBody.matchAll(/"((?:std:)?[a-z_]+\/[A-Za-z0-9_/]+)"/g)) {
    const uri = m[1]
    const name = uri.startsWith('std:') ? uri.slice('std:'.length) : uri
    const family = ['op/', 'io/', 'profiler/', 'mark/'].some((p) => name.startsWith(p))
    if (family) {
        itemized.set(name, (itemized.get(name) ?? 0) + 1)
    }
}
const stores = semantics.match(STORES_INTO_CELL)
const cellPrefix = stores ? stores[1] : CELL_PREFIX

// The operators that answer with a statement of their own rather than a list.
const ownStatement = new Map()
for (const m of builtin.matchAll(/registry\.set\(\s*"(std:[^"]+)"\s*,\s*\{([^}]*)\}\s*\)/g)) {
    const words = m[2]
    const pure = /\.pure\s*=\s*true/.test(words)
    const effectful =
        /\.(?:stateOnly|callsGraphs|readsGraphs)\s*=\s*true/.test(words) ||
        /\.pure\s*=\s*false/.test(words)
    ownStatement.set(m[1].slice('std:'.length), { pure, effectful })
}
const ownPure = new Set()
const ownEffectful = new Set()
for (const [uri, words] of ownStatement) {
    if (words.pure) {
        ownPure.add(uri)
    }
    if (words.effectful) {
        ownEffectful.add(uri)
    }
}

const keys = [...new Set([...implKeys, ...conversionRows])]
const implSet = new Set(implKeys)
const conversionSet = new Set(conversionRows)
const pureSet = new Set([...accessFree, ...conversionRows, ...ownPure])

const missing = []
const twice = []
const byClass = { pure: 0, itemized: 0, own: 0 }
for (const key of keys) {
    const isPure = pureSet.has(key)
    const isItemized = itemized.has(key) || key.startsWith(cellPrefix) || ownEffectful.has(key)
    if (isPure && isItemized) {
        twice.push(key)
    } else if (isPure) {
        byClass.pure += 1
    } else if (isItemized) {
        byClass.itemized += 1
    } else if (ownStatement.has(key)) {
        byClass.own += 1
    } else {
        missing.push(key)
    }
}
// A name declared twice inside one list is the same class of reading as a name declared by two.
const repeatedIn = (names, list) => {
    const seen = new Set()
    for (const name of names) {
        if (seen.has(name)) {
            twice.push(`${name} (twice in ${list})`)
        }
        seen.add(name)
    }
}
repeatedIn(accessFree, 'kAccessFree')
repeatedIn(conversionRows, 'kConversions')

const knownTwice = []
const newTwice = []
for (const entry of twice) {
    const name = entry.split(' ')[0]
    if (KNOWN_TWICE.has(name) && !entry.includes('(')) {
        knownTwice.push(name)
    } else {
        newTwice.push(entry)
    }
}
const staleKnown = [...KNOWN_TWICE.keys()].filter((name) => !knownTwice.includes(name))

/** Names a statement declares that no implementation has. Some are deliberate (see the doc). */
const extra = []
const declaredNames = [
    ...accessFree.map((name) => ({ name, list: 'kAccessFree' })),
    ...[...itemized.keys()].map((name) => ({ name, list: 'declareBuiltinOperatorResources' })),
    ...[...ownStatement.keys()].map((name) => ({ name, list: 'registry.set' }))
]
for (const entry of declaredNames) {
    if (!implSet.has(entry.name) && !conversionSet.has(entry.name)) {
        extra.push(entry)
    }
}

const lineOf = (code, offset) => code.slice(0, offset).split('\n').length

/**
 * Where one operator is written: each source line that names it, and the list or statement the line
 * sits in. The segments are the bodies the extractors above read, turned back into line ranges.
 */
function explain(uri) {
    const name = uri.startsWith('std:') ? uri.slice('std:'.length) : uri
    const segment = (code, source, label, needle) => {
        const r = bracedRange(code, needle)
        return { source, label, from: lineOf(code, r.from), to: lineOf(code, r.to) }
    }
    const where = [
        segment(builtin, BUILTIN, 'kConversions', 'kConversions[]'),
        segment(builtin, BUILTIN, 'makeOpsImplMap', 'makeOpsImplMap()'),
        segment(builtin, BUILTIN, 'kAccessFree', 'kAccessFree'),
        segment(
            builtin,
            BUILTIN,
            'registerBuiltinOperatorTraits',
            'void registerBuiltinOperatorTraits('
        ),
        segment(
            semantics,
            SEMANTICS,
            'declareBuiltinOperatorResources',
            'void declareBuiltinOperatorResources('
        )
    ]
    const quoted = [`"${name}"`, `"std:${name}"`, `"${uri}"`].filter(
        (form, i, all) => all.indexOf(form) === i
    )
    const hits = []
    const scan = (text, source) => {
        const lines = text.split('\n')
        for (let i = 0; i < lines.length; i += 1) {
            if (!quoted.some((form) => lines[i].includes(form))) {
                continue
            }
            const line = i + 1
            const found = where.find((s) => s.source === source && line >= s.from && line <= s.to)
            hits.push({
                at: `${source}:${line}`,
                label: found ? found.label : '(outside the bodies this check reads)',
                text: lines[i].trim()
            })
        }
    }
    scan(builtin, BUILTIN)
    scan(semantics, SEMANTICS)

    const isKey = keys.includes(name)
    const isPure = pureSet.has(name)
    const isItemized = itemized.has(name) || name.startsWith(cellPrefix) || ownEffectful.has(name)
    const extraEntry = extra.find((e) => e.name === name)
    let verdict = 'not an operator of the built-in executor (no implementation row, no conversion)'
    if (isKey && isPure && isItemized) {
        verdict = KNOWN_TWICE.has(name)
            ? 'twice (known): declared pure and itemized; the known table says why'
            : 'twice (new): declared pure and itemized'
    } else if (isKey && isPure) {
        verdict = 'pure'
    } else if (isKey && isItemized) {
        verdict = 'itemized'
    } else if (extraEntry) {
        verdict = `extra: ${extraEntry.list} names it, no implementation has it`
    }

    const own = ownStatement.get(name)
    const ownWords = own
        ? [own.pure ? 'pure' : '', own.effectful ? 'effect word' : ''].filter(Boolean).join(', ')
        : ''
    const rows = accessFree.filter((n) => n === name).length
    console.log(`[${NAME}] ${uri}`)
    console.log(`[${NAME}]   verdict: ${verdict}`)
    console.log(`[${NAME}]   implementation row: ${implSet.has(name) ? 'yes' : 'no'}`)
    console.log(`[${NAME}]   conversion row: ${conversionSet.has(name) ? 'yes' : 'no'}`)
    console.log(`[${NAME}]   kAccessFree: ${rows > 0 ? `yes (${rows} row(s))` : 'no'}`)
    console.log(
        `[${NAME}]   declareBuiltinOperatorResources: ${
            itemized.has(name) ? `yes (${itemized.get(name)} row(s))` : 'no'
        }${name.startsWith(cellPrefix) ? ' + the assignment family by prefix' : ''}`
    )
    console.log(`[${NAME}]   registry.set statement: ${own ? `yes (${ownWords})` : 'no'}`)
    if (hits.length === 0) {
        console.log(`[${NAME}]   no source line names it`)
    } else {
        // Five is what leaves the reading on one screen beside the counts above; an operator with
        // twenty statements is a question, and the tail of its list is what `--list-all` is for.
        const shown = listAll ? hits : hits.slice(0, 5)
        console.log(`[${NAME}]   written at: ${hits.length} line(s)`)
        for (const hit of shown) {
            const text = hit.text.length > 110 ? `${hit.text.slice(0, 107)}...` : hit.text
            console.log(`[${NAME}]     ${hit.at}  [${hit.label}]  ${text}`)
        }
        if (shown.length < hits.length) {
            const more = hits.length - shown.length
            console.log(`[${NAME}]     (${more} more, --list-all for every one)`)
        }
    }
    process.exit(0)
}

if (explainUri) {
    explain(explainUri)
}

function show(list, label) {
    if (list.length === 0) {
        return
    }
    const shown = listAll ? list : list.slice(0, 5)
    for (const entry of shown) {
        const text = typeof entry === 'string' ? entry : `${entry.name} (${entry.list})`
        console.log(`[${NAME}]   ${label}: ${text}`)
    }
    if (shown.length < list.length) {
        console.log(`[${NAME}]   (${list.length - shown.length} more, --list-all for every one)`)
    }
}

console.log(
    `[${NAME}] key(s) from the code: ${keys.length} operator(s) ` +
        `(${implKeys.length} implemented, ${conversionRows.length} conversion(s))`
)
console.log(
    `[${NAME}] pure: ${byClass.pure} ` +
        `(kAccessFree ${accessFree.length}, kConversions ${conversionRows.length}, ` +
        `statements of its own ${ownPure.size})`
)
console.log(
    `[${NAME}] itemized: ${byClass.itemized} (declareBuiltinOperatorResources ${itemized.size})`
)
if (byClass.own > 0) {
    console.log(`[${NAME}] answered by a statement of its own: ${byClass.own}`)
}
console.log(`[${NAME}] ${missing.length} operator(s) declare neither purity nor a resource list`)
show(missing, 'missing')
console.log(
    `[${NAME}] ${twice.length} declaration(s) written twice: ${knownTwice.length} known, ` +
        `${newTwice.length} new`
)
for (const name of knownTwice) {
    console.log(`[${NAME}]   known: ${name} -- ${KNOWN_TWICE.get(name)}`)
}
show(newTwice, 'new')
console.log(`[${NAME}] ${staleKnown.length} known entr(y/ies) the tree no longer shows`)
show(staleKnown, 'stale')
console.log(`[${NAME}] ${extra.length} name(s) a statement declares that no implementation has`)
show(extra, 'extra')

if (missing.length > 0 || newTwice.length > 0) {
    console.log(
        `[${NAME}] the reading is ${missing.length} missing and ${newTwice.length} new twice; ` +
            `both are 0${knownTwice.length > 0 ? ` (${knownTwice.length} known)` : ''}`
    )
    process.exit(1)
}
console.log(
    `[${NAME}] every operator is declared once: 0 missing, 0 new twice` +
        `${knownTwice.length > 0 ? ` (${knownTwice.length} known)` : ''}` +
        `${staleKnown.length > 0 ? `, ${staleKnown.length} stale known to drop` : ''}`
)
process.exit(0)