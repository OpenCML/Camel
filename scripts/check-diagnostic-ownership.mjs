// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A diagnostic is raised by the stage that owns its rule, and by no other.
 *
 * The registry (src/kernel/diagnostics/registry.tsv) declares, for every diagnostic, the stage
 * whose rule it reports. This script reads that column and checks it against the code.
 *
 * Every row has a value; there is no empty stage, because an empty cell reads as "not decided
 * yet" rather than as "belongs to no compile stage". The values are the four stages a program is
 * compiled by, the shared name rule, and the two sections of the registry that are not stages:
 *
 *   parse    src/parse/**                       the scanner, the parser and the AST builder
 *   gct      src/compile/src/gct/**             the construction tree builder (the retiring half)
 *   gir      src/compile/src/gir/**             the graph builder (the half the rewrite keeps)
 *   library  src/stdlib/**                      a library pass's own refusals
 *   names    src/compile/src/name_layers.h      what a written name means: the one list of rows,
 *                                               and the one report of a name several rows cannot
 *                                               tell apart -- used by gct and gir, owned by neither
 *   runtime  --                                 the run's own faults (RuntimeDiag)
 *   internal --                                 the compiler's broken state (InternalDiag)
 *
 * The rule for a compile stage is the strict one: a `SemanticDiag::Name`, `SyntaxDiag::Name` or
 * `LexicalDiag::Name` has to be written inside the directory of its stage. `names` is a place in
 * the same sense rather than a directory: its names may be written in that one header and nowhere
 * else, so a raise in gct or in gir is off the rule just as a raise outside `src/parse` is off
 * parse's. A mention anywhere else -- src/kernel, src/compile/src/module_source.cpp (the loader
 * between the stages), src/bindings, src/tools -- is a violation: the rule has a home and this is
 * it being written somewhere else. The loader's two diagnostics (`ModuleNotFound`,
 * `ModuleParseFailed`) are the known example, and they are reported rather than excused.
 *
 * The two non-stages:
 *   runtime  a `RuntimeDiag::Name` must not be written in the front end's directories
 *            (src/parse, src/compile/src/gct, src/compile/src/gir): the program's run-time faults
 *            are not the compiler's to raise while compiling it. Nothing else is judged: a
 *            RuntimeDiag in src/kernel or src/stdlib is the runtime (or the runtime library)
 *            raising its own fault, which is what the section is for. src/stdlib is left out of
 *            the forbidden three on purpose: it is both the library stage's directory for
 *            compile-time refusals and the runtime library's own code, and it raises RuntimeDiag
 *            hundreds of times as the running program's library, not as the compiler.
 *   internal the position is not judged: it is the compiler's own broken state, and where it is
 *            detected says nothing about which stage owns it.
 *
 * What this script is not: it does not count a name in the catalog itself. The registry, its
 * examples and the message tables generated from them
 * (src/kernel/diagnostics/, src/kernel/core/error/diagnostics/messages/) mention every name; they
 * declare it, they do not raise it. A name in a comment is a mention too, and a comment is read as
 * a comment whether it is a line comment or a block one: a line whose code part is empty is skipped,
 * and a line inside a block comment has no code part, however that line starts.
 *
 * Usage:
 *   node scripts/check-diagnostic-ownership.mjs            report; exit 0 (a reading)
 *   node scripts/check-diagnostic-ownership.mjs --enforce  exit 1 when a name is raised off its stage
 *   node scripts/check-diagnostic-ownership.mjs --full     every violating name, not the first 20
 *   node scripts/check-diagnostic-ownership.mjs --derive   name, stage, stages seen, sites (one line
 *                                                          per name) -- the form the registry column
 *                                                          is written from
 *
 * The last line of a report is `guard-count: check-diagnostic-ownership <n>`: names raised off
 * their owner plus registry rows that cannot name one, the number a daily reading records.
 *   node scripts/check-diagnostic-ownership.mjs --name X   every site of one diagnostic, and whether
 *                                                          each one is off its stage
 */

