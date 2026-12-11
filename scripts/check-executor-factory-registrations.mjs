// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Executor factories, counted at their call sites.
//
// A unit registers an executor factory with the macro `CAMEL_EXECUTOR_FACTORY`: the macro generates
// the function, `scripts/gen-registrations.mjs` collects every use of it into the unit's
// `registrations.gen.*` table, and the unit's entry walks that table. A call that names its protocol
// where it is written -- `setInstalledExecutorFactory("env", ...)` -- files a factory no table a
// reader can enumerate carries: a static link can then drop the object file that would have
// registered it, and the protocol has no executor at all -- no error, no entry, a call that fails
// somewhere else.
//
// This check is that state as a number: the calls that name their protocol at the call site, which
// are the registrations the macro replaces. The reading is 0, and `scripts/guards-baseline.json`
// holds 0 for it, so one call that comes back is a new finding.
//
// The macro's own body is `setInstalledExecutorFactory(protocol, ...)` and is not a hit: its first
// argument is the macro's parameter, not a literal. The runtime's own registration is not a hit
// either: the standard library's entry installs the `std` protocol's executor, and that call is
// named in `RUNTIME_OWN` below, because it is the one entry that registers a protocol no module
// owns.
//
//   node scripts/check-executor-factory-registrations.mjs [--root <dir>] [--enforce] [--list-all]
//
// `--root` reads the sources of another checkout (the branches and tags this is asked about are not
// necessarily the one the tool was started in). `--list-all` prints every hit; by default only the
// first few are printed, since the count is the reading and the list is for whoever converts them.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-executor-factory-registrations'
const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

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
        if (!rootArg) {
            console.error(`[${NAME}] --root needs a directory`)
            process.exit(2)
        }
    } else {
        console.error(`[${NAME}] unknown argument '${a}'`)
        process.exit(2)
    }
}
const ROOT = rootArg ? path.resolve(rootArg) : HERE
const BASELINE = path.join(HERE, 'scripts', 'guards-baseline.json')

/**
 * A registration that names its protocol where it is written:
 * `setInstalledExecutorFactory("...")`. Comments are stripped before this runs, so a comment that
 * shows the shape is not a hit.
 */
const CALL = /setInstalledExecutorFactory\s*\(\s*"/g

/**
 * The one registration that is the runtime's own: the standard library's entry installs the `std`
 * protocol's executor, and that protocol belongs to no module whose table could carry it. Every
 * other call that names a protocol at the call site belongs to a unit and has a table to be in.
 */
const RUNTIME_OWN = new Set(['src/stdlib/std/exec/pass_call_operator.cpp'])

/** Every `.cpp`, `.h` and `.inl` under `dir`, in a stable order. */
function sources(dir, out) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) sources(full, out)
        else if (/\.(cpp|h|inl)$/.test(entry.name)) out.push(full)
    }
    return out
}

/** `text` with comments blanked out, newlines kept so an offset still names its line. */
function withoutComments(text) {
    let out = ''
    for (let i = 0; i < text.length; ) {
        const two = text.slice(i, i + 2)
        if (two === '//') {
            while (i < text.length && text[i] !== '\n') {
                out += ' '
                i += 1
            }
        } else if (two === '/*') {
            const end = text.indexOf('*/', i + 2)
            const stop = end === -1 ? text.length : end + 2
            for (; i < stop; i += 1) out += text[i] === '\n' ? '\n' : ' '
        } else if (text[i] === '"' || text[i] === "'") {
            const quote = text[i]
            out += text[i]
            i += 1
            while (i < text.length && text[i] !== quote) {
                if (text[i] === '\\') {
                    out += text[i]
                    i += 1
                }
                if (i < text.length) {
                    out += text[i]
                    i += 1
                }
            }
            if (i < text.length) {
                out += text[i]
                i += 1
            }
        } else {
            out += text[i]
            i += 1
        }
    }
    return out
}

const hits = []
const srcDir = path.join(ROOT, 'src')
if (fs.existsSync(srcDir)) {
    for (const file of sources(srcDir, [])) {
        const rel = path.relative(ROOT, file).split(path.sep).join('/')
        if (RUNTIME_OWN.has(rel)) continue
        const text = withoutComments(fs.readFileSync(file, 'utf8'))
        CALL.lastIndex = 0
        let match
        while ((match = CALL.exec(text)) !== null) {
            const line = text.slice(0, match.index).split('\n').length
            hits.push(`${rel}:${line}`)
        }
    }
}

const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(`[${NAME}] ${hits.length} call(s) register an executor factory at the call site`)

let ceiling = null
try {
    const baseline = JSON.parse(fs.readFileSync(BASELINE, 'utf8'))
    if (typeof baseline[NAME] === 'number') ceiling = baseline[NAME]
} catch {
    // A missing or unreadable baseline is not a reading: the count above still is.
}
console.log(`[${NAME}] ceiling in the baseline: ${ceiling === null ? 'none recorded' : ceiling}`)
printGuardCount(NAME, hits.length)

if (ceiling !== null && hits.length > ceiling) {
    console.log(`[${NAME}] ${hits.length} > ${ceiling}: an executor factory registers at its call site`)
    process.exitCode = 1
} else if (enforce && hits.length !== 0) {
    console.log(`[${NAME}] ${hits.length} call(s) still register at the call site (the reading to reach is 0)`)
    process.exitCode = 1
}