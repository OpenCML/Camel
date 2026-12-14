#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * An operator's URI is spelled in its definition and in the registry, and nowhere else.
 *
 * Architecture section 7 ("守护") writes the invariant as "an operator's semantics live only in its
 * definition", with the mechanical check "the literal of an operator URI may appear only in the
 * definition and in the implementation registry". A `"std:op/add_l"` written in a backend, a pass or
 * a module is a second place that knows an operator by name, and the second place is what has to
 * be edited when the operator moves: the URI is the operator's identity, and identity is owned by
 * the table (`OperatorTable`) and by the declarations that fill it.
 *
 * --- what a literal is ---------------------------------------------------------
 * The core's protocol, then a `:`, a name and `/` -- the shape of the built-in namespaces
 * (`"std:op/"`, `"std:io/"`, `"std:var/"`, `"std:struct/"`, `"std:mark/"`, ...). The protocol is
 * `operator_names.h`'s `kCoreOperatorProtocol` (`std` since the core took its name, empty before
 * that, when the same URI read `":op/add_i"`), so both spellings are the same shape here: a check
 * that knew only the old one would stop seeing a core URI the day the constant changed, and read as
 * clean instead of reading as unknown. A module's own namespace (`"tensor:matmul"`) is not one.
 * `#include` lines and comments are blanked before
 * the search: a header path is not an operator name, and a comment that names a URI explains the
 * code instead of depending on it. (Before this was written the pattern took any quoted word
 * followed by a `/`, which read every `#include "camel/..."` as a URI and reported 5,631 lines.)
 *
 * --- what "the definition or the registry" is here --------------------------
 * A rule about **files**, written down rather than a list of paths kept in step by hand. A file is a
 * definition or a registry, and its URI literals are not findings, when
 *
 *   1. it sits under `src/kernel/builtin/` -- the built-in operators' definitions, the executors
 *      that run them, and the module registries that fill the table with them;
 *   2. it is `src/kernel/core/operator_table.cpp` or `src/kernel/core/operator_names.cpp`;
 *   3. it is `src/kernel/include/camel/core/operator_table.h` or `.../operator_names.h`;
 *   4. its base name contains `traits` or `registry`, wherever it sits.
 *
 * Everything else is a business file, and every built-in URI literal in it is reported once:
 * `path:line: "std:op/..."`.
 *
 * **This rule is mechanical, and it is the author's to change.** A backend's spelling table, the
 * bytecode's opcode map and a module's lowering table are among the biggest populations in the
 * list, and whether one of them *is* a registry is the judgement this check asks a reader to make.
 * If one is, add it to the rule above with the reason beside it.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-operator-uri-literals.mjs                report-only (exit 0)
 *   node scripts/check-operator-uri-literals.mjs --enforce       exit 1 when the list is not empty
 *   node scripts/check-operator-uri-literals.mjs --path <p>      scan another file or directory
 *
 * The last line is `guard-count: check-operator-uri-literals <lines>`, the number
 * `scripts/guards.mjs` compares with the baseline.
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { scanDirs, PARTS } from './lib/source-roots.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-operator-uri-literals'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

/** The directories the scan covers by default, the same set the other source checks read. */
// `src` holds the five blocks and the standard library since the move, and the seven
// tools are `src/tools`; a directory a checkout does not have is skipped rather than stat'ed, so a
// tree of either layout is scanned instead of crashing on the way in.
const SCANNED = scanDirs(PARTS, ROOT) // every part: the list is scripts/lib/source-roots.mjs

const SOURCE = /\.(?:h|hpp|hh|hxx|cpp|cc|cxx)$/

/**
 * A built-in operator URI literal: `"std:op/add_l"`, `"std:io/println"`, `"std:op/"` as a prefix,
 * and the same literals as they read before the core took its name (`":op/add_l"`). The protocol is
 * optional in the pattern so that the check keeps seeing a literal whose spelling is one constant
 * away from changing -- the constant is `kCoreOperatorProtocol` in `operator_names.h`, and a pattern
 * pinned to the current value turns "an operator named outside its definition" into "no findings".
 */
const URI_LITERAL = /"((?:std)?:[A-Za-z_][A-Za-z0-9_]*\/[^"\n]*)"/g

/**
 * The same name spelled without the protocol and handed to the function that adds it:
 * `coreOperatorUri("op/add_l")` names `std:op/add_l` as surely as the full literal does, and a file
 * that writes it is a second place that knows the operator by name. It is read as the literal it
 * builds, so moving the protocol out of the string does not move the name out of the file.
 */
const BUILT_URI = /\bcoreOperatorUri\s*\(\s*"([A-Za-z_][A-Za-z0-9_]*\/[^"\n]*)"\s*\)/g

/** The files the rule names outright, relative to the tree. */
const HOME_FILES = new Set([
    'src/kernel/core/operator_table.cpp',
    'src/kernel/core/operator_names.cpp',
    'src/kernel/include/camel/core/operator_table.h',
    'src/kernel/include/camel/core/operator_names.h',
])

