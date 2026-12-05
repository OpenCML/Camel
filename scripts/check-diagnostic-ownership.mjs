// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A diagnostic is raised by the stage that owns its rule, and by no other.
 *
 * The registry (src/kernel/diagnostics/registry.tsv) declares, for every diagnostic, the stage
 * whose rule it reports -- one of `parse`, `gct`, `gir`, `library`, or empty for the entries that
 * belong to no compile stage (the runtime's own section, and the compiler's internal state). This
 * script reads that column and checks it against the code: every `SemanticDiag::Name`,
 * `SyntaxDiag::Name` and `LexicalDiag::Name` written in a source file has to be written inside the
 * directory of its stage.
 *
 * The directory of each stage (the boundary this guard holds):
 *
 *   parse    src/parse/**                       the scanner, the parser and the AST builder
 *   gct      src/compile/src/gct/**             the construction tree builder (the retiring half)
 *   gir      src/compile/src/gir/**             the graph builder (the half the rewrite keeps)
 *   library  src/stdlib/**                      a library pass's own refusals
 *
 * A raise anywhere else -- src/kernel, src/compile/src/module_source.cpp (the loader between the
 * stages), src/bindings, src/tools -- is a violation: the rule has a home and this is it being
 * written somewhere else. The loader's two diagnostics (`ModuleNotFound`, `ModuleParseFailed`)
 * are the known example, and they are reported rather than excused.
 *
 * What this script is not: it does not count a name in the catalog itself. The registry, its
 * examples and the message tables generated from them
 * (src/kernel/diagnostics/, src/kernel/core/error/diagnostics/messages/) mention every name; they
 * declare it, they do not raise it. A name in a comment is a mention too: a line whose code part
 * is empty (starts with `//`, `*` or `/*`, or holds the name only after `//`) is skipped.
 *
 * Usage:
 *   node scripts/check-diagnostic-ownership.mjs            report; exit 0 (a reading)
 *   node scripts/check-diagnostic-ownership.mjs --enforce  exit 1 when a name is raised off its stage
 *   node scripts/check-diagnostic-ownership.mjs --full     every violating name, not the first 20
 *   node scripts/check-diagnostic-ownership.mjs --derive   name, stage, stages seen, sites (one line
 *                                                          per name) -- the form the registry column
 *                                                          is written from
 *   node scripts/check-diagnostic-ownership.mjs --name X   every site of one diagnostic
 */

import fs from 'fs'
import path from 'path'
import { fileURLToPath } from 'url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const REGISTRY = 'src/kernel/diagnostics/registry.tsv'

/// The stages, and the directory of each. The order is the reading order of a program's front end.
const STAGES = [
    ['parse', 'src/parse/'],
    ['gct', 'src/compile/src/gct/'],
    ['gir', 'src/compile/src/gir/'],
    ['library', 'src/stdlib/'],
]

/// The catalog itself: every name is declared here, so a name found here says nothing about who
/// raises it.
const NOT_A_RAISE = ['src/kernel/diagnostics/', 'src/kernel/core/error/diagnostics/messages/']

/// The enums a stage can own. `RuntimeDiag` and `InternalDiag` are left out on purpose: a runtime
/// fault and the compiler's own broken state belong to no compile stage.
const OWNED_ENUMS = ['SemanticDiag', 'SyntaxDiag', 'LexicalDiag']

const SOURCE_EXT = new Set(['.cpp', '.h', '.hpp', '.cc'])
const ARG = new Set(process.argv.slice(2))
const valueOf = (flag) => {
    const i = process.argv.indexOf(flag)
    return i < 0 ? null : process.argv[i + 1] ?? null
}

