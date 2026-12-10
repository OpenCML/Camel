#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * An effect is decided in the fact layer, and nowhere else.
 *
 * Architecture section 7 ("守护") writes the invariant as "an effect is decided only through the
 * fact layer". Today the fact layer is `core.effects` / `core.nodeEffects` / `core.regionEffects` /
 * `core.operatorEffects` (`camel/runtime/core_facts.h`, the walk in `src/kernel/runtime/effect*`)
 * and the one reading of an operator's record, `effectSummaryOfOperator` (`camel/runtime/effects.h`);
 * `arrangeableKind` is the fact that states "freely arrangeable" from them. The old atoms
 * `isPure` / `hasExternalEffect` no longer exist: an operator's record now says what it does
 * through three atoms, and this check reads those.
 *
 *   - `writesProgramState`  the record's write declaration (`OperatorTable`);
 *   - `reachesOutside`      a resource class that lies outside the program (`resource_semantics.h`);
 *   - `nodeMayFault`        whether a node may fault (`graph_placement.h`, `draft.h`).
 *
 * The finding is the **statement that names two of the three atoms** outside the fact layer and the
 * operator definition: that statement is building "has an effect" or "may be moved" by hand, a
 * second entry to an answer the fact layer already gives. A statement that reads one atom is a
 * reading, counted and listed but not a finding: asking one question of one atom is not assembling
 * an answer. Asking the fact layer for its answer (`effectSummaryOfOperator`,
 * `declaredEffectsOfOperator`, `nodeEffects`, `graph.is_pure`) is what the invariant wants and is
 * not looked for at all.
 *
 * --- what "the fact layer" is here ------------------------------------------
 * Derived from the source, not from a list of files a person keeps in step by hand. The **home** of
 * a symbol is the directory tree of the header that declares it, the files that declare or define
 * it, and the `.cpp` files under `src/kernel/` named after a declaring header. That puts the
 * operator definition (`src/kernel/include/camel/core/`), the runtime's graph and effect code
 * (`src/kernel/include/camel/runtime/`, the `.cpp` files named after those headers) and the fact
 * framework (`src/kernel/facts/`, through `arrangeableKind`) at home. When a named symbol has no
 * declaring file at all, the check refuses (exit 2) instead of passing over nothing.
 *
 * **This rule is mechanical, and it is the author's to change.** If a file outside these trees is
 * where the answer belongs, move the answer there or add the file to `EXEMPT` with the reason
 * beside it.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-effect-facts.mjs                the list, in report-only mode (exit 0)
 *   node scripts/check-effect-facts.mjs --enforce       exit 1 when a statement assembles the answer
 *   node scripts/check-effect-facts.mjs --path <p>      scan another file or directory (a sample)
 *
 * The last line is `guard-count: check-effect-facts <findings>`, the number `scripts/guards.mjs`
 * compares with the baseline.
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { scanDirs, PARTS } from './lib/source-roots.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-effect-facts'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

/** The directories the scan covers by default, the same set the other source checks read. */
// `src` holds the five blocks and the standard library since the move, and the seven
// tools are `src/tools`; a directory a checkout does not have is skipped rather than stat'ed, so a
// tree of either layout is scanned instead of crashing on the way in.
const SCANNED = scanDirs(PARTS, ROOT) // every part: the list is scripts/lib/source-roots.mjs

const SOURCE = /\.(?:h|hpp|hh|hxx|cpp|cc|cxx)$/
const HEADER = /(?:\.h|\.hpp|\.hh|\.hxx)$/

/** The atoms an effect is assembled from. */
const SYMBOLS = ['writesProgramState', 'reachesOutside', 'nodeMayFault']

/** The functions that hand out the fact layer's answer: their own home is the fact layer. */
const ANSWERS = ['effectSummaryOfOperator', 'arrangeableKind']

/** `.cpp` files named after a declaring header are home only inside this tree. */
const IMPL_TREE = 'src/kernel/'

/** The effect walk and the core facts are the fact layer's own files, whatever header declares them. */
const FACT_FILE_PREFIXES = ['src/kernel/runtime/effect', 'src/kernel/runtime/core_facts']

/** Files that read the atoms and answer another question, with the reason. */
const EXEMPT = new Map()

/** Replaces comments and string/character literals with spaces, so offsets and lines survive. */
export function stripCommentsAndStrings(text) {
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
            const quote = text[index]
            out[index++] = ' '
            while (index < out.length && text[index] !== quote) {
                if (text[index] === '\\') out[index++] = ' '
                if (index < out.length) {
                    if (text[index] !== '\n') out[index] = ' '
                    index += 1
                }
            }
            if (index < out.length) out[index++] = ' '
        } else {
            index += 1
        }
    }
    return out.join('')
}

/**
 * Whether `line` declares or defines `symbol` rather than using it: `bool name(args) const {`,
 * `bool name(args);`. A qualified use (`->name(`, `.name(`) is not a declaration.
 */
export function declaresSymbol(line, symbol) {
    const expression = new RegExp(
        `^([^;{}()=]*[\\s>:])${symbol}\\s*\\([^()]*\\)\\s*(?:const\\s*)?(?:noexcept\\s*)?[;{]\\s*$`,
    )
    const match = expression.exec(line.trim())
    if (match === null) return false
    return !/(?:->|\.)$/.test(match[1])
}

/** The statement an offset sits in: from the last `;`/`{`/`}` to the next one. */
export function statementAt(text, offset) {
    const boundary = (index) => ';{}'.includes(text[index])
    let start = offset
    while (start > 0 && !boundary(start - 1)) start -= 1
    let end = offset
    while (end < text.length && !boundary(end)) end += 1
    return text.slice(start, end)
}