/** A base name that says "traits table" or "registry" is a definition wherever it sits. */
const HOME_NAME = /(?:traits|registry)/i

/** The one directory whose whole tree is a definition: the built-in operators and their executors. */
const HOME_TREE = 'src/kernel/builtin/'

/** Replaces `#include` lines with spaces: a header path is not an operator name. */
export function stripIncludes(text) {
    return text.replace(/^[ \t]*#[ \t]*include[^\n]*/gm, (line) => ' '.repeat(line.length))
}

/** Replaces comments with spaces and leaves string literals alone, so offsets and lines survive. */
export function stripComments(text) {
    const out = text.split('')
    let index = 0
    while (index < out.length) {
        const two = text.slice(index, index + 2)
        if (two === '//') {
            while (index < out.length && text[index] !== '\n') out[index++] = ' '
        } else if (two === '/*') {
            out[index++] = ' '
            out[index++] = ' '
            while (index < out.length && text.slice(index, index + 2) !== '*/') {
                if (text[index] !== '\n') out[index] = ' '
                index += 1
            }
            if (index < out.length) {
                out[index++] = ' '
                out[index++] = ' '
            }
        } else if (text[index] === '"' || text[index] === "'") {
            // A quote opens a literal: step over it so a `//` or `/*` inside is not a comment.
            const quote = text[index]
            index += 1
            while (index < out.length && text[index] !== quote) {
                if (text[index] === '\\') index += 1
                index += 1
            }
            if (index < out.length) index += 1
        } else {
            index += 1
        }
    }
    return out.join('')
}

/** The operator URI literals of one file's text, outside comments and `#include` lines. */
export function findUris(text) {
    const code = stripComments(stripIncludes(text))
    const at = (match) => code.slice(0, match.index).split('\n').length
    return [
        ...[...code.matchAll(URI_LITERAL)].map((match) => ({ line: at(match), uri: `"${match[1]}"` })),
        ...[...code.matchAll(BUILT_URI)].map((match) => ({ line: at(match), uri: `coreOperatorUri("${match[1]}")` })),
    ].sort((x, y) => x.line - y.line)
}

function sourceFilesUnder(target) {
    const stat = fs.statSync(target)
    if (stat.isFile()) return SOURCE.test(target) ? [target] : []
    const files = []
    const walk = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            if (entry.name.startsWith('.') || entry.name === 'node_modules' || entry.name === 'build') {
                continue
            }
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) walk(full)
            else if (SOURCE.test(entry.name)) files.push(full)
        }
    }
    walk(target)
    return files
}

const shown = (file) => path.relative(ROOT, file).split(path.sep).join('/')

/** Whether `file` is a definition or a registry, by the rule in the file comment. */
function isHome(file) {
    const relative = shown(file)
    if (relative.startsWith(HOME_TREE)) return true
    if (HOME_FILES.has(relative)) return true
    return HOME_NAME.test(path.basename(file))
}

function main(argv) {
    const enforce = argv.includes('--enforce')
    const paths = []
    for (let index = 0; index < argv.length; index += 1) {
        const arg = argv[index]
        if (arg === '--path') {
            const value = argv[index + 1]
            if (!value) {
                console.error(`${NAME}: --path needs a file or a directory`)
                return 2
            }
            paths.push(path.resolve(value))
            index += 1
        } else if (arg !== '--enforce') {
            console.error(`${NAME}: unknown argument '${arg}'`)
            return 2
        }
    }

    const targets = paths.length > 0 ? paths : SCANNED.map((name) => path.join(ROOT, name))
    const scanned = targets
        .filter((target) => fs.existsSync(target))
        .flatMap((target) => sourceFilesUnder(target))
    if (scanned.length === 0) {
        console.error(`${NAME}: ${targets.join(', ')} holds no C++ source, so this check proves nothing`)
        return 2
    }

    const findings = []
    for (const file of scanned) {
        if (isHome(file)) continue
        for (const found of findUris(fs.readFileSync(file, 'utf8'))) findings.push({ file, ...found })
    }
    findings.sort(
        (left, right) =>
            left.file.localeCompare(right.file) || left.line - right.line || left.uri.localeCompare(right.uri),
    )

    for (const finding of findings) {
        console.log(
            `${shown(finding.file)}:${finding.line}: ${finding.uri} -- operator URI literal outside a ` +
                'definition or a registry',
        )
    }
    const files = new Set(findings.map((finding) => shown(finding.file)))
    console.log(
        `${NAME}: ${findings.length} operator URI literal(s) outside a definition or a registry, in ` +
            `${files.size} file(s) of ${scanned.length} source file(s) scanned`,
    )
    console.log(
        `${NAME}: home is ${HOME_TREE}**, ${[...HOME_FILES].join(', ')}, and any *traits* / *registry* ` +
            'file (see the file comment)',
    )
    printGuardCount(NAME, findings.length)
    if (enforce && findings.length > 0) {
        console.error(
            `${NAME}: a business file spells an operator's URI: the URI is the operator's identity and ` +
                'it is owned by the table and the declarations that fill it (architecture, section 7)',
        )
        return 1
    }
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main(process.argv.slice(2))
}
