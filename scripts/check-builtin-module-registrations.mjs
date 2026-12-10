// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Built-in module factories, counted at their call sites.
//
// A built-in module was entered in the kernel's table by a write in the entry that fills it:
// `factories[""] = ...` on an alias of `builtinModuleFactories()` inside
// `installStdModuleFactories()`. That write happens when the program installs its standard library,
// which is right, but nothing tied it to a table: a reader could not enumerate what the standard
// library contributes, and an edit that kept the lambda and dropped the comment left no record that
// the protocol existed. The macro `CAMEL_BUILTIN_MODULE` puts the protocol and the function that
// makes the module in one place, `scripts/gen-registrations.mjs` collects every use into the unit's
// `registrations.gen.*` table, and the unit's entry walks that table.
//
// This check is that state as a number: the writes that name their protocol where they are written,
// which are the registrations the macro replaces. The reading is 0, and
// `scripts/guards-baseline.json` holds 0 for it, so one write that comes back is a new finding.
//
// Two shapes are counted, because both are the same fact: a write through the table itself
// (`builtinModuleFactories()["profiler"] = ...`) and a write through an alias of it declared in the
// same file (`auto &factories = ...builtinModuleFactories(); factories["profiler"] = ...`). The
// macro's own body writes `builtinModuleFactories()[protocol]`, whose subscript is the macro's
// parameter and not a literal, so it is not a hit.
//
//   node scripts/check-builtin-module-registrations.mjs [--root <dir>] [--enforce] [--list-all]
//
// `--root` reads the sources of another checkout (the branches and tags this is asked about are not
// necessarily the one the tool was started in). `--list-all` prints every hit; by default only the
// first few are printed, since the count is the reading and the list is for whoever converts them.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-builtin-module-registrations'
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
 * A write into the built-in module table with its protocol written where it is written:
 * `builtinModuleFactories()["..."]` (the table read and subscripted in one expression).
 */
const DIRECT = /builtinModuleFactories\(\)\s*\[\s*"/g

/** An alias of the table, declared in the same file: `auto &factories = ...builtinModuleFactories();` */
const ALIAS = /auto\s*&\s*([A-Za-z_]\w*)\s*=\s*[^;]*builtinModuleFactories\(\)\s*;/g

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

/** The 1-based line `index` falls on in `text`. */
function lineOf(text, index) {
    return text.slice(0, index).split('\n').length
}

const hits = []
const srcDir = path.join(ROOT, 'src')
if (fs.existsSync(srcDir)) {
    for (const file of sources(srcDir, [])) {
        const rel = path.relative(ROOT, file).split(path.sep).join('/')
        const text = withoutComments(fs.readFileSync(file, 'utf8'))

        DIRECT.lastIndex = 0
        let match
        while ((match = DIRECT.exec(text)) !== null) hits.push(`${rel}:${lineOf(text, match.index)}`)

        const aliases = []
        ALIAS.lastIndex = 0
        while ((match = ALIAS.exec(text)) !== null) aliases.push(match[1])
        for (const alias of aliases) {
            const write = new RegExp(`\\b${alias}\\s*\\[\\s*"`, 'g')
            while ((match = write.exec(text)) !== null)
                hits.push(`${rel}:${lineOf(text, match.index)}`)
        }
    }
}

const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(`[${NAME}] ${hits.length} write(s) enter a built-in module with its protocol at the write`)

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
    console.log(`[${NAME}] ${hits.length} > ${ceiling}: a built-in module is entered at its write`)
    process.exitCode = 1
} else if (enforce && hits.length !== 0) {
    console.log(`[${NAME}] ${hits.length} write(s) still enter a built-in module (the reading to reach is 0)`)
    process.exitCode = 1
}