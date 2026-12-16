#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A layer includes only layers below it.
 *
 * Architecture section 3 ("分层与内核接口") and section 7 ("守护", row "层次: 引用检查") say the
 * layers are one-way: utils, core, ops, graph, facts, the kernel's runtime and execution, the
 * kernel's builtin operators, then parse, compile, the standard library, and last the tools. An
 * `#include "..."` that reaches from a file into a layer above it is an upward edge, and each one
 * is a place where the lower layer cannot be built or understood without the higher one.
 *
 * This script reads every `#include "..."` under `src/`, maps the including file and the file it
 * resolves to onto a layer by path prefix (the one table, `LAYERS`, below), and reports each edge
 * that points up. An include that resolves to no project file (a system or third-party header) is
 * counted and left alone. Two files of the same layer may include each other: the table is a total
 * order of layers, and what lies inside one layer is not this check's question.
 *
 * Within `src/kernel/` the finer layers (utils < core < ops < graph < facts < builtin < the rest)
 * are the architecture's order of section 3. The rest of the kernel (`runtime`, `execute`,
 * `profile`, the public `include/camel/runtime` and `include/camel/execute` headers) is one layer,
 * so the edges the table cannot call upward are the ones it does not see; the figure is a floor.
 *
 * **The table is the author's to change.** It is mechanical, and when the architecture moves a
 * directory to another layer, this table is the one place to edit.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-layer-includes.mjs               the list, grouped, report-only (exit 0)
 *   node scripts/check-layer-includes.mjs --enforce      exit 1 when there is an upward edge
 *   node scripts/check-layer-includes.mjs --edges <A -> B>   list the edges of one group
 *   node scripts/check-layer-includes.mjs --root <dir>   read another tree (a sample)
 *
 * The last line is `guard-count: check-layer-includes <edges>`, the number `scripts/guards.mjs`
 * compares with the baseline.
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { scanDirs, PARTS } from './lib/source-roots.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-layer-includes'
const HERE = path.dirname(fileURLToPath(import.meta.url))

/** The layers, lowest first. */
export const LAYER_NAMES = [
    'utils',
    'core',
    'ops',
    'graph',
    'facts',
    'kernel',
    'builtin',
    'parse',
    'compile',
    'stdlib',
    'tools',
]

/**
 * Path prefix -> layer. The first prefix that matches wins, so a narrower prefix sits above a
 * wider one. A path no prefix names (a test helper, a generated file) is the standard library's
 * layer: the loosest one that is not a tool.
 */
export const LAYERS = [
    ['src/kernel/utils/', 'utils'],
    ['src/kernel/include/camel/utils/', 'utils'],
    ['src/kernel/core/', 'core'],
    ['src/kernel/abi/', 'core'],
    ['src/kernel/diagnostics/', 'core'],
    ['src/kernel/include/camel/core/', 'core'],
    ['src/kernel/ops/', 'ops'],
    ['src/kernel/graph/', 'graph'],
    ['src/kernel/facts/', 'facts'],
    ['src/kernel/builtin/', 'builtin'],
    ['src/kernel/', 'kernel'],
    ['src/parse/', 'parse'],
    ['src/compile/', 'compile'],
    ['src/stdlib/', 'stdlib'],
    ['src/tools/', 'tools'],
    ['src/bindings/', 'tools'],
]

const SOURCE = /\.(?:h|hpp|hh|hxx|cpp|cc|cxx)$/
const HEADER = /\.(?:h|hpp|hh|hxx)$/
const INCLUDE = /^[ \t]*#[ \t]*include[ \t]*"([^"\n]+)"/gm

export function layerOf(relative) {
    for (const [prefix, layer] of LAYERS) {
        if (relative.startsWith(prefix)) return layer
    }
    return 'stdlib'
}

const rank = (layer) => LAYER_NAMES.indexOf(layer)

function walk(dir, files) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        if (entry.name.startsWith('.') || entry.name === 'node_modules' || entry.name === 'build') continue
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, files)
        else if (SOURCE.test(entry.name)) files.push(full)
    }
}

