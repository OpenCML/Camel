#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A script starts its children through `scripts/lib/child-process.mjs`, never through the module it
 * wraps.
 *
 * `child-process.mjs` hides the console window on Windows, and the reason it exists as one module is
 * that the guarantee has to hold for *every* child, including the ones added later. A file that
 * imports `node:child_process` directly gets the raw functions and opens a window on a workstation
 * with no console of its own -- so the module's own header states the convention ("every script in
 * this repository takes its child-process functions from here"), and this check is what makes the
 * statement true instead of remembered.
 *
 * --- what is searched, and what is not a finding ------------------------------------------
 * `scripts/` and `test/tools/` are the two places the convention covers. `scripts/lib/child-process.mjs`
 * is the door itself: it wraps `node:child_process`, so it is the one file that may name the module.
 *
 * A *finding* is an import or a require of the module: `import { spawn } from 'node:child_process'`,
 * `const { execFileSync } = require('node:child_process')`, a dynamic `import('node:child_process')`.
 * A *string or comment* that happens to contain the same text is not one. Several tests write a
 * stand-in script into a temporary directory and hand it to the tool under test; those stand-ins are
 * text this repository generates, they live outside the tree when they run, and they are the subject
 * of the test rather than a caller in this repository. Comments say why a rule exists; blanking them
 * keeps a sentence about the module from reading as a use of it.
 *
 * --- usage ------------------------------------------------------------------------------
 *   node scripts/check-child-process-imports.mjs              report-only (exit 0)
 *   node scripts/check-child-process-imports.mjs --enforce    exit 1 when a direct import is found
 *   node scripts/check-child-process-imports.mjs --path <p>   scan another file or directory
 *
 * The last line is `guard-count: check-child-process-imports <n>`, the number `scripts/guards.mjs`
 * compares with the baseline (0: the whole invariant, so a new direct import is a new finding).
 */

import fs from 'node:fs'
import path from 'node:path'
import { parseOptions } from './lib/args.mjs'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-child-process-imports'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const DOOR = path.join(ROOT, 'scripts', 'lib', 'child-process.mjs')
const MODULE = 'node:child_process'
const SCANNED_DIRS = [path.join(ROOT, 'scripts'), path.join(ROOT, 'test', 'tools')]

/** Every `.mjs`, `.js` and `.cjs` under `dir`, in a stable order. */
function filesUnder(dir) {
    const found = []
    const walk = (here) => {
        let entries
        try {
            entries = fs.readdirSync(here, { withFileTypes: true })
        } catch {
            return
        }
        for (const entry of entries) {
            const full = path.join(here, entry.name)
            if (entry.isDirectory()) walk(full)
            else if (/\.(?:mjs|cjs|js)$/.test(entry.name)) found.push(full)
        }
    }
    walk(dir)
    return found.sort((left, right) => left.localeCompare(right))
}

/**
 * `text` with every string and comment blanked, plus the spans, so a match of the module's name can
 * be told apart from code that imports it: a span that follows `from` or `require(` is a specifier.
 */
function splitCode(text) {
    const masked = Array.from(text)
    const spans = []
    const blank = (from, to) => {
        for (let i = from; i < to; i += 1) if (masked[i] !== '\n') masked[i] = ' '
    }
    let i = 0
    while (i < text.length) {
        const two = text.slice(i, i + 2)
        if (two === '//') {
            const end = text.indexOf('\n', i)
            const stop = end === -1 ? text.length : end
            spans.push({ kind: 'comment', start: i, end: stop })
            blank(i, stop)
            i = stop
            continue
        }
        if (two === '/*') {
            const end = text.indexOf('*/', i + 2)
            const stop = end === -1 ? text.length : end + 2
            spans.push({ kind: 'comment', start: i, end: stop })
            blank(i, stop)
            i = stop
            continue
        }
        const quote = text[i]
        if (quote === '"' || quote === "'" || quote === '`') {
            let j = i + 1
            while (j < text.length) {
                if (text[j] === '\\') {
                    j += 2
                    continue
                }
                if (text[j] === quote) {
                    j += 1
                    break
                }
                j += 1
            }
            spans.push({ kind: quote === '`' ? 'template' : 'string', start: i, end: j })
            // Blank the delimiters and the body, so a name inside the string is not read as code.
            blank(i, Math.min(j, text.length))
            i = j
            continue
        }
        i += 1
    }
    return { masked: masked.join(''), spans }
}

/** The specifier a string span is, when the code just before it is an import or a require. */
function isSpecifier(masked, span) {
    const before = masked.slice(Math.max(0, span.start - 200), span.start).replace(/\s+$/, '')
    return /(?:^|[^\w$.])(?:from|import|require\s*\(|require\.resolve\s*\()$/.test(before)
}

/** The findings in one file: `{ line, text }` per direct import or require. */
function findingsIn(text) {
    const { masked, spans } = splitCode(text)
    const findings = []
    let at = text.indexOf(MODULE)
    while (at !== -1) {
        const inside = spans.find((span) => at >= span.start && at < span.end)
        let finding = false
        if (!inside) finding = true // bare in code, which only an import or require can be here
        else if (inside.kind !== 'comment' && isSpecifier(masked, inside)) finding = true
        if (finding) {
            const line = text.slice(0, at).split('\n').length
            findings.push({ line, text: text.split('\n')[line - 1].trim() })
        }
        at = text.indexOf(MODULE, at + MODULE.length)
    }
    return findings
}

function main(argv) {
    const cli = parseOptions(argv, {
        label: NAME,
        usage: 'node scripts/check-child-process-imports.mjs [--enforce] [--path <p>]',
        options: [{ name: '--enforce' }, { name: '--path', value: true }],
    })
    const enforce = cli.has('--enforce')
    const extra = cli.value('--path') || null

    const files = extra ? filesUnder(path.resolve(extra)) : SCANNED_DIRS.flatMap((dir) => filesUnder(dir))
    const scanned = files.filter((file) => path.resolve(file) !== path.resolve(DOOR))
    const shown = (file) => path.relative(ROOT, file).split(path.sep).join('/')

    const findings = []
    for (const file of scanned) {
        for (const found of findingsIn(fs.readFileSync(file, 'utf8'))) findings.push({ file, ...found })
    }

    for (const found of findings) {
        console.log(
            `${shown(found.file)}:${found.line}: ${found.text} -- takes its child-process functions ` +
                'from node:child_process instead of scripts/lib/child-process.mjs',
        )
    }
    const count = findings.length
    console.log(
        `${NAME}: ${count} direct import(s) or require(s) of ${MODULE} outside ` +
            'scripts/lib/child-process.mjs, in ' +
            `${new Set(findings.map((found) => shown(found.file))).size} file(s) of ${scanned.length} file(s) scanned`,
    )
    printGuardCount(NAME, count)
    if (enforce && count > 0) {
        console.error(
            `${NAME}: a script starts its children through ${MODULE} itself, so the hidden window ` +
                'this repository guarantees is that file\'s to lose: import { spawn, spawnSync, ' +
                'execFileSync, execFile, execSync, exec, fork } from scripts/lib/child-process.mjs',
        )
        return 1
    }
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main(process.argv.slice(2))
}