/**
 * The findings and readings of one file's text: a statement naming two or more distinct atoms is a
 * finding (one per atom occurrence in it), one naming a single atom is a reading.
 */
export function classify(text) {
    const stripped = stripCommentsAndStrings(text)
    const findings = []
    const readings = []
    for (const symbol of SYMBOLS) {
        for (const match of stripped.matchAll(new RegExp(`\\b${symbol}\\b`, 'g'))) {
            const statement = statementAt(stripped, match.index)
            const line = stripped.slice(0, match.index).split('\n').length
            const others = SYMBOLS.filter(
                (other) => other !== symbol && new RegExp(`\\b${other}\\b`).test(statement),
            )
            if (others.length > 0) findings.push({ line, symbol, others })
            else readings.push({ line, symbol })
        }
    }
    return { findings, readings }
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

/** The home of `symbols`: their declaring headers' trees, the declaring files, and their impls. */
function homeOf(files, symbols) {
    const declaring = new Set()
    const declared = new Map(symbols.map((symbol) => [symbol, 0]))
    for (const file of files) {
        const text = stripCommentsAndStrings(fs.readFileSync(file, 'utf8'))
        for (const line of text.split('\n')) {
            for (const symbol of symbols) {
                if (!declaresSymbol(line, symbol)) continue
                declared.set(symbol, declared.get(symbol) + 1)
                declaring.add(file)
            }
        }
    }
    for (const [symbol, count] of declared) {
        if (count === 0) {
            console.error(
                `${NAME}: no file declares or defines '${symbol}', so this check would report a home ` +
                    'it never found and prove nothing',
            )
            process.exit(2)
        }
    }
    const headers = [...declaring].filter((file) => HEADER.test(file))
    const dirs = [...new Set(headers.map((file) => path.dirname(file)))]
    const stems = new Set(headers.map((file) => path.basename(file).replace(SOURCE, '')))
    const impls = new Set(
        files.filter(
            (file) =>
                !HEADER.test(file) &&
                shown(file).startsWith(IMPL_TREE) &&
                stems.has(path.basename(file).replace(SOURCE, '')),
        ),
    )
    return { files: declaring, dirs, impls }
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

    // The home is always derived from the whole tree, never from the sample: a sample is a place to
    // read findings from, and moving the boundary with it would make `--path` measure another rule.
    const tree = SCANNED.map((name) => path.join(ROOT, name))
        .filter((target) => fs.existsSync(target))
        .flatMap((target) => sourceFilesUnder(target))
    const atoms = homeOf(tree, SYMBOLS)
    const fact = homeOf(tree, ANSWERS)
    const homeFiles = new Set([...atoms.files, ...fact.files])
    const homeImpls = new Set([...atoms.impls, ...fact.impls])
    const homeDirs = [...new Set([...atoms.dirs, ...fact.dirs])]
    const isHome = (file) =>
        homeFiles.has(file) ||
        FACT_FILE_PREFIXES.some((prefix) => shown(file).startsWith(prefix)) ||
        homeImpls.has(file) ||
        homeDirs.some((dir) => file.startsWith(dir + path.sep))

    const targets = paths.length > 0 ? paths : SCANNED.map((name) => path.join(ROOT, name))
    const scanned = targets
        .filter((target) => fs.existsSync(target))
        .flatMap((target) => sourceFilesUnder(target))
    if (scanned.length === 0) {
        console.error(`${NAME}: ${targets.join(', ')} holds no C++ source, so this check proves nothing`)
        return 2
    }

    const findings = []
    const readings = []
    for (const file of scanned) {
        if (isHome(file) || EXEMPT.has(shown(file))) continue
        const found = classify(fs.readFileSync(file, 'utf8'))
        for (const item of found.findings) findings.push({ file, ...item })
        for (const item of found.readings) readings.push({ file, ...item })
    }
    const byPlace = (left, right) =>
        left.file.localeCompare(right.file) || left.line - right.line || left.symbol.localeCompare(right.symbol)
    findings.sort(byPlace)
    readings.sort(byPlace)

    for (const finding of findings) {
        console.log(
            `${shown(finding.file)}:${finding.line}: ${finding.symbol} with ${finding.others.join(', ')} -- ` +
                'assembles an effect answer outside the fact layer',
        )
    }
    for (const reading of readings) {
        console.log(`${shown(reading.file)}:${reading.line}: ${reading.symbol} -- one atom, read as itself`)
    }
    const files = new Set(findings.map((finding) => shown(finding.file)))
    const places = new Set(readings.map((reading) => shown(reading.file)))
    console.log(
        `${NAME}: ${findings.length} statement(s) assembling the answer outside the fact layer, in ` +
            `${files.size} file(s); ${readings.length} statement(s) reading one atom as itself, in ` +
            `${places.size} file(s); ${scanned.length} source file(s) scanned`,
    )
    printGuardCount(NAME, findings.length)
    // The guard above counts what a file assembles *outside* the fact layer. The gate's reading is
    // the other number on the sentence: the atoms still read as themselves, where a fact-layer answer
    // exists and is not asked for. Two counts, two names, because they are two different debts.
    printGuardCount(`${NAME}-readings`, readings.length)
    if (enforce && findings.length > 0) {
        console.error(
            `${NAME}: a file outside the fact layer assembles an operator's effect from its atoms: the ` +
                'answer is one fact -- `EffectSummary` (`core.nodeEffects`) for "does it have an ' +
                'effect" and `core.arrangeable` for "may a pass move it" (design principles 3.4)',
        )
        return 1
    }
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exitCode = main(process.argv.slice(2))
}
