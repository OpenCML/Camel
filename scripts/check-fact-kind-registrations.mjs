// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Kinds of fact, counted at their call sites.
//
// A kind was written as a function that registered itself on the first reader's call
// (`static const KindId id = registerKind<T>(Kind<T>{...})`), and two of the kernel's kinds were
// forced to exist at library load by a file-scope object that called that function once. Neither
// shape says, anywhere a reader can enumerate, which kinds a unit contributes: the first registers
// whenever a reader happens to ask, and the second registers while the library loads, which is not
// the load phase of a block or a module (design principles 16: registration happens while the unit
// loads and is frozen after). The macro `CAMEL_FACT_KIND` names the kind and its registration in one
// place, `scripts/gen-registrations.mjs` collects every use into the unit's `registrations.gen.*`
// table, and the unit's install entry -- the kernel's analysis entry, a module's `load` -- walks it.
//
// This check is that state as a number: a `registerKind<...>` call that is not written inside a
// `CAMEL_FACT_KIND(...)` invocation, which is a registration the macro replaces. The reading is 0,
// and `scripts/guards-baseline.json` holds 0 for it, so one call that comes back is a new finding.
//
// The counted spelling is `registerKind<T>(...)` -- the call with an explicit template argument,
// which is how both registries are asked for a kind whose value type is named at the call: the
// analysis registry (`camel::facts`, `registerKind<T>(Kind<T>{...})`) and the runtime registry the
// modules write through (`camel::runtime::fact`, `registerKind<T>({...})`). The kernel's runtime
// registry spells its calls `registerKind(KindSpec<T>{...})` with no template argument at the call
// (`src/kernel/runtime/core_facts.cpp`, out of this kind's scope: another registry, and the design
// does not list them), so they are not hits here. A comment that mentions the call is not a hit
// either: comments are blanked before the count.
//
//   node scripts/check-fact-kind-registrations.mjs [--root <dir>] [--enforce] [--list-all]
//
// `--root` reads the sources of another checkout (the branches and tags this is asked about are not
// necessarily the one the tool was started in). `--list-all` prints every hit; by default only the
// first few are printed, since the count is the reading and the list is for whoever converts them.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-fact-kind-registrations'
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

/** A registration call with the value type named at the call: `registerKind<T>(...)`. */
const CALL = /\bregisterKind\s*</g

/** One use of the macro, whose argument is where a registration call belongs. */
const MACRO = /\bCAMEL_FACT_KIND\s*\(/g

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

/** The spans of every macro use, from its `(` to the matching `)`. */
function macroSpans(text) {
    const spans = []
    MACRO.lastIndex = 0
    let match
    while ((match = MACRO.exec(text)) !== null) {
        const open = match.index + match[0].length - 1
        let depth = 0
        let i = open
        for (; i < text.length; i += 1) {
            if (text[i] === '(') depth += 1
            else if (text[i] === ')') {
                depth -= 1
                if (depth === 0) break
            }
        }
        spans.push([open, i])
    }
    return spans
}

const hits = []
const srcDir = path.join(ROOT, 'src')
if (fs.existsSync(srcDir)) {
    for (const file of sources(srcDir, [])) {
        const rel = path.relative(ROOT, file).split(path.sep).join('/')
        const text = withoutComments(fs.readFileSync(file, 'utf8'))
        const spans = macroSpans(text)
        CALL.lastIndex = 0
        let match
        while ((match = CALL.exec(text)) !== null) {
            // Only the macro's own expansion runs the registration, so a call inside a use of the
            // macro is the state this check wants and a call anywhere else is a hit.
            const inside = spans.some(([start, end]) => match.index >= start && match.index <= end)
            if (!inside) hits.push(`${rel}:${lineOf(text, match.index)}`)
        }
    }
}

const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(`[${NAME}] ${hits.length} kind(s) register outside a CAMEL_FACT_KIND`)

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
    console.log(`[${NAME}] ${hits.length} > ${ceiling}: a kind registers outside its macro`)
    process.exitCode = 1
} else if (enforce && hits.length !== 0) {
    console.log(`[${NAME}] ${hits.length} kind(s) still register outside a CAMEL_FACT_KIND (the reading to reach is 0)`)
    process.exitCode = 1
}