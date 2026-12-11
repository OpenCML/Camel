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
 *
 * The key set is read from the code, never written here: the operators the built-in executor
 * implements (`makeOpsImplMap`'s own rows plus the conversions `kConversions` contributes) are the
 * rows the load walks. Each key must be declared once. The reading is two zeros --
 *
 *   - missing     a key in none of the statements above (the load would refuse it),
 *   - twice       a key two statements declare (the record keeps the first one it is given, so the
 *                 second is dead or a disagreement; `op/mem_blocks` was this case until it was
 *                 removed from the pure list, `builtin.cpp` "Listing it here as well was a leftover"),
 *   - extra       a name a statement declares that no implementation has. Informational: a few are
 *                 deliberate, such as `std:mark/isolate` (the fault boundary's own URI) and
 *                 `std:op/extent_of` (an operator answered where it is built, so it has no kernel).
 *
 * `--root` reads another checkout. `--list-all` prints every line of each class; by default the
 * first few are printed, because the counts are the reading and the list is for whoever fixes one.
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

const argv = process.argv.slice(2)
let rootArg = HERE
let listAll = false
for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === '--root') {
        rootArg = argv[i + 1]
        i += 1
    } else if (argv[i] === '--list-all') {
        listAll = true
    } else if (argv[i] === '--help' || argv[i] === '-h') {
        console.log(`usage: node scripts/${NAME}.mjs [--root <dir>] [--list-all]`)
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

/** The braced body that follows `needle`, braces matched. */
function bracedBody(code, needle) {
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
                return code.slice(open + 1, i)
            }
        }
    }
    console.error(`[${NAME}] ${needle}'s body is not closed`)
    process.exit(2)
}

const builtin = withoutComments(read(BUILTIN))
const semantics = withoutComments(read(SEMANTICS))

// The operators the built-in executor implements: its own rows ...
const implKeys = []
for (const m of bracedBody(builtin, 'makeOpsImplMap()').matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)) {
    implKeys.push(m[1])
}
// ... plus the conversions, which `makeOpsImplMap` adds from `kConversions`.
const conversionRows = []
for (const m of bracedBody(builtin, 'kConversions[]').matchAll(/^\s*\{\s*"([^"]+)"\s*,/gm)) {
    conversionRows.push(m[1])
}
// The operators that touch no resource at all.
const accessFree = []
for (const m of bracedBody(builtin, 'kAccessFree').matchAll(/^\s*"([^"]+)"\s*,?\s*$/gm)) {
    accessFree.push(m[1])
}

// The operators the resources entry itemizes, by name; the assignment family arrives by prefix.
const itemized = new Map()
const resourcesBody = bracedBody(semantics, 'void declareBuiltinOperatorResources(')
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
        // One record, two statements: `OperatorTable::set` keeps the first it is given, so the
        // second either has no effect or disagrees with the first. Both are findings.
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

const keyCount = keys.length
const pureWritten = accessFree.length + conversionRows.length
console.log(
    `[${NAME}] key(s) from the code: ${keyCount} operator(s) ` +
        `(${implKeys.length} implemented, ${conversionRows.length} conversion(s))`
)
console.log(
    `[${NAME}] pure: ${byClass.pure} ` +
        `(kAccessFree ${accessFree.length}, kConversions ${conversionRows.length}, ` +
        `statements of its own ${ownPure.size})`
)
console.log(`[${NAME}] itemized: ${byClass.itemized} (declareBuiltinOperatorResources ${itemized.size})`)
if (byClass.own > 0) {
    console.log(`[${NAME}] answered by a statement of its own: ${byClass.own}`)
}
console.log(`[${NAME}] ${missing.length} operator(s) declare neither purity nor a resource list`)
show(missing, 'missing')
console.log(`[${NAME}] ${twice.length} declaration(s) written twice`)
show(twice, 'twice')
console.log(`[${NAME}] ${extra.length} name(s) a statement declares that no implementation has`)
show(extra, 'extra')
console.log(
    `[${NAME}] lists read: kAccessFree ${pureWritten - conversionRows.length}, ` +
        `kConversions ${conversionRows.length}, declareBuiltinOperatorResources ${itemized.size}`
)

if (missing.length > 0 || twice.length > 0) {
    console.log(
        `[${NAME}] the reading is ${missing.length} missing and ${twice.length} twice; both are 0`
    )
    process.exit(1)
}
console.log(`[${NAME}] every operator is declared once: 0 missing, 0 twice`)
process.exit(0)