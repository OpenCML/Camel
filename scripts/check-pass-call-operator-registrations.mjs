// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pass call operator, counted where it is handed over.
//
// The slot that answers a call of a pass a program names as a value holds one operator
// (`setPassCallOperator`). It was filled by a call in `installPassCallOperator()`, next to the `std`
// protocol's executor factory: a write a reader could not enumerate, and one that named no reason
// the operator was the one it was. The macro `CAMEL_PASS_CALL_OPERATOR` names the operator at the
// write, `scripts/gen-registrations.mjs` collects every use into the unit's `registrations.gen.*`
// table, and the unit's entry walks it -- so the slot is filled during the load phase, by a
// registration a table carries, and a unit whose macro no table carries is a check failure.
//
// This check is that state as a number: a `setPassCallOperator(&...)` call that is not the macro's
// own body. The reading is 0, and `scripts/guards-baseline.json` holds 0 for it, so one call that
// comes back is a new finding.
//
// The counted spelling is the call with an operator written as an address (`&fn`), which is what the
// slot is handed and what the macro's body writes. The setter's declaration and definition
// (`void setPassCallOperator(operator_t op)`) take a parameter and are not calls, so they are not
// hits; the macro's own definition is removed before the count, so its body is not one either. A
// comment that mentions the call is not a hit: comments are blanked before the count.
//
//   node scripts/check-pass-call-operator-registrations.mjs [--root <dir>] [--enforce] [--list-all]
//
// `--root` reads the sources of another checkout (the branches and tags this is asked about are not
// necessarily the one the tool was started in). `--list-all` prints every hit; by default only the
// first few are printed, since the count is the reading and the list is for whoever converts them.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-pass-call-operator-registrations'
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

/** The slot handed an operator: `setPassCallOperator(&fn)`. */
const CALL = /setPassCallOperator\s*\(\s*&/g

/** The macro's own definition, which writes that call with its parameter. */
const MACRO = /^[ \t]*#[ \t]*define[ \t]+CAMEL_PASS_CALL_OPERATOR\b/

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

/**
 * `text` with the macro's own definition blanked out (its body is a `setPassCallOperator(&...)` call
 * with the macro's parameter). A definition runs to the first line that does not end with a
 * backslash; newlines are kept so an offset still names its line.
 */
function withoutMacroDefinition(text) {
    const lines = text.split('\n')
    const kept = []
    let inDefinition = false
    for (const line of lines) {
        if (inDefinition) {
            kept.push(' '.repeat(line.length))
            if (!line.endsWith('\\')) inDefinition = false
            continue
        }
        if (MACRO.test(line)) {
            inDefinition = line.endsWith('\\')
            kept.push(' '.repeat(line.length))
            continue
        }
        kept.push(line)
    }
    return kept.join('\n')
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
        const text = withoutMacroDefinition(withoutComments(fs.readFileSync(file, 'utf8')))
        CALL.lastIndex = 0
        let match
        while ((match = CALL.exec(text)) !== null) hits.push(`${rel}:${lineOf(text, match.index)}`)
    }
}

const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(`[${NAME}] ${hits.length} pass call operator(s) handed over outside a CAMEL_PASS_CALL_OPERATOR`)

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
    console.log(`[${NAME}] ${hits.length} > ${ceiling}: a pass call operator is handed over at its write`)
    process.exitCode = 1
} else if (enforce && hits.length !== 0) {
    console.log(
        `[${NAME}] ${hits.length} pass call operator(s) still handed over outside a ` +
            `CAMEL_PASS_CALL_OPERATOR (the reading to reach is 0)`
    )
    process.exitCode = 1
}