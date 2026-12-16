#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A file includes only the units and headers its place in the component table allows.
 *
 * The table in `cmake/components.json` names the three components, every module and every consumer
 * host. A kernel file includes only the kernel and stays inside the kernel's layer order; a std
 * file includes std and kernel; a compiler file includes compiler and kernel; a module includes
 * itself, kernel and std public headers and the modules in its `LINK_MODULES` closure, and a test
 * module may also include any kernel and std header and the compiler; a consumer includes the
 * closure of its `uses`.
 *
 * The edges the table still allows as debt are counted and checked against
 * `scripts/guards-baseline.json`: the kernel's own upward includes, a non-test module's includes
 * of compiler headers, and a module's includes of non-public std headers. Every other edge is a
 * hard failure, as is a source directory no unit owns, a kernel or std file that names
 * `camel::compile` or `camel::parse` outside a comment, or a table that names a missing or cyclic
 * dependency.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-layer-includes.mjs                 report, exit 1 on a hard failure
 *   node scripts/check-layer-includes.mjs --enforce       the same; the flag is kept for callers
 *   node scripts/check-layer-includes.mjs --root <dir>    read another tree (a sample)
 *   node scripts/check-layer-includes.mjs --edges <class> list the edges of one count class
 *
 * The last line is `guard-count: check-layer-includes <debt>`, the number `scripts/guards.mjs`
 * compares with the baseline; a hard failure is reported before it and makes the run exit 1.
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { scanDirs, PARTS, layoutOf, underRoot } from './lib/source-roots.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-layer-includes'
const HERE = path.dirname(fileURLToPath(import.meta.url))

const SOURCE = /\.(?:h|hpp|hh|hxx|cpp|cc|cxx)$/
const HEADER = /\.(?:h|hpp|hh|hxx)$/
const INCLUDE = /^[ \t]*#[ \t]*include[ \t]*"([^"\n]+)"/gm
const FORBIDDEN = /\bcamel::(?:compile|parse)\b/g
const COMMENTS = /\/\*[\s\S]*?\*\/|\/\/[^\n]*/g

function walk(dir, files) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        if (entry.name.startsWith('.') || entry.name === 'node_modules' || entry.name === 'build') continue
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, files)
        else if (SOURCE.test(entry.name)) files.push(full)
    }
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

/** The table's own checks: dependencies exist, no cycles, component/module names unique. */
function tableProblems(layout) {
    const problems = []
    const componentNames = new Set(layout.components.map((component) => component.name))
    if (layout.components.length !== 3) problems.push(`the table has ${layout.components.length} component(s), not 3`)
    if (componentNames.size !== layout.components.length) problems.push('two components share a name')
    const moduleNames = new Set(layout.modules.map((module) => module.name))
    if (moduleNames.size !== layout.modules.length) problems.push('two modules share a name')
    const consumerNames = new Set(layout.consumers.map((consumer) => consumer.name))
    if (consumerNames.size !== layout.consumers.length) problems.push('two consumers share a name')
    const depOf = (name) => layout.components.find((component) => component.name === name)?.deps ?? []
    const moduleOf = (name) => layout.modules.find((module) => module.name === name)
    for (const component of layout.components) {
        for (const dep of component.deps) {
            if (!componentNames.has(dep)) problems.push(`component ${component.name} depends on unknown component ${dep}`)
        }
        const seen = closureOf(component.name, depOf)
        if (seen.has(component.name)) problems.push(`component ${component.name} is in a dependency cycle`)
    }
    for (const module of layout.modules) {
        for (const dep of module.linkModules) {
            if (moduleOf(dep) === undefined) problems.push(`module ${module.name} links unknown module ${dep}`)
        }
        const seen = closureOf(module.name, (name) => moduleOf(name)?.linkModules)
        if (seen.has(module.name)) problems.push(`module ${module.name} is in a LINK_MODULES cycle`)
    }
    for (const consumer of layout.consumers) {
        for (const use of consumer.uses) {
            if (!componentNames.has(use) && moduleOf(use) === undefined && !layout.consumers.some((one) => one.name === use)) {
                problems.push(`consumer ${consumer.name} uses unknown ${use}`)
            }
        }
    }
    return problems
}

