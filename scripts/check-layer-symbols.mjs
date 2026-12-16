// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit's object must only name symbols its place in the component table lets it depend on.
 *
 * The units are the table's (`cmake/components.json`): a kernel object may use only what the kernel
 * defines, a std object what std or the kernel defines, a compiler object what the compiler or the
 * kernel defines, a module what itself, the kernel, std and its `LINK_MODULES` closure define (and
 * the compiler for a compiler-dependent or test module), and a consumer only its `uses` closure.
 * The reading is the undefined symbols of the objects a build directory holds, resolved against
 * the symbols the same build's objects define.
 *
 * The script reports; a caller puts it on a gate with `--enforce`. `--build` names the build
 * directory (`build/` by default). Without one there is nothing to read and it exits 2 rather than
 * reporting "no findings" over no measurement.
 *
 *   node scripts/check-layer-symbols.mjs [--build <dir>] [--limit <n>]
 *   node scripts/check-layer-symbols.mjs --enforce
 *   node scripts/check-layer-symbols.mjs --layers      print the units and exit
 */

import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { layoutOf } from './lib/source-roots.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const repoRoot = path.dirname(path.dirname(fileURLToPath(import.meta.url)))
const layout = layoutOf(repoRoot)

function usage(message) {
    process.stderr.write(`check-layer-symbols: ${message}\n`)
    process.exit(2)
}

let buildDir = path.join(repoRoot, 'build')
let limit = 40
let enforce = false
const argv = process.argv.slice(2)
for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--layers') {
        process.stdout.write(
            `check-layer-symbols: units ${layout.components.map((one) => one.name).join(' ')} ` +
                `+ ${layout.modules.length} module(s) + ${layout.consumers.length} consumer(s)\n`,
        )
        process.exit(0)
    }
    if (argv[i] === '--build') {
        if (i + 1 >= argv.length) usage('--build needs a directory')
        buildDir = path.resolve(argv[++i])
    } else if (argv[i] === '--limit') {
        if (i + 1 >= argv.length) usage('--limit needs a count')
        limit = Number(argv[++i])
    } else if (argv[i] === '--enforce') {
        enforce = true
    } else {
        usage(`unknown argument ${argv[i]}`)
    }
}