/**
 * Reads the source roots of `root` (scripts/lib/source-roots.mjs) and returns the includes, the
 * unresolved count and the upward edges `{ from, to, include, fromLayer, toLayer }`.
 */
export function scanTree(root) {
    const files = []
    for (const dir of scanDirs(PARTS, root)) {
        if (fs.existsSync(path.join(root, dir))) walk(path.join(root, dir), files)
    }
    const rel = (file) => path.relative(root, file).split(path.sep).join('/')
    const headers = new Map() // include spelling -> path
    const bySuffix = new Map() // trailing path -> [paths]
    for (const file of files) {
        const relative = rel(file)
        if (!HEADER.test(relative)) continue
        headers.set(relative, relative)
        const afterInclude = relative.match(/\/include\/(.*)$/)
        if (afterInclude) headers.set(afterInclude[1], relative)
        const parts = relative.split('/')
        for (let start = 1; start < parts.length; start += 1) {
            const suffix = parts.slice(start).join('/')
            if (!bySuffix.has(suffix)) bySuffix.set(suffix, [])
            bySuffix.get(suffix).push(relative)
        }
    }
    const resolve = (file, include) => {
        const own = rel(path.resolve(path.dirname(file), include))
        if (headers.has(own)) return headers.get(own)
        if (headers.has(include)) return headers.get(include)
        const candidates = bySuffix.get(include.replace(/^(\.\.?\/)+/, ''))
        // A suffix several headers answer is no evidence which one is meant.
        return candidates && candidates.length === 1 ? candidates[0] : null
    }
    const edges = []
    let total = 0
    let unresolved = 0
    for (const file of files) {
        const from = rel(file)
        const fromLayer = layerOf(from)
        const text = fs.readFileSync(file, 'utf8')
        for (const match of text.matchAll(INCLUDE)) {
            total += 1
            const to = resolve(file, match[1])
            if (to === null) {
                unresolved += 1
                continue
            }
            const toLayer = layerOf(to)
            if (rank(toLayer) > rank(fromLayer)) {
                edges.push({ from, to, include: match[1], fromLayer, toLayer })
            }
        }
    }
    edges.sort((a, b) => a.from.localeCompare(b.from) || a.to.localeCompare(b.to))
    return { total, unresolved, edges, files: files.length }
}

function main(argv) {
    const enforce = argv.includes('--enforce')
    let root = path.resolve(HERE, '..')
    let only = null
    for (let index = 0; index < argv.length; index += 1) {
        const arg = argv[index]
        if (arg === '--root' || arg === '--edges') {
            const value = argv[index + 1]
            if (!value) {
                console.error(`${NAME}: ${arg} needs a value`)
                return 2
            }
            if (arg === '--root') root = path.resolve(value)
            else only = value
            index += 1
        } else if (arg !== '--enforce') {
            console.error(`${NAME}: unknown argument '${arg}'`)
            return 2
        }
    }
    const { total, unresolved, edges, files } = scanTree(root)
    if (files === 0) {
        console.error(`${NAME}: ${root} holds no C++ source under the source roots, so this check proves nothing`)
        return 2
    }
    const groups = new Map()
    for (const edge of edges) {
        const key = `${edge.fromLayer} -> ${edge.toLayer}`
        if (!groups.has(key)) groups.set(key, [])
        groups.get(key).push(edge)
    }
    if (only !== null) {
        for (const edge of groups.get(only) ?? []) console.log(`${edge.from}: "${edge.include}" -> ${edge.to}`)
    }
    for (const [key, list] of [...groups].sort((a, b) => b[1].length - a[1].length)) {
        console.log(`${key}: ${list.length} include(s) in ${new Set(list.map((e) => e.from)).size} file(s)`)
    }
    console.log(
        `${NAME}: ${edges.length} upward include(s), in ${new Set(edges.map((e) => e.from)).size} file(s); ` +
            `${total} project include(s) read, ${unresolved} resolved to no project file, ` +
            `${files} source file(s) scanned`,
    )
    printGuardCount(NAME, edges.length)
    if (enforce && edges.length > 0) {
        console.error(`${NAME}: a file includes a layer above its own (architecture, sections 3 and 7)`)
        return 1
    }
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main(process.argv.slice(2))
}
