// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A ruleset module, counted at its export surface.
//
// A module is one family: `docs/design/program-transforms/README.cn.md:60` -- "一个模块不兼任两族，
// 正如一个模块不兼任库和规则集". A ruleset module therefore files rules and holds the value a
// transform passes as its `with` parameter, and nothing else: the pattern and the arithmetic are two
// families, and the arithmetic has its own module (`laws.cml`, `docs/design/release/internals/
// transforms-tiles.cn.md`).
//
// This check is that surface as a number: the names a ruleset module exports that are neither a rule
// nor one of the four names a ruleset's caller reads by contract.
//
//   - `rules` is the value `reinterp<H>` takes; `RuleSet` is the nominal type it carries; `Lift` is
//     the shape a transform carries for one value. Those three are the contract.
//   - A **rule** is the module's work: `export rule <name>(...) { ... => ... }`, filed under the head
//     of its left side, read by a transform and called by nobody.
//   - `TRANSFORM_READ` names the one other kind a family may export, and only where a transform asks
//     a *family* for a name instead of calling it (`vmap`'s branch head, `src/stdlib/transforms/
//     vmap.cpp`): a branch is not a call, so the name has to stand on its own.
//
// Everything else -- a function, a type, a value that is none of the three -- is the other family in
// the same module, and it is a hit.
//
//   node scripts/check-ruleset-module-surface.mjs [--root <dir>] [--enforce] [--list-all]

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-ruleset-module-surface'
const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const BASELINE = path.join(HERE, 'scripts', 'guards-baseline.json')

// The names a transform reads from a family rather than calls it by: a branch head (`closeBranch`
// asks this family for a head and an arity) is not a call, so the name stands on its own there.
const TRANSFORM_READ = new Set(['select_choice'])
// The three names of the contract: the value, its nominal type, and the shape a transform carries.
const CONTRACT = new Set(['rules', 'RuleSet', 'Lift'])

const argv = process.argv.slice(2)
let rootArg = null
let enforce = false
let listAll = false
for (let i = 0; i < argv.length; i += 1) {
    const a = argv[i]
    if (a === '--enforce') enforce = true
    else if (a === '--list-all') listAll = true
    else if (a === '--root') {
        rootArg = argv[i + 1]
        i += 1
    } else if (a.startsWith('--root=')) rootArg = a.slice('--root='.length)
    else {
        console.error(`[${NAME}] unknown argument: ${a}`)
        process.exit(2)
    }
}
const ROOT = rootArg ? path.resolve(rootArg) : HERE
const STDLIB = path.join(ROOT, 'src', 'stdlib')

function walk(dir, out) {
    let entries
    try {
        entries = fs.readdirSync(dir, { withFileTypes: true })
    } catch {
        return out
    }
    for (const entry of entries.sort((a, b) => a.name.localeCompare(b.name))) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, out)
        else if (entry.isFile() && entry.name.endsWith('.cml')) out.push(full)
    }
    return out
}

const files = walk(STDLIB, [])
if (files.length === 0) {
    console.error(`[${NAME}] no .cml file under ${STDLIB}: the check read nothing`)
    process.exit(2)
}

const hits = []
let modules = 0

for (const file of files) {
    const rel = path.relative(ROOT, file).split(path.sep).join('/')
    // A ruleset module is one under `src/stdlib/rulesets/` -- the directory is the registry of the
    // families a transform can be handed (`reinterp<H>` takes the value `rules` one of them holds).
    // `src/stdlib/rules.cml` is the optimizer's rules *library* (rules as `Rule` values, no family),
    // and it is not one.
    if (!rel.startsWith('src/stdlib/rulesets/')) continue
    const lines = fs.readFileSync(file, 'utf8').split('\n')
    modules += 1
    for (let i = 0; i < lines.length; i += 1) {
        const m = /^export (func|type|let)\s+([A-Za-z_][A-Za-z0-9_]*)/.exec(lines[i])
        if (!m) continue
        const name = m[2]
        if (CONTRACT.has(name) || TRANSFORM_READ.has(name)) continue
        hits.push(`${rel}:${i + 1}: export ${m[1]} ${name}`)
    }
    // A name exported from two declarations (an overload) is one name: the surface is a set.
}

const unique = [...new Set(hits.map((h) => h.replace(/:\d+:/, ':')))]
const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(
    `[${NAME}] ${modules} ruleset module(s) hold ${unique.length} exported name(s) that are not a rule ` +
        `and not one of ${[...CONTRACT].join('/')}`
)

let ceiling = null
try {
    const baseline = JSON.parse(fs.readFileSync(BASELINE, 'utf8'))
    if (typeof baseline[NAME] === 'number') ceiling = baseline[NAME]
} catch {
    // A missing or unreadable baseline is not a reading: the count above still is.
}
console.log(`[${NAME}] ceiling in the baseline: ${ceiling === null ? 'none recorded' : ceiling}`)
printGuardCount(NAME, unique.length)

if (ceiling !== null && unique.length > ceiling) {
    console.log(
        `[${NAME}] ${unique.length} > ${ceiling}: a ruleset module exports a name outside the contract`
    )
    process.exitCode = 1
} else if (enforce && unique.length !== 0) {
    console.log(`[${NAME}] ${unique.length} name(s) still outside the contract (the reading to reach is 0)`)
    process.exitCode = 1
}