if (process.env.CHECK_LAYER_SYMBOLS_NM) {
    process.env.PATH = `${path.dirname(process.env.CHECK_LAYER_SYMBOLS_NM)}${path.delimiter}${process.env.PATH}`
}
const nm = process.env.CHECK_LAYER_SYMBOLS_NM ?? (spawnSync('llvm-nm', ['--version'], { encoding: 'utf-8' }).status === 0 ? 'llvm-nm' : 'nm')
if (spawnSync(nm, ['--version'], { encoding: 'utf-8' }).status !== 0) {
    usage(`no llvm-nm or nm on PATH (name one with CHECK_LAYER_SYMBOLS_NM): the check reads object files with it`)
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

const moduleByName = new Map(layout.modules.map((module) => [module.name, module]))
const componentByName = new Map(layout.components.map((component) => [component.name, component]))
const consumerByName = new Map(layout.consumers.map((consumer) => [consumer.name, consumer]))

/** The unit an object belongs to, read from the module target when the object is one, else its source path. */
function unitOfObject(object) {
    const relative = object.replace(/\\/g, '/')
    const target = /\/CMakeFiles\/([^/]+)\.dir\//.exec(relative)
    if (target) {
        const name = target[1]
        if (name.endsWith('_cmo')) {
            const module = moduleByName.get(name.slice(0, -4))
            if (module !== undefined) return module
        }
    }
    const sourceAnchor = relative.indexOf('/src/')
    const testAnchor = relative.indexOf('/test/passes/')
    const anchor = sourceAnchor === -1 ? testAnchor : sourceAnchor
    if (anchor === -1) return null
    return layout.unitOf(relative.slice(anchor + 1))
}

function label(unit) {
    return `${unit.kind}:${unit.name}`
}

function closureOf(start, linkOf) {
    const seen = new Set()
    const pending = [start]
    while (pending.length > 0) {
        const name = pending.pop()
        for (const next of linkOf(name) ?? []) {
            if (seen.has(next)) continue
            seen.add(next)
            pending.push(next)
        }
    }
    return seen
}

/** The units whose definitions this unit's objects may name, labelled `kind:name`. */
function allowedFor(unit) {
    const allowed = new Set([label(unit)])
    if (unit.kind === 'component') {
        const component = componentByName.get(unit.name)
        for (const dep of component?.deps ?? []) {
            for (const one of closureOf(dep, (name) => componentByName.get(name)?.deps ?? [])) allowed.add(`component:${one}`)
            allowed.add(`component:${dep}`)
        }
        if (unit.name === 'std' || unit.name === 'compiler') allowed.add('component:kernel')
        return allowed
    }
    if (unit.kind === 'module') {
        allowed.add('component:kernel')
        allowed.add('component:std')
        for (const one of closureOf(unit.name, (name) => moduleByName.get(name)?.linkModules ?? [])) allowed.add(`module:${one}`)
        if (unit.test || unit.compiler) allowed.add('component:compiler')
        return allowed
    }
    if (unit.kind === 'consumer') {
        for (const use of unit.uses ?? []) {
            if (componentByName.has(use)) {
                allowed.add(`component:${use}`)
                for (const dep of componentByName.get(use).deps ?? []) {
                    for (const one of closureOf(dep, (name) => componentByName.get(name)?.deps ?? [])) allowed.add(`component:${one}`)
                    allowed.add(`component:${dep}`)
                }
            } else if (moduleByName.has(use)) {
                allowed.add(`module:${use}`)
                for (const one of closureOf(use, (name) => moduleByName.get(name)?.linkModules ?? [])) allowed.add(`module:${one}`)
                if (consumerByName.has(use)) allowed.add(`consumer:${use}`)
            } else if (consumerByName.has(use)) {
                allowed.add(`consumer:${use}`)
            } else {
                allowed.add(use)
            }
        }
        return allowed
    }
    return allowed
}

const files = objects(buildDir)
if (files.length === 0) {
    usage(`no object files under ${buildDir}: build the tree before asking this`)
}

/** Symbol -> the units that define it and where. `nm -A -C` names each line's file. */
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
        const unit = unitOfObject(where)
        if (unit === null) continue
        if (type === 'U' || type === 'w' || type === 'v') {
            undefinedOf.push({ object: where, symbol, unit })
            continue
        }
        if (!definitions.has(symbol)) definitions.set(symbol, [])
        const known = definitions.get(symbol)
        if (!known.some((one) => one.unit === label(unit))) known.push({ unit: label(unit), object: where })
    }
}

const findings = []
for (const use of undefinedOf) {
    const defined = definitions.get(use.symbol) ?? []
    const allowed = allowedFor(use.unit)
    const fromLabel = label(use.unit)
    if (defined.length === 0) {
        // A `camel::` name with no definition in this build is a real missing dependency, not a
        // system or third-party symbol.
        findings.push({ ...use, from: fromLabel, to: 'missing', missing: true })
        continue
    }
    if (defined.some((one) => allowed.has(one.unit))) continue
    findings.push({ ...use, from: fromLabel, to: defined.map((one) => one.unit).join(','), definedIn: defined[0].object })
}

const byPair = new Map()
for (const finding of findings) {
    const key = `${finding.from} -> ${finding.to}`
    byPair.set(key, (byPair.get(key) ?? 0) + 1)
}

process.stdout.write(
    `layer-symbols: read ${files.length} object(s) under ${path.relative(repoRoot, buildDir) || '.'}, ` +
        `${undefinedOf.length} camel:: use(s), ${findings.length} finding(s)\n`,
)
for (const [key, count] of [...byPair.entries()].sort()) process.stdout.write(`layer-symbols:   ${key}: ${count}\n`)
for (const finding of findings.slice(0, limit)) {
    process.stdout.write(
        `layer-symbols:   ${path.relative(buildDir, finding.object)} (${finding.from}) uses ${finding.symbol} -- ` +
            (finding.missing ? 'no definition in this build' : `defined in ${finding.to} (${path.relative(buildDir, finding.definedIn)})`) +
            '\n',
    )
}
if (findings.length > limit) process.stdout.write(`layer-symbols:   and ${findings.length - limit} more\n`)
// The one number a caller reads: the uses that resolve outside the unit's allowed closure. The
// sentence above is the population; this line is the shape both `scripts/guards.mjs` and the gate
// parse, and it is the last line the run prints.
printGuardCount('check-layer-symbols', findings.length)
if (enforce && findings.length > 0) {
    process.stderr.write(`check-layer-symbols: an object names a symbol outside its allowed units\n`)
    process.exit(1)
}
process.exit(0)