import fs from 'fs'
import path from 'path'
import { fileURLToPath } from 'url'
import { parseOptions } from './lib/args.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const REGISTRY = 'src/kernel/diagnostics/registry.tsv'

/// The compile stages, and the directory of each. The order is the reading order of a program's
/// front end.
const STAGES = [
    ['parse', 'src/parse/'],
    ['gct', 'src/compile/src/gct/'],
    ['typecheck', 'src/compile/src/typecheck/'],
    ['gir', 'src/compile/src/gir/'],
    ['library', 'src/stdlib/'],
]

/// The shared name rule's one file. It is not a directory: the rows of the order and the report of
/// an ambiguous name are written here once, both builders read them, and neither owns them -- so
/// this file is the whole of the `names` stage's place, and a raise of one of its names in any
/// other file is off the rule.
const NAME_HOME = 'src/compile/src/name_layers.h'

/// The values that are not stages. `runtime` forbids a mention only in the front end's
/// directories; `internal` is not judged at all.
const NOT_STAGES = ['runtime', 'internal']
const FRONT_END = [
    'src/parse/',
    'src/compile/src/gct/',
    'src/compile/src/typecheck/',
    'src/compile/src/gir/',
]

/// The catalog itself: every name is declared here, so a name found here says nothing about who
/// raises it.
const NOT_A_RAISE = ['src/kernel/diagnostics/', 'src/kernel/core/error/diagnostics/messages/']

/// The enum each section of the registry declares its names in. `InternalDiag` is left out: its
/// position is exempt by the rule above.
const ENUM_OF_SECTION = new Map([
    ['semantic', 'SemanticDiag'],
    ['syntax', 'SyntaxDiag'],
    ['lexical', 'LexicalDiag'],
    ['runtime', 'RuntimeDiag'],
])
const SCANNED_ENUMS = [...new Set(ENUM_OF_SECTION.values())]

const SOURCE_EXT = new Set(['.cpp', '.h', '.hpp', '.cc'])
parseOptions(process.argv.slice(2), {
    label: 'check-diagnostic-ownership',
    usage: 'node scripts/check-diagnostic-ownership.mjs [--name <rule>] [--derive] [--full] [--enforce]',
    options: [{ name: '--name', value: true }, { name: '--derive' }, { name: '--full' }, { name: '--enforce' }],
})
const ARG = new Set(process.argv.slice(2))
const valueOf = (flag) => {
    const i = process.argv.indexOf(flag)
    return i < 0 ? null : process.argv[i + 1] ?? null
}

function stageOfFile(rel) {
    if (rel === NAME_HOME) return 'names'
    for (const [stage, dir] of STAGES) {
        if (rel.startsWith(dir)) return stage
    }
    return null
}

/// Every source file under `src`, minus the catalog.
function sourceFiles(dir = 'src', out = []) {
    const abs = path.join(ROOT, dir)
    for (const entry of fs.readdirSync(abs, { withFileTypes: true })) {
        const rel = `${dir}/${entry.name}`
        if (entry.isDirectory()) {
            if (NOT_A_RAISE.some((prefix) => `${rel}/`.startsWith(prefix))) continue
            if (entry.name === 'out' || entry.name === 'node_modules' || entry.name === '.git') continue
            sourceFiles(rel, out)
        } else if (SOURCE_EXT.has(path.extname(entry.name))) {
            out.push(rel)
        }
    }
    return out
}