function stageOfFile(rel) {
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

/// The code part of a line: everything before a `//` comment, and nothing at all on a line that is
/// only a comment. The catalog's prose quotes diagnostics in comments often enough that a plain
/// text search would count them as raises.
function codePart(line) {
    const trimmed = line.trimStart()
    if (trimmed.startsWith('//') || trimmed.startsWith('*') || trimmed.startsWith('/*')) return ''
    const comment = line.indexOf('//')
    return comment < 0 ? line : line.slice(0, comment)
}

/// Every raise of an owned enum, by name.
function raises() {
    const pattern = new RegExp(`\\b(${OWNED_ENUMS.join('|')})::([A-Za-z_]\\w*)`, 'g')
    const byName = new Map()
    for (const rel of sourceFiles()) {
        const text = fs.readFileSync(path.join(ROOT, rel), 'utf8')
        const lines = text.split('\n')
        for (let i = 0; i < lines.length; i++) {
            const code = codePart(lines[i])
            if (!code) continue
            for (const match of code.matchAll(pattern)) {
                const name = match[2]
                const list = byName.get(name) ?? []
                list.push({ file: rel, line: i + 1, stage: stageOfFile(rel) })
                byName.set(name, list)
            }
        }
    }
    return byName
}

/// The registry's declarations, in file order. Seven columns are the declaration itself; the
/// eighth (when present) names the stage that owns the rule, and is empty for the runtime's own
/// section and the compiler's internal state.
function readRegistry() {
    const file = path.join(ROOT, REGISTRY)
    const rows = []
    const problems = []
    const lines = fs.readFileSync(file, 'utf8').split('\n')
    for (let i = 0; i < lines.length; i++) {
        const raw = lines[i]
        if (!raw.trim() || raw.startsWith('#')) continue
        const fields = raw.split('\t')
        if (fields.length !== 7 && fields.length !== 8) {
            problems.push(`${REGISTRY}:${i + 1}: ${fields.length} column(s), expected 7 or 8`)
            continue
        }
        const stage = (fields[7] ?? '').trim()
        if (stage && !STAGES.some(([name]) => name === stage)) {
            problems.push(
                `${REGISTRY}:${i + 1}: '${stage}' is not a stage (${STAGES.map(([n]) => n).join(', ')}), ` +
                    `and empty means no compile stage`
            )
            continue
        }
        rows.push({ section: fields[0], name: fields[1], line: i + 1, stage })
    }
    return { rows, problems }
}

function main() {
    const { rows, problems } = readRegistry()
    const byName = raises()
    const derived = (name) => byName.get(name) ?? []

    if (valueOf('--name')) {
        const name = valueOf('--name')
        const row = rows.find((r) => r.name === name)
        console.log(`${name}: ${row ? `stage ${row.stage || '(none)'}` : 'not in the registry'}`)
        for (const site of derived(name)) console.log(`  ${site.file}:${site.line}  (${site.stage ?? 'no stage'})`)
        return 0
    }

    if (ARG.has('--derive')) {
        for (const row of rows) {
            const sites = derived(row.name)
            const seen = [...new Set(sites.map((s) => s.stage ?? 'none'))].sort()
            console.log(
                [row.name, row.section, row.stage || '-', seen.join(',') || '-', sites.map((s) => `${s.file}:${s.line}`).join(' ')].join('\t')
            )
        }
        return problems.length ? 1 : 0
    }

    // A name the registry declares, grouped by what the code does with it.
    const unowned = []
    const neverRaised = []
    const violations = []
    for (const row of rows) {
        const sites = derived(row.name)
        if (!row.stage) {
            if (sites.length) unowned.push({ row, sites })
            continue
        }
        if (sites.length === 0) {
            neverRaised.push(row)
            continue
        }
        const off = sites.filter((site) => site.stage !== row.stage)
        if (off.length) violations.push({ row, sites, off })
    }

    const byStage = new Map(STAGES.map(([name]) => [name, 0]))
    for (const { off } of violations) for (const site of off) byStage.set(site.stage ?? 'no stage', (byStage.get(site.stage ?? 'no stage') ?? 0) + 1)
    const siteCount = violations.reduce((sum, { off }) => sum + off.length, 0)

    console.log('diagnostic ownership: one stage owns a rule, and raises it there')
    console.log(`  registry: ${rows.length} diagnostic(s), ${rows.filter((r) => r.stage).length} with a stage`)
    console.log(`  violations: ${violations.length} name(s), ${siteCount} raise(s) off their stage`)
    for (const [stage, count] of byStage) if (count) console.log(`    ${stage}: ${count} raise(s)`)
    console.log(`  raised, no stage (the registry leaves them empty): ${unowned.length} name(s)`)
    console.log(`  declared, never raised: ${neverRaised.length} name(s)`)
    if (problems.length) {
        console.log(`  registry problems: ${problems.length}`)
        for (const problem of problems.slice(0, 20)) console.log(`    ${problem}`)
    }

    if (violations.length) {
        console.log('  by name (owner | first raise off the stage):')
        const shown = ARG.has('--full') ? violations : violations.slice(0, 20)
        for (const { row, off } of shown) {
            const first = off[0]
            console.log(`    ${row.name} | ${row.stage} | ${first.file}:${first.line}  (${off.length} raise(s) off)`)
        }
        if (!ARG.has('--full') && violations.length > shown.length) {
            console.log(`    ... ${violations.length - shown.length} more name(s); --full prints every one`)
        }
    }
    if (ARG.has('--full') && neverRaised.length) {
        for (const row of neverRaised) console.log(`    never raised: ${row.name} | ${row.stage}`)
    }

    if (ARG.has('--enforce') && (violations.length || problems.length)) {
        console.log(`[FAIL] ${violations.length} name(s) raised off their stage, ${problems.length} registry problem(s)`)
        return 1
    }
    return 0
}

process.exit(main())