/**
 * Reads the source roots of `root` and classifies every resolved include by the table. Returns the
 * two lists, the unresolved count and the reasons for a hard failure; the debt count is the sum of
 * the baseline classes.
 */
export function scanTree(root) {
    const layout = layoutOf(root)
    const problems = tableProblems(layout)
    const files = []
    for (const dir of scanDirs(PARTS, root)) {
        if (fs.existsSync(path.join(root, dir))) walk(path.join(root, dir), files)
    }
    const rel = (file) => path.relative(root, file).split(path.sep).join('/')
    const headers = new Map()
    const bySuffix = new Map()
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
        return candidates && candidates.length === 1 ? candidates[0] : null
    }

    // Every directory holding C++ belongs to exactly one unit. This is the table's coverage rule
    // and a hard failure when it is broken: an unowned directory is a place a new dependency can
    // appear without any rule seeing it.
    const dirs = new Set(files.map((file) => path.posix.dirname(rel(file))))
    for (const dir of dirs) {
        if (layout.unitOf(dir) === null) problems.push(`${dir} holds C++ files and no unit owns it`)
    }

    const componentByName = new Map(layout.components.map((component) => [component.name, component]))
    const moduleByName = new Map(layout.modules.map((module) => [module.name, module]))
    const consumerByName = new Map(layout.consumers.map((consumer) => [consumer.name, consumer]))
    const publicRoots = (name) => componentByName.get(name)?.public ?? []
    const componentClosure = (name) => closureOf(name, (one) => componentByName.get(one)?.deps).add(name)
    const moduleClosure = (module) => {
        if (module === undefined) return new Set()
        return closureOf(module.name, (one) => moduleByName.get(one)?.linkModules).add(module.name)
    }
    const allowedForConsumer = (consumer) => {
        const allowed = new Set(consumer.uses)
        for (const use of consumer.uses) {
            if (componentByName.has(use)) {
                for (const one of componentClosure(use)) allowed.add(one)
            } else if (moduleByName.has(use)) {
                for (const one of moduleClosure(moduleByName.get(use))) allowed.add(one)
            }
        }
        return allowed
    }

    const edges = []
    const hard = []
    const baseline = { 'kernel-internal': [], 'module-to-compiler': [], 'module-to-std-nonpublic': [] }
    let total = 0
    let unresolved = 0
    const record = (kind, entry) => {
        if (kind === 'hard') hard.push(entry)
        else baseline[kind].push(entry)
    }
    for (const file of files) {
        const from = rel(file)
        const fromUnit = layout.unitOf(from)
        if (fromUnit === null) continue
        const text = fs.readFileSync(file, 'utf8')
        if (fromUnit.kind === 'component' && (fromUnit.name === 'kernel' || fromUnit.name === 'std')) {
            const code = text.replace(COMMENTS, '')
            for (const symbol of code.matchAll(FORBIDDEN)) {
                record('hard', {
                    from,
                    to: 'compiler',
                    include: symbol[0],
                    fromUnit: `${fromUnit.kind}:${fromUnit.name}`,
                    toUnit: 'component:compiler',
                    why: 'the kernel or std names a compiler symbol',
                })
            }
        }
        for (const match of text.matchAll(INCLUDE)) {
            total += 1
            const to = resolve(file, match[1])
            if (to === null) {
                unresolved += 1
                continue
            }
            const toUnit = layout.unitOf(to)
            const entry = {
                from,
                to,
                include: match[1],
                fromUnit: `${fromUnit.kind}:${fromUnit.name}`,
                toUnit: toUnit === null ? 'unowned' : `${toUnit.kind}:${toUnit.name}`,
            }
            edges.push(entry)
            if (toUnit === null) {
                record('hard', { ...entry, why: 'resolves to a file no unit owns' })
                continue
            }
            if (fromUnit.kind === 'component') {
                if (fromUnit.name === 'kernel') {
                    if (toUnit.kind !== 'component' || toUnit.name !== 'kernel') {
                        record('hard', { ...entry, why: 'the kernel includes outside the kernel' })
                        continue
                    }
                    const fromLayer = layout.kernelLayerOf(from)
                    const toLayer = layout.kernelLayerOf(to)
                    if (fromLayer === null || toLayer === null) {
                        record('hard', { ...entry, why: 'a kernel file has no layer in the table' })
                    } else if (toLayer.index > fromLayer.index) {
                        record('kernel-internal', { ...entry, why: `${fromLayer.name} -> ${toLayer.name}` })
                    }
                    continue
                }
                if (fromUnit.name === 'std') {
                    if (toUnit.kind !== 'component' || (toUnit.name !== 'std' && toUnit.name !== 'kernel')) {
                        record('hard', { ...entry, why: 'std includes outside std and the kernel' })
                    }
                    continue
                }
                if (fromUnit.name === 'compiler') {
                    if (toUnit.kind !== 'component' || (toUnit.name !== 'compiler' && toUnit.name !== 'kernel')) {
                        record('hard', { ...entry, why: 'the compiler includes outside the compiler and the kernel' })
                    }
                    continue
                }
                record('hard', { ...entry, why: 'unknown component' })
                continue
            }

            if (fromUnit.kind === 'module') {
                if (toUnit.kind === 'module') {
                    if (!moduleClosure(fromUnit).has(toUnit.name)) {
                        record('hard', { ...entry, why: 'a module includes a module outside its LINK_MODULES' })
                    }
                    continue
                }
                if (toUnit.kind === 'component') {
                    if (toUnit.name === 'compiler') {
                        if (fromUnit.test) continue
                        record('module-to-compiler', { ...entry, why: 'a module includes compiler headers' })
                        continue
                    }
                    if (toUnit.name === 'kernel' || toUnit.name === 'std') {
                        if (fromUnit.test) continue
                        const roots = publicRoots(toUnit.name)
                        if (roots.some((one) => underRoot(to, one))) continue
                        if (toUnit.name === 'std') {
                            record('module-to-std-nonpublic', { ...entry, why: 'a module includes a non-public std header' })
                        } else {
                            record('hard', { ...entry, why: 'a module includes a non-public kernel header' })
                        }
                        continue
                    }
                }
                record('hard', { ...entry, why: 'a module includes outside its allowed units' })
                continue
            }

            if (fromUnit.kind === 'consumer') {
                const allowed = allowedForConsumer(fromUnit)
                if (!allowed.has(toUnit.name) && !(toUnit.kind === 'consumer' && toUnit.name === fromUnit.name)) {
                    record('hard', { ...entry, why: 'a consumer includes outside its uses closure' })
                }
                continue
            }
            record('hard', { ...entry, why: 'unknown unit kind' })
        }
    }
    for (const list of Object.values(baseline)) list.sort((a, b) => a.from.localeCompare(b.from) || a.to.localeCompare(b.to))
    hard.sort((a, b) => a.from.localeCompare(b.from) || a.to.localeCompare(b.to))
    const debt = Object.values(baseline).reduce((sum, list) => sum + list.length, 0)
    return { total, unresolved, files: files.length, edges, hard, baseline, debt, problems, dirs: dirs.size }
}

