// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The loaders of the library, and what each one registers when it is installed.
//
// `scripts/generate-pass-kernel-registry.mjs` writes one table per loader from the `CAMEL_PASS_KERNEL`
// macros under that loader's root. Which loaders exist, and which directories belong to each, was a
// list inside that script; it is a fact about the tree, and the tree states it in
// `cmake/components.json` (design 3.4: the block table is the one truth; 3.6: one registration
// macro, one table per block or module). This script is the table's first reader: it derives the
// loaders from it and reports what each one registers today.
//
// First version, deliberately narrow: it reads the table, checks it against the loaders the
// pass-kernel generator knows, and reports the loaders that carry no registration macro yet. It
// does not write the tables -- that writer is still `generate-pass-kernel-registry.mjs`, whose
// files stay byte for byte what `--check` compares. The writer moves here when the other
// registration macros of design 3.6 (executor factories, builtin module factories, the graph call
// slot, the pass-call operator, the fact kinds, the compiler service) join the tables.
//
//   node scripts/gen-registrations.mjs           # print the loaders and what each registers
//   node scripts/gen-registrations.mjs --check   # fail when the table and the sources disagree

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { ROOT, TABLES, collect } from './generate-pass-kernel-registry.mjs'

const GRID = path.join(ROOT, 'cmake', 'components.json')

/// The table a component's sources feed. A component with macrors and no entry here is a component
/// whose registrations nobody collects; the check below reports it rather than guessing an id.
const TABLE_OF_COMPONENT = {
    kernel: 'kernel',
    std: 'std_module',
}

function loadComponents() {
    if (!fs.existsSync(GRID)) {
        console.error(`[registrations] no ${path.relative(ROOT, GRID)}: the block table is missing`)
        process.exit(2)
    }
    return JSON.parse(fs.readFileSync(GRID, 'utf8'))
}

/// Every directory the table calls a component's, one level deep where the table names a layer.
function componentDirs(component) {
    if (!component) return []
    return [...new Set(component.dirs ?? [])]
}

function under(file, dir) {
    return file === dir || file.startsWith(dir + '/')
}

/// The macros of every source under `dir`, as paths relative to the repository.
function sourcesWithMacros(dir, out) {
    const root = path.join(ROOT, dir)
    if (!fs.existsSync(root)) return out
    for (const entry of fs.readdirSync(root, { withFileTypes: true })) {
        const full = path.join(root, entry.name)
        if (entry.isDirectory()) sourcesWithMacros(path.relative(ROOT, full).split(path.sep).join('/'), out)
        else if (/\.(cpp|h)$/.test(entry.name)) {
            const rel = path.relative(ROOT, full).split(path.sep).join('/')
            if (rel.includes('pass_kernels.')) continue
            if (fs.readFileSync(full, 'utf8').includes('CAMEL_PASS_KERNEL(')) out.push(rel)
        }
    }
    return out
}

const table = loadComponents()
const problems = []

const components = (table.components ?? []).map((c) => ({
    name: c.name,
    dirs: componentDirs(c),
}))
if (components.length !== 3) {
    problems.push(`the block table has ${components.length} component(s); design 3.4 says exactly three`)
}

// Every table the pass-kernel generator declares must belong to a component of the block table, and
// its root must be inside that component's directories: a table whose root is not a loader's is a
// table compiled into a unit nobody installs.
const byId = new Map(TABLES.map((t) => [t.id, t]))
for (const component of components) {
    const id = TABLE_OF_COMPONENT[component.name]
    if (!id) {
        const carrying = sourcesWithMacros(component.dirs[0] ?? '', [])
        if (carrying.length > 0) {
            problems.push(
                `component '${component.name}' has sources with registration macros ` +
                    `(${carrying.length}) but no table is declared for it`
            )
        }
        continue
    }
    const t = byId.get(id)
    if (!t) {
        problems.push(`component '${component.name}' maps to table '${id}', which the generator does not declare`)
        continue
    }
    if (!component.dirs.some((d) => under(t.root, d) || under(d, t.root))) {
        problems.push(
            `table '${id}' has root '${t.root}', which is not inside component '${component.name}' ` +
                `(${component.dirs.join(', ')})`
        )
    }
}

// Every macro in a loader's directory must fall under that loader's table root: a macro outside
// every root is a registration the tables do not carry, which is exactly the failure the macros
// exist to make impossible.
const roots = TABLES.map((t) => t.root)
for (const component of components) {
    for (const dir of component.dirs) {
        for (const file of sourcesWithMacros(dir, [])) {
            if (!roots.some((r) => under(file, r))) {
                problems.push(
                    `'${file}' writes a registration macro but no table root covers it ` +
                        `(roots: ${roots.join(', ')})`
                )
            }
        }
    }
}

// The report: one line per loader, with what it registers today.
const rows = []
for (const t of TABLES) {
    const kernels = collect(t)
    rows.push({
        table: t.id,
        root: t.root,
        kernels: kernels.length,
        called: t.called,
        header: t.header,
    })
}
for (const component of components) {
    if (TABLE_OF_COMPONENT[component.name]) continue
    rows.push({ table: '(none)', root: component.dirs[0] ?? '', kernels: 0, called: '(nothing yet)', header: '' })
}

console.log('[registrations] loaders, from cmake/components.json:')
for (const r of rows) {
    console.log(`[registrations]   ${r.table.padEnd(12)} ${r.root.padEnd(16)} ${String(r.kernels).padStart(3)} kernel(s)  called from ${r.called}`)
}
console.log(
    `[registrations] ${rows.filter((r) => r.kernels > 0).length} of ${rows.length} loader(s) carry pass kernels today; ` +
        'the rest register no macro this generator collects yet (design 3.6)'
)

const check = process.argv.slice(2).includes('--check')
for (const a of process.argv.slice(2)) {
    if (a !== '--check') {
        console.error(`[registrations] unknown argument '${a}'`)
        process.exit(2)
    }
}

for (const p of problems) console.error(`[registrations] ${p}`)
if (problems.length > 0) process.exit(1)
if (check) console.log('[registrations] every loader of the block table has its table, and no macro falls outside one')