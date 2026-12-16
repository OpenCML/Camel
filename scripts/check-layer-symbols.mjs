// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A lower layer's object must not reference a symbol another layer defines: the link-time direction
 * that a split of `libcamel` into layers would meet as a circle.
 *
 * This reads a build directory and reports; it does not decide. A finding is a symbol one of a
 * lower layer's objects leaves undefined that some object of a higher layer defines, which today
 * links only because both are in one library. Report-only on purpose: the tree is not clean in that
 * direction yet (the check exists to say by how much), and a check that turned into a wall before
 * the readings were taken would be answered by editing the reading.
 *
 *   node scripts/check-layer-symbols.mjs [--build <dir>] [--limit <n>]
 *   node scripts/check-layer-symbols.mjs --layers      print the layer order and exit
 *
 * The objects come from a CMake build directory (`build/` by default); without one there is nothing
 * to read and the script exits 2 rather than reporting "no findings" over no measurement. Exit 0
 * means the reading was taken -- findings or not -- so a caller can put it on a gate as a report.
 * On a platform without `nm` the script says so and exits 2.
 */

import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { LAYER_NAMES } from './check-layer-includes.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const repoRoot = path.dirname(path.dirname(fileURLToPath(import.meta.url)))

/**
 * The layers from the bottom up, in the order a target may depend on the ones before it. The order is
 * the includes check's own list, so a layer added there is a layer here: the subset is the names that
 * are a directory of their own under `src/` (the kernel's parts are inside `src/kernel`, and `tools`
 * is not part of the library this reads).
 */
const LAYERS = LAYER_NAMES.filter((name) => name !== 'tools' && fs.existsSync(path.join(repoRoot, 'src', name))).map((name) => ({
    name,
    root: `src/${name}`,
}))

function usage(message) {
    process.stderr.write(`check-layer-symbols: ${message}\n`)
    process.exit(2)
}

let buildDir = path.join(repoRoot, 'build')
let limit = 40
const argv = process.argv.slice(2)
for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--layers') {
        // The order this check reads, printed from the list it now imports: two tools, one order.
        process.stdout.write(`check-layer-symbols: layers ${LAYERS.map((one) => one.name).join(' ')}\n`)
        process.exit(0)
    }
    if (argv[i] === '--build') {
        if (i + 1 >= argv.length) usage('--build needs a directory')
        buildDir = path.resolve(argv[++i])
    } else if (argv[i] === '--limit') {
        if (i + 1 >= argv.length) usage('--limit needs a count')
        limit = Number(argv[++i])
    } else {
        usage(`unknown argument ${argv[i]}`)
    }
}

if (process.env.CHECK_LAYER_SYMBOLS_NM) {
    process.env.PATH = `${path.dirname(process.env.CHECK_LAYER_SYMBOLS_NM)}${path.delimiter}${process.env.PATH}`
}
const nm = process.env.CHECK_LAYER_SYMBOLS_NM ?? 'nm'
if (spawnSync(nm, ['--version'], { encoding: 'utf-8' }).status !== 0) {
    usage(`no nm on PATH (name one with CHECK_LAYER_SYMBOLS_NM): the check reads object files with it`)
}
if (!fs.existsSync(buildDir)) {
    usage(`no build directory at ${buildDir}`)
}

/** Every `*.o` under `dir`, skipping the compiler probes CMake builds for its own purposes. */
function objects(dir, found = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) {
            if (entry.name === 'CompilerIdCXX' || entry.name === 'CompilerIdC') continue
            objects(full, found)
        } else if (entry.name.endsWith('.o') || entry.name.endsWith('.obj')) {
            found.push(full)
        }
    }
    return found
}

/** The layer an object belongs to, from the source path CMake put it under (`...dir/src/<...>`). */
function layerOf(object) {
    const relative = object.replace(/\\/g, '/')
    const anchor = relative.indexOf('/src/')
    const source = anchor === -1 ? relative : relative.slice(anchor + 1)
    for (let i = 0; i < LAYERS.length; i++) {
        if (source.startsWith(`${LAYERS[i].root}/`)) {
            return i
        }
    }
    return -1
}

const files = objects(buildDir)
if (files.length === 0) {
    usage(`no object files under ${buildDir}: build the tree before asking this`)
}

/** Symbol -> the lowest layer that defines it, and where. `nm -A -C` names each line's file. */
const definitions = new Map()
const undefinedOf = []

const BATCH = 100
for (let start = 0; start < files.length; start += BATCH) {
    const batch = files.slice(start, start + BATCH)
    const run = spawnSync(nm, ['-A', '-C', ...batch], {
        encoding: 'utf-8',
        maxBuffer: 256 * 1024 * 1024,
    })
    if (run.error) usage(`nm failed: ${run.error.message}`)
    if (run.status !== 0 && (run.stdout ?? '') === '') {
        usage(`nm exited ${run.status}: ${(run.stderr ?? '').trim().split('\n')[0]}`)
    }
    for (const line of run.stdout.split('\n')) {
        if (line.trim() === '') continue
        // `path:0000000000000000 T camel::x()` for a definition, `path:<space>U camel::x()` for a
        // use. The path may hold a colon of its own (a Windows drive), so the tail decides.
        const parsed = /^(.*?):\s*(?:([0-9a-fA-F]+)\s+)?([A-Za-z?])\s+(.+)$/.exec(line)
        if (parsed === null) continue
        const where = parsed[1]
        const type = parsed[3]
        const symbol = parsed[4]
        if (!symbol.startsWith('camel::') && !symbol.includes(' camel::')) continue
        const layer = layerOf(where)
        if (layer === -1) continue
        if (type === 'U' || type === 'w' || type === 'v') {
            undefinedOf.push({ object: where, symbol, layer })
            continue
        }
        const known = definitions.get(symbol)
        if (known === undefined || layer < known.layer) {
            definitions.set(symbol, { layer, object: where })
        }
    }
}

const findings = []
for (const use of undefinedOf) {
    const defined = definitions.get(use.symbol)
    if (defined === undefined || defined.layer <= use.layer) continue
    findings.push({ ...use, definedIn: defined })
}

const byLayer = new Map()
for (const finding of findings) {
    const key = `${LAYERS[finding.layer].name} -> ${LAYERS[finding.definedIn.layer].name}`
    byLayer.set(key, (byLayer.get(key) ?? 0) + 1)
}

process.stdout.write(
    `layer-symbols: read ${files.length} object(s) under ${path.relative(repoRoot, buildDir) || '.'}, ` +
        `${undefinedOf.length} camel:: use(s), ${findings.length} finding(s)\n`
)
for (const [key, count] of [...byLayer.entries()].sort()) {
    process.stdout.write(`layer-symbols:   ${key}: ${count}\n`)
}
for (const finding of findings.slice(0, limit)) {
    process.stdout.write(
        `layer-symbols:   ${path.relative(buildDir, finding.object)} (${LAYERS[finding.layer].name}) ` +
            `uses ${finding.symbol} -- defined in ${LAYERS[finding.definedIn.layer].name} ` +
            `(${path.relative(buildDir, finding.definedIn.object)})\n`
    )
}
if (findings.length > limit) {
    process.stdout.write(`layer-symbols:   and ${findings.length - limit} more\n`)
}
// The one number a caller reads: the resolves that point at a layer above the use. The sentence
// above is the population; this line is the shape both `scripts/guards.mjs` and the gate parse,
// and it is the last line the run prints.
printGuardCount('check-layer-symbols', findings.length)
process.exit(0)