function main(argv) {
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
    const result = scanTree(root)
    if (result.files === 0) {
        console.error(`${NAME}: ${root} holds no C++ source under the source roots, so this check proves nothing`)
        return 2
    }
    for (const [label, list] of Object.entries(result.baseline)) {
        if (list.length === 0 || (only !== null && only !== label)) continue
        console.log(`${label}: ${list.length} include(s) in ${new Set(list.map((e) => e.from)).size} file(s)`)
        for (const edge of list) console.log(`  ${edge.from}: "${edge.include}" -> ${edge.to} (${edge.why})`)
    }
    if (result.hard.length > 0 || only === 'hard') {
        console.log(`hard: ${result.hard.length} finding(s) in ${new Set(result.hard.map((e) => e.from)).size} file(s)`)
        for (const edge of result.hard) console.log(`  ${edge.from}: "${edge.include}" -> ${edge.to} (${edge.why})`)
    }
    for (const problem of result.problems) console.log(`table: ${problem}`)
    console.log(
        `${NAME}: ${result.debt} counted include(s), ${result.hard.length} hard finding(s), ` +
            `${result.problems.length} table problem(s); ${result.total} project include(s) read, ` +
            `${result.unresolved} resolved to no project file, ${result.files} source file(s) scanned`,
    )
    printGuardCount(NAME, result.debt)
    if (result.hard.length > 0 || result.problems.length > 0) {
        console.error(`${NAME}: a file includes outside the units its place in the component table allows`)
        return 1
    }
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main(process.argv.slice(2))
}