/// The code part of each line of a file: everything before a `//` comment, and nothing at all on a
/// line that is only a comment -- including a line inside a `/* ... */` block comment. The catalog's
/// prose quotes diagnostics in comments often enough that a plain text search would count them as
/// raises, and a block comment is prose the same way a line comment is; whether a line is inside one
/// depends on the lines above it, which is why this reads a whole file and not one line.
///
/// A quoted string is skipped, so that `"a /* b"` does not open a comment at that point. A raw
/// string (`R"(...)"`) is not tracked; this repository's sources use none, and none may be added
/// without this reading being revisited.
function codePartOfFile(lines) {
    const parts = []
    let inBlock = false
    for (const line of lines) {
        let code = ''
        let quote = null
        for (let i = 0; i < line.length; ) {
            if (inBlock) {
                if (line.startsWith('*/', i)) {
                    inBlock = false
                    i += 2
                } else {
                    i += 1
                }
                continue
            }
            if (quote !== null) {
                if (line[i] === '\\') {
                    i += 2
                    continue
                }
                if (line[i] === quote) quote = null
                code += line[i]
                i += 1
                continue
            }
            if (line.startsWith('//', i)) break
            if (line.startsWith('/*', i)) {
                inBlock = true
                i += 2
                continue
            }
            if (line[i] === '"' || line[i] === "'") quote = line[i]
            code += line[i]
            i += 1
        }
        parts.push(code.trim())
    }
    return parts
}

/// Every mention of a scanned enum, by name.
function mentions() {
    const pattern = new RegExp(`\\b(${SCANNED_ENUMS.join('|')})::([A-Za-z_]\\w*)`, 'g')
    const byName = new Map()
    for (const rel of sourceFiles()) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        const lines = text.split('\n')
        const codeLines = codePartOfFile(lines)
        for (let i = 0; i < lines.length; i++) {
            const code = codeLines[i]
            if (!code) continue
            for (const match of code.matchAll(pattern)) {
                // A name is a name in one enum: the runtime's `DimensionMismatch` is not the
                // semantic rule of the same spelling, and pooling the two would judge one row by
                // the other section's raises -- a `RuntimeDiag` in src/stdlib counted as the
                // semantic row's off-stage raise.
                const key = `${match[1]}::${match[2]}`
                const list = byName.get(key) ?? []
                list.push({ file: rel, line: i + 1, stage: stageOfFile(rel) })
                byName.set(key, list)
            }
        }
    }
    return byName
}

/// The registry's declarations, in file order. Seven columns are the declaration itself; the
/// eighth names the stage that owns the rule, and every row has one.
function readRegistry() {
    const file = path.join(ROOT, REGISTRY)
    const rows = []
    const problems = []
    const lines = fs.readFileSync(file, 'utf8').split('\n')
    const known = [...STAGES.map(([name]) => name), 'names', ...NOT_STAGES]
    for (let i = 0; i < lines.length; i++) {
        const raw = lines[i]
        if (!raw.trim() || raw.startsWith('#')) continue
        const fields = raw.split('\t')
        if (fields.length !== 7 && fields.length !== 8) {
            problems.push(`${REGISTRY}:${i + 1}: ${fields.length} column(s), expected 7 or 8`)
            continue
        }
        const stage = (fields[7] ?? '').trim()
        if (!stage) {
            problems.push(`${REGISTRY}:${i + 1}: no stage; every row says which stage owns it (${known.join(', ')})`)
            continue
        }
        if (!known.includes(stage)) {
            problems.push(`${REGISTRY}:${i + 1}: '${stage}' is not a stage (${known.join(', ')})`)
            continue
        }
        rows.push({ section: fields[0], name: fields[1], line: i + 1, stage })
    }
    return { rows, problems }
}

function main() {
    const { rows, problems } = readRegistry()
    const byName = mentions()
    // A row states a rule of one enum (`ENUM_OF_SECTION`): its sites are that enum's mentions of
    // the name, and only those. A section that names no enum here -- `internal` -- is not judged
    // by position, so it has no sites to collect.
    const sites = (row) => {
        const enumName = ENUM_OF_SECTION.get(row.section)
        return enumName ? (byName.get(`${enumName}::${row.name}`) ?? []) : []
    }

    // Whether one mention is off the rule its row states.
    const off = (row, site) => {
        if (row.stage === 'internal') return false
        if (row.stage === 'runtime') return FRONT_END.some((prefix) => site.file.startsWith(prefix))
        return site.stage !== row.stage
    }

    if (valueOf('--name')) {
        const name = valueOf('--name')
        const row = rows.find((r) => r.name === name)
        if (!row) {
            console.log(`${name}: not in the registry`)
            return 1
        }
        const list = sites(row)
        const bad = list.filter((site) => off(row, site))
        console.log(`${name}: stage ${row.stage}; ${list.length} site(s), ${bad.length} off`)
        for (const site of list) {
            console.log(`  ${off(row, site) ? 'OFF' : 'ok '} ${site.file}:${site.line}  (${site.stage ?? 'no stage'})`)
        }
        return bad.length ? 1 : 0
    }

    if (ARG.has('--derive')) {
        for (const row of rows) {
            const list = sites(row)
            const seen = [...new Set(list.map((s) => s.stage ?? 'none'))].sort()
            console.log(
                [row.name, row.section, row.stage, seen.join(',') || '-', list.map((s) => `${s.file}:${s.line}`).join(' ')].join('\t')
            )
        }
        return problems.length ? 1 : 0
    }

    const stageViolations = []
    const runtimeViolations = []
    const neverRaised = []
    const exempt = []
    for (const row of rows) {
        const list = sites(row)
        if (row.stage === 'internal') {
            exempt.push(row)
            continue
        }
        if (list.length === 0) {
            neverRaised.push(row)
            continue
        }
        const bad = list.filter((site) => off(row, site))
        if (bad.length) {
            const entry = { row, bad }
            if (row.stage === 'runtime') runtimeViolations.push(entry)
            else stageViolations.push(entry)
        }
    }

    const byStage = new Map()
    for (const { bad } of stageViolations) {
        for (const site of bad) {
            const key = site.stage ?? 'no stage'
            byStage.set(key, (byStage.get(key) ?? 0) + 1)
        }
    }
    const stageCount = stageViolations.reduce((sum, { bad }) => sum + bad.length, 0)

    const empties = rows.filter((row) => !row.stage).length
    console.log('diagnostic ownership: one stage owns a rule, and raises it there')
    console.log(`  registry: ${rows.length} diagnostic(s), every one with a stage (${empties} empty)`)
    if (empties || problems.length) for (const problem of problems.slice(0, 20)) console.log(`    ${problem}`)
    console.log(`  compile stages: ${stageViolations.length} name(s), ${stageCount} raise(s) off their stage`)
    for (const [stage, count] of [...byStage].sort((a, b) => b[1] - a[1])) console.log(`    ${stage}: ${count} raise(s)`)
    console.log(`  runtime: ${runtimeViolations.length} name(s), ${runtimeViolations.reduce((sum, { bad }) => sum + bad.length, 0)} mention(s) in a front-end directory`)
    console.log(`  internal: ${exempt.length} name(s), position not judged`)
    console.log(`  declared, never raised: ${neverRaised.length} name(s)`)

    const print = (entries, label) => {
        if (!entries.length) return
        console.log(`  ${label}:`)
        const shown = ARG.has('--full') ? entries : entries.slice(0, 20)
        for (const { row, bad } of shown) {
            const first = bad[0]
            console.log(`    ${row.name} | ${row.stage} | ${first.file}:${first.line}  (${bad.length} off)`)
        }
        if (!ARG.has('--full') && entries.length > shown.length) {
            console.log(`    ... ${entries.length - shown.length} more name(s); --full prints every one`)
        }
    }
    print(stageViolations, 'compile stages, by name (owner | first raise off)')
    print(runtimeViolations, 'runtime, by name (owner | first mention in the front end)')
    if (ARG.has('--full') && neverRaised.length) {
        for (const row of neverRaised) console.log(`    never raised: ${row.name} | ${row.stage}`)
    }

    // The count a daily reading records: every name raised off its owner and every registry row
    // that cannot say its owner. It is the last line, in the shape the guard readers parse.
    const findings = stageViolations.length + runtimeViolations.length + problems.length + empties
    const failed = ARG.has('--enforce') && findings > 0
    if (failed) {
        console.log(
            `[FAIL] ${stageViolations.length} name(s) off a compile stage, ` +
                `${runtimeViolations.length} runtime name(s) in the front end, ${problems.length} registry problem(s)`
        )
    }
    console.log(`guard-count: check-diagnostic-ownership ${findings}`)
    return failed ? 1 : 0
}

process.exit(main())