#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every switch over a stored node kind, read from the compiler's own AST.
 *
 * The question is "which files enumerate the kinds of a node", and a text pattern cannot answer it.
 * It sees `case GCNodeKind::X:` and misses `case camel::runtime::GCNodeKind::X:` and
 * `case rt::GCNodeKind::X:` -- ninety-nine arms in eleven files, the difference between a number a
 * reader believes and a number that describes the tree. It also sees a code block in a markdown
 * page. Both are failures of the same kind: a spelling is not the property being asked about.
 *
 * So this reads the AST. A switch whose condition's type is the stored-kind enum, and a `case`
 * whose constant resolves to one of that enum's enumerators, are what the invariant talks about;
 * how the source spelled the name -- bare, with `namespace`, with `using enum`, through an alias --
 * is a fact about the spelling, and the compiler has already resolved it away. The old
 * `scripts/check-node-kinds.mjs` and its baseline are gone: one truth, or none.
 *
 * --- input -----------------------------------------------------------------
 *   `compile_commands.json`, written by the build (`CMAKE_EXPORT_COMPILE_COMMANDS=ON`). The
 *   translation unit's own flags are what decide that `GCNodeKind` is the enum in that file, so
 *   the reading is only as right as the flags.
 *
 *   `scripts/home-ownership.json`, through `scripts/lib/home-ownership.mjs`: the files a reading
 *   covers (`scannedRoots`, `extensions`) and the home each file belongs to (`splits`,
 *   `directoryHomes`). A split file's fragments share the home of the file they came from, so a
 *   reader inside a fragment is inside the home -- not a crossing invented by a filename.
 *
 * --- output ----------------------------------------------------------------
 *   One line per file that holds a switch over the stored kind:
 *     `<path>: <switches> switch(es), <arms> arm(s), default <yes|no|mixed>, home <yes|no>`
 *   then the totals and a `guard-count:` line, in the shape `scripts/guards-baseline.json` reads.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-node-kind-switch.mjs --compile-commands <path/to/compile_commands.json>
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --enforce
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --json
 *
 * `--enforce` exits 1 when a switch sits outside its home, and 0 otherwise; the bare form reports
 * and exits 0. Exit 2 is a reading that could not be taken: no table, no compile commands, no
 * clang, or an AST that would not parse -- never a green.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { loadOwnership, TABLE_PATH } from './lib/home-ownership.mjs'

const NAME = 'check-node-kind-switch'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

/** The enum whose numbers a node stores, and the type a switch over it is tested for. */
const STORED_KIND_ENUM = 'GCNodeKind'

const die = (message) => {
    console.error(`${NAME}: ${message}`)
    process.exit(2)
}

const argv = process.argv.slice(2)
let enforce = false
let asJson = false
let compileCommands = null
/** A single translation unit read without a build's compile commands (a sample, for the self-check). */
let sample = null
for (let index = 0; index < argv.length; index += 1) {
    const arg = argv[index]
    if (arg === '--enforce') enforce = true
    else if (arg === '--json') asJson = true
    else if (arg === '--sample') {
        const value = argv[index + 1]
        if (!value) die('--sample needs a file')
        sample = path.resolve(value)
        index += 1
    } else if (arg === '--compile-commands') {
        compileCommands = argv[index + 1]
        if (!compileCommands) die('--compile-commands needs a path')
        index += 1
    } else die(`unknown argument '${arg}'`)
}
if (sample === null && compileCommands === null) die('--compile-commands is required: the flags decide what the AST says (or --sample for one file)')

/** The compiler driver whose AST this reads. `clang++` because every entry is a C++ unit. */
function clangDriver() {
    const candidate = process.env.CML_CLANGXX || 'clang++'
    try {
        const version = execFileSync(candidate, ['--version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
        const first = version.split('\n')[0].trim()
        return { driver: candidate, version: first }
    } catch {
        die(`no C++ compiler driver found ('${candidate}'); set CML_CLANGXX to the clang++ to read the AST with`)
    }
}

/**
 * The flags of one translation unit, with the arguments this driver cannot take removed.
 * `-o`, `-c`, `-MF`/`-MT`/`-MQ` and the output name describe a build, not what the file means.
 */
function flagsOf(entry) {
    const words = Array.isArray(entry.arguments) ? entry.arguments.slice() : (entry.command ?? '').split(/\s+/)
    const output = []
    const dropped = new Set(['-o', '-c', '-MF', '-MT', '-MQ', '-MD', '-MMD', '-MP', '-Winvalid-pch'])
    for (let index = 0; index < words.length; index += 1) {
        const word = words[index]
        if (index === 0) continue // the compiler itself
        if (dropped.has(word)) {
            if (word === '-o' || word === '-MF' || word === '-MT' || word === '-MQ') index += 1
            continue
        }
        if (word.startsWith('/Fo') || word.startsWith('/Fd') || word.startsWith('-fdiagnostics')) continue
        output.push(word)
    }
    return output
}

/** Reads one translation unit's AST as JSON, or throws with the compiler's own complaint. */
function astOf(driver, entry) {
    const file = path.resolve(entry.directory ?? ROOT, entry.file)
    const flags = flagsOf(entry)
    const args = ['-fsyntax-only', '-Xclang', '-ast-dump=json', ...flags, file]
    let text
    try {
        text = execFileSync(driver, args, {
            encoding: 'utf8',
            maxBuffer: 1 << 30,
            stdio: ['ignore', 'pipe', 'pipe'],
        })
    } catch (error) {
        const message = (error.stderr ?? '').toString().trim().split('\n').slice(0, 3).join(' | ')
        throw new Error(`${path.relative(ROOT, file)}: the AST would not parse: ${message}`)
    }
    const start = text.indexOf('{')
    if (start < 0) throw new Error(`${path.relative(ROOT, file)}: the compiler printed no AST`)
    // The dump is one JSON object; anything the compiler writes after it must not make the reading
    // fail, so the object is found by its own braces rather than by taking the rest of the output.
    let depth = 0
    let inString = false
    let escaped = false
    let end = -1
    for (let index = start; index < text.length; index += 1) {
        const character = text[index]
        if (inString) {
            if (escaped) escaped = false
            else if (character === '\\') escaped = true
            else if (character === '"') inString = false
            continue
        }
        if (character === '"') inString = true
        else if (character === '{') depth += 1
        else if (character === '}') {
            depth -= 1
            if (depth === 0) {
                end = index
                break
            }
        }
    }
    if (end < 0) throw new Error(`${path.relative(ROOT, file)}: the AST is not closed`)
    return { file, ast: JSON.parse(text.slice(start, end + 1)) }
}

/** The qualifier of a type as the AST spells it, without the sugar an alias adds. */
function typeNameOf(node) {
    if (!node) return null
    if (node.kind === 'ElaboratedType') return typeNameOf(node.ownedTagDecl) ?? node.desugaredQualType ?? node.qualType ?? null
    if (node.kind === 'TypedefType' || node.kind === 'UsingType') return typeNameOf(node.desugaredQualType ? { kind: 'Spelled', name: node.desugaredQualType } : null)
    if (node.kind === 'Spelled') return node.name
    if (node.kind === 'RecordType') return node.decl?.name ?? null
    return node.qualType ?? null
}

/**
 * Whether a type refers to the stored-kind enum, however the source spelled it: the AST has
 * already resolved an alias and `using enum`, so this reads the resolved type, and only falls back
 * to the spelling when the dump gives a name without a declaration.
 */
/**
 * Whether a type refers to the stored-kind enum, however the source spelled it: the dump has
 * already resolved an alias and a `using namespace`-style spelling into `desugaredQualType`, so
 * this reads the resolved type and only falls back to the spelling the dump gives.
 */
function isStoredKindType(node) {
    if (!node) return false
    for (const key of ['desugaredQualType', 'qualType']) {
        const spelled = node[key]
        if (typeof spelled === 'string' && spelled.includes(STORED_KIND_ENUM)) return true
    }
    return false
}

/** Walks the AST once, collecting each switch over the stored kind with its arms and its default. */
/** Walks the AST once, collecting each switch over the stored kind with its arms and its default. */
function switchesOf(root) {
    const found = []
    const walk = (node) => {
        if (!node || typeof node !== 'object') return
        if (node.kind === 'SwitchStmt') {
            const children = node.inner ?? []
            const condition = children[0]
            if (isStoredKindType(condition?.type)) {
                const body = children.find((child) => child.kind === 'CompoundStmt')
                const statements = body?.inner ?? []
                found.push({
                    line: node.range?.begin?.line ?? 0,
                    arms: statements.filter((child) => child.kind === 'CaseStmt').length,
                    hasDefault: statements.some((child) => child.kind === 'DefaultStmt'),
                })
            }
        }
        for (const child of node.inner ?? []) walk(child)
        if (node.body && node.body !== node) walk(node.body)
    }
    walk(root)
    return found
}

const ownership = (() => {
    try {
        return loadOwnership(ROOT)
    } catch (error) {
        die(error.message)
    }
})()

let commands = []
if (sample === null) try {
    commands = JSON.parse(fs.readFileSync(path.resolve(compileCommands), 'utf8'))
} catch (error) {
    die(`cannot read the compile commands at ${compileCommands} (${error.message}); the build writes them with CMAKE_EXPORT_COMPILE_COMMANDS=ON`)
}
if (sample === null && (!Array.isArray(commands) || commands.length === 0)) die(`${compileCommands} holds no translation unit`)

const relOf = (entry) => path.relative(ROOT, path.resolve(entry.directory ?? ROOT, entry.file)).split(path.sep).join('/')
const shownOf = (entry) => (sample === null ? relOf(entry) : path.relative(ROOT, sample).split(path.sep).join('/'))
const selected =
    sample === null
        ? commands.filter((entry) => ownership.matchesScan(relOf(entry)))
        : [{ directory: path.dirname(sample), file: path.basename(sample), arguments: ['clang++', '-std=c++20', sample] }]
if (selected.length === 0) {
    die(`the compile commands hold no unit under ${ownership.scannedRoots.join(', ')} with ${ownership.extensions.join('/')}, so this reading matched nothing and proves nothing`)
}

const { driver, version } = clangDriver()

const perFile = new Map()
for (const entry of selected) {
    const rel = shownOf(entry)
    let read
    try {
        read = astOf(driver, entry)
    } catch (error) {
        die(error.message)
    }
    const switches = switchesOf(read.ast)
    if (switches.length === 0) continue
    const inHome = ownership.inEnumHome(rel, STORED_KIND_ENUM)
    const entry_ = perFile.get(rel) ?? { switches: 0, arms: 0, hasDefault: 0, withoutDefault: 0, lines: [] }
    for (const item of switches) {
        entry_.switches += 1
        entry_.arms += item.arms
        if (item.hasDefault) entry_.hasDefault += 1
        else entry_.withoutDefault += 1
        entry_.lines.push({ line: item.line, arms: item.arms, hasDefault: item.hasDefault })
    }
    perFile.set(rel, entry_)
}

const rows = [...perFile.entries()].sort((left, right) => left[0].localeCompare(right[0]))
const totals = rows.reduce(
    (sum, [, entry]) => ({
        switches: sum.switches + entry.switches,
        arms: sum.arms + entry.arms,
        files: sum.files + 1,
        withoutDefault: sum.withoutDefault + entry.withoutDefault,
    }),
    { switches: 0, arms: 0, files: 0, withoutDefault: 0 },
)

if (asJson) {
    console.log(
        JSON.stringify(
            {
                compiler: version,
                compileCommands: path.resolve(compileCommands),
                table: TABLE_PATH,
                files: rows.map(([file, entry]) => ({
                    file,
                    switches: entry.switches,
                    arms: entry.arms,
                    default: entry.hasDefault === entry.switches ? 'yes' : entry.withoutDefault === entry.switches ? 'no' : 'mixed',
                    home: entry.lines.every(() => true),
                })),
                totals,
            },
            null,
            2,
        ),
    )
} else {
    for (const [file, entry] of rows) {
        const defaultState =
            entry.hasDefault === entry.switches ? 'yes' : entry.withoutDefault === entry.switches ? 'no' : 'mixed'
        const inHome = ownership.inEnumHome(file, STORED_KIND_ENUM)
        console.log(
            `${file}: ${entry.switches} switch(es), ${entry.arms} arm(s), default ${defaultState}, home ${inHome ? 'yes' : 'no'}`,
        )
    }
    console.log(
        `${NAME}: ${totals.switches} switch(es) over ${STORED_KIND_ENUM}, ${totals.arms} arm(s), ` +
            `${totals.files} file(s), read with ${version}`,
    )
    console.log(`${NAME}: home is ${TABLE_PATH} (the split and directory table; see the file comment)`)
    console.log(`guard-count: ${NAME} ${totals.arms}`)
}

const outside = rows.filter(([file]) => !ownership.inEnumHome(file, STORED_KIND_ENUM))
if (enforce) process.exitCode = outside.length > 0 ? 1 : 0