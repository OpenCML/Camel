// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The loaders of the library, and what each one registers when it is called.
//
// Every registration table in the tree is written from here: the two blocks' tables and one table
// per module that writes pass kernels. The list of loaders is read from `cmake/components.json`
// (design 3.4: the block table is the one truth; design 3.6: one registration macro, one table per
// block or module, walked by that unit's own entry), so a module that starts writing kernels gets a
// table without anyone retyping a list.
//
// The writing itself is the shared code in `generate-pass-kernel-registry.mjs`: one collection
// (`collect`), one banner, one pair of files (`files`). This script decides *which* tables exist
// and whether the tree's copies are what the sources say; that one decides how a table looks. The
// old command line stays as it is because the build and `scripts/generated-files.json` call it.
//
//   node scripts/gen-registrations.mjs           # write every table, reporting the loaders
//   node scripts/gen-registrations.mjs --check   # write nothing; fail on a stale table

import fs from 'node:fs'
import path from 'node:path'

import { ROOT, allTables, macrosUnder, tableRoots } from './lib/registration-tables.mjs'
import { collect, files } from './generate-pass-kernel-registry.mjs'

const args = process.argv.slice(2)
let check = false
for (const a of args) {
    if (a === '--check') check = true
    else {
        console.error(`[registrations] unknown argument '${a}'`)
        process.exit(2)
    }
}

const tables = allTables()
const problems = []

// Every macro must fall under exactly one table's root: a macro outside every root is a kernel no
// install entry walks -- the failure the macro exists to make impossible.
const roots = tableRoots(tables)
for (const table of tables) {
    for (const file of macrosUnder(table.root)) {
        const owners = roots.filter((r) => file === r || file.startsWith(r + '/'))
        if (owners.length !== 1) {
            problems.push(`'${file}' is covered by ${owners.length} table root(s): ${owners.join(', ') || 'none'}`)
        }
    }
}

// A table carries at least one kernel; an empty one would name a loader that registers nothing.
const rendered = []
for (const table of tables) {
    const kernels = collect(table)
    if (kernels.length === 0) {
        problems.push(`table '${table.id}' (${table.root}) carries no kernel: leave the module out of the table`)
        continue
    }
    rendered.push({ table, kernels, ...files(table, kernels) })
}

console.log('[registrations] loaders, from cmake/components.json:')
for (const { table, kernels } of rendered) {
    console.log(
        `[registrations]   ${table.id.padEnd(12)} ${table.root.padEnd(22)} ${String(kernels.length).padStart(3)} kernel(s)  called from ${table.called}`
    )
}
console.log(
    `[registrations] ${rendered.length} table(s), ${rendered.reduce((n, r) => n + r.kernels.length, 0)} kernel(s) in all`
)

for (const problem of problems) console.error(`[registrations] ${problem}`)
if (problems.length > 0) process.exit(1)

let stale = 0
for (const { table, header, source } of rendered) {
    for (const [rel, text] of [
        [table.header, header],
        [table.source, source],
    ]) {
        const full = path.join(ROOT, rel)
        if (check) {
            const current = fs.existsSync(full) ? fs.readFileSync(full, 'utf8') : null
            if (current !== text) {
                console.error(`[registrations] ${rel} is not what the sources say`)
                stale++
            }
        } else {
            fs.mkdirSync(path.dirname(full), { recursive: true })
            fs.writeFileSync(full, text)
            console.log(`[registrations] wrote ${rel}`)
        }
    }
}
if (stale > 0) process.exit(1)
if (check) console.log('[registrations] every table in the tree is what the sources say')