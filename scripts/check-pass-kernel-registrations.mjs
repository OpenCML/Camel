// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Load-time pass registration, counted.
//
// A pass's C++ side used to be one object in its own source file: `const PassKernel cmlDumpKernel(
// "std:cml", ...)` under a namespace. The constructor registers the kernel while the library loads,
// so what a library contributes is whatever the linker happened to pull in -- and a static library
// pulls in only the object files something references. A pass nobody calls by name then contributes
// nothing, and it contributes nothing silently: the registration is not "skipped", it simply never
// runs, and the failure surfaces later as "unknown pass" somewhere else.
//
// The split design (`internal/work/release-0-3-0/libcamel-split-design.cn.md`, S2) replaces these
// objects with a registration macro that a build step collects into one table per loader, called
// from that loader. This check is that state as a number: the objects that register at load time.
// The reading is 0, and `scripts/guards-baseline.json` holds 0 for it, so one object that comes back
// is a new finding -- the shape the split removes.
//
// The count is taken over the whole text of each file and not line by line: an object written as
//
//     const PassKernel
//         someKernel("std:something", ...);
//
// registers exactly like one written on a single line, and a count that misses it reads 0 while a
// pass still registers at load time.
//
//   node scripts/check-pass-kernel-registrations.mjs [--root <dir>] [--enforce] [--list-all]
//
// `--root` reads the sources of another checkout (the branches and tags this is asked about are not
// necessarily the one the tool was started in). `--list-all` prints every hit; by default only the
// first few are printed, since the count is the reading and the list is for whoever is converting
// them.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-pass-kernel-registrations'
const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

/**
 * A namespace-scope object whose construction is the registration: `const PassKernel name(` with
 * the type spelled bare (the namespaces above supply it) or qualified. Comments are stripped before
 * this runs, so the header's example object is not a hit.
 */
const OBJECT = /\bconst\s+(?:camel::execute::)?PassKernel\s+[A-Za-z_]\w*\s*[({]/g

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

/** Every `.cpp` and `.h` under `src`, in a stable order. */
function sources(dir, out) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) sources(full, out)
        else if (/\.(cpp|h)$/.test(entry.name)) out.push(full)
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
for (const file of sources(path.join(ROOT, 'src'), [])) {
    const rel = path.relative(ROOT, file).split(path.sep).join('/')
    const text = withoutComments(fs.readFileSync(file, 'utf8'))
    OBJECT.lastIndex = 0
    let match
    while ((match = OBJECT.exec(text)) !== null) {
        const line = text.slice(0, match.index).split('\n').length
        hits.push(`${rel}:${line}`)
    }
}

const shown = listAll ? hits : hits.slice(0, 10)
for (const hit of shown) console.log(`[${NAME}] ${hit}`)
if (!listAll && hits.length > shown.length)
    console.log(`[${NAME}] (${hits.length - shown.length} more, --list-all for every one)`)
console.log(`[${NAME}] ${hits.length} object(s) register a pass while the library loads`)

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
    console.log(`[${NAME}] ${hits.length} > ${ceiling}: a new pass registers while the library loads`)
    process.exitCode = 1
} else if (enforce && hits.length !== 0) {
    console.log(`[${NAME}] ${hits.length} object(s) still register at load time (the reading to reach is 0)`)
    process.exitCode = 1
}