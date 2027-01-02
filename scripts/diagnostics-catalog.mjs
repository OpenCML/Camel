// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The diagnostics registry, and the code tables it generates.
//
//   src/kernel/diagnostics/registry.tsv      the one place a diagnostic is declared: its section, name,
//                                 severity, message and help text, the number it was published
//                                 with (empty until `--write` numbers it), and the stage whose
//                                 rule it reports (parse, gct, gir, library, runtime, internal)
//   include/.../messages/*.h      the enums the compiler uses, generated
//   src/.../messages/*.cpp        the message tables, generated
//   docs/diagnostics.md           the reference, generated
//   src/kernel/diagnostics/examples.tsv      the example each diagnostic shows, pinned once (--pin-examples)
//
//   node scripts/diagnostics-catalog.mjs --check       registry valid, emitted files agree
//   node scripts/diagnostics-catalog.mjs --write       assign numbers, emit headers, tables, docs
//   node scripts/diagnostics-catalog.mjs --generate    assign numbers, emit headers and tables
//   node scripts/diagnostics-catalog.mjs --verify-doc  docs/diagnostics.md is what --write produces
//   node scripts/diagnostics-catalog.mjs --coverage    list the codes no test mentions (report only)
//   node scripts/diagnostics-catalog.mjs --coverage-check  fail if any code is mentioned by no test
//   node scripts/diagnostics-catalog.mjs --name-coverage   the semantic codes no case asserts by name
//   node scripts/diagnostics-catalog.mjs --name-coverage-check  fail if that set grew past the record
//   node scripts/diagnostics-catalog.mjs --no-producer   the semantic codes no code constructs
//   node scripts/diagnostics-catalog.mjs --no-producer-check  fail if any registered code is one
//   node scripts/diagnostics-catalog.mjs --pin-examples   fill in the example pins of new diagnostics
//   node scripts/diagnostics-catalog.mjs --text-coverage   the codes whose message a case reads
//   node scripts/diagnostics-catalog.mjs --text-coverage-check  fail if a section falls below its floor
//   --root DIR                                        read and write under DIR (the proof cases)
//
// The five counts answer five different questions and none of them replaces another. A code can be
// named by a case and still print a sentence nobody has read, which is what --text-coverage asks
// about; and a sentence that is right in the registry can be filled with the wrong arguments at the
// call site, which only the cases that run the program and compare its output can catch. "The words
// are in the registry" is not "the words the user sees", and "a needle quotes the sentence" is not
// "the sentence is composed right".
//
// --check runs in three places, so a hand-edited number cannot reach a build or a test run: the
// build, twice -- `npm run build` checks before CMake configures (scripts/common.js), and
// CMakeLists.txt makes it a dependency of libcamel_objects, before anything compiles against the
// enums -- and the compile.diag_catalog plan, which also runs the failure-path proof. The build
// checks and never writes: these emitted files are tracked and compiled, so a build that regenerated
// them would compile tables that are not in the commit, and "the tree I tested is the commit" would
// be false for exactly the files the diagnostics are compiled from. (It was: `semantic.cpp` was
// regenerated at the top of a build, and the run was green while --check on the same commit was red.)
// --write is what a person runs when a declaration is added or a message changes: it fills in the
// number of a declaration that has none and emits the headers, the tables and the reference page.
// --generate is the same without the page; both refuse every defect named above before writing
// anything, and the emitted diff is committed like any other change.
//
// A declaration is one line: section, name, number, severity, message, help. The number of an
// existing diagnostic is its published value and never moves. A declaration with no number gets
// the first free value after the last number of its section and severity (errors `0x000000` and
// up, warnings `0x100000` and up), in the order the lines are written; `--write` then writes that
// number into the line, so it is published from then on.
//
// What this refuses, and never repairs:
//   - one value twice in a section;
//   - a value outside its section's range for its severity;
//   - a name twice (one C++ enumerator per diagnostic name, and -W names are bare);
//   - an emitted file that differs from what the registry produces.
// A generator that renumbers to get past a collision is worse than the collision; none of the
// paths above writes anything.

import fs from 'fs'
import path from 'path'
import { fileURLToPath } from 'url'
// The runner's own reading of a plan file: which tests it holds, what `[defaults]` gives them, and
// which of them it marks `known_fail`. The examples below are taken from that reading, so the
// reference page and the suite cannot disagree about what a test is.
// The plan reader is loaded below, only by the modes that read the test plans: the build runs
// `--check`, which reads none, and runs it in trees that carry no tests.
let expandArgs
let loadPlanTests
import { scopeFor } from './lib/plan-scope.mjs'
import { scanDirs, ENGINE_PARTS } from './lib/source-roots.mjs'

const DEFAULT_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const REGISTRY_REL = 'src/kernel/diagnostics/registry.tsv'
const DOC_REL = 'docs/diagnostics.md'
const EXAMPLES_REL = 'src/kernel/diagnostics/examples.tsv'

// The eighth column of the registry: the stage whose rule the diagnostic reports. It is the
// ownership reading `scripts/check-diagnostic-ownership.mjs` holds the code to, not something this
// script prints: the generated tables do not depend on it. Every row has one -- an empty cell
// would read as "not decided yet" rather than as a stage -- and the two sections that are not
// compile stages name themselves: `runtime` for the run's own faults and `internal` for the
// compiler's broken state. `names` is the shared name rule (`src/compile/src/name_layers.h`): the
// one list of rows a written name is looked for in, and the one report of a name those rows
// cannot tell apart, read by both builders and owned by neither.
const OWNER_STAGES = new Set([
    'parse',
    'gct',
    'typecheck',
    'gir',
    'library',
    'names',
    'runtime',
    'internal',
])

// The number of semantic codes with no case that asserts them by name, which `--name-coverage-check`
// refuses to see grow. It counts what is *not* done, so it is the one number here expected to fall,
// and it fell twice, recorded apart so neither hides in the other:
//   23 -> 22  `load.module_not_found` pinned `ModuleNotFound`.
//   22 -> 14  `calling_incomplete` pinned `CallingIncompleteFunction`, and the counter learned the
//             `verify_script` form (`diagnostics[0].name === 'SemanticDiag::X'`, `.code === '0x...'`),
//             which these seven had been pinned by all along: StatementAfterReturn,
//             UnusedFallibleValue, UnusedAssignedValue, IgnoredSideEffect, NeverArgumentCall,
//             FailNotExecuted, StatementAfterFail.
//   14 -> 6   `null_test_never_null` pinned `NullTestNeverNull`; the counter learned the rendered form
//             a `-E short` run prints (`name=SemanticDiag::X, code=0x...`, which six had been pinned
//             by: ModuleParseFailed, ImportedModuleHasErrors, ComprehensionSourceRefused,
//             ExitInUnusedBranch, DimensionNameUsedOnce, FunctionTypeArgumentNotInferred); and the one
//             code no path raises, `FeatureNotSupported`, left the target as unraisable instead of
//             holding a place no case can take.
//    6 -> 5   `generics.type_variable_unused` pinned `TypeVariableUnused` (`FeatureNotSupported` had
//             already left the target by being deleted, not by being counted differently: nothing
//             raised it, so the registry no longer declares it).
//    5 -> 4   a section-qualified name inside an `expect_*_contains` needle is a pin -- the needle
//             requires the emitted name in the output -- so `TagHasNoReader` (`tags.plan.toml`, beside
//             the message it prints) had been pinned all along.
//    4 -> 3   `NodeOfNotAParameter` was pinned by a bare name in a needle; its test now asserts
//             `expect_diagnostic_name` too, which is the first-class form and makes the pin readable
//             rather than incidental. No case was written for it: one existed.
//    3 -> 1   a test can be a script: `test/cases/trans/cml_contract.py` runs the std::cml refusals
//             and asserts the name each one reports, so `CmlUnsupportedConstruct` and
//             `CmlBigConstant` were pinned in a file no count had read. Only a script under `test/`
//             counts as a case -- this file is one too (`diag_catalog` runs it), and reading it let
//             its own comments pin a name that nothing asserted.
//    1 -> 0   the name on its own in a needle: `WithPackNeedsNativeDeclaration` is required by
//             `prelude_signatures.plan.toml` without the section in front of it, and that test now
//             also asserts `expect_diagnostic_name` and the sentence it prints.
// A case added for a code lowers it in that commit; a correction lowers it in the commit that
// teaches the counter the form, and names what it found.
// The same ratchet for producers: the number of codes in each section that no code
// constructs. Measured on this tree: internal 0 of 1, lexical 0 of 5, syntax 0 of 19,
// semantic 0 of 238, runtime 1 of 43 (`FileSystemError`, which is in the message table and in the
// isolation predicate and nowhere else).
const NO_PRODUCER_RECORDED = new Map([
    ['semantic', 0],
    ['internal', 0],
    ['lexical', 0],
    ['syntax', 0],
    ['runtime', 0],
])

// Named exceptions: a code no case can reach positively, with the reason. Not a silent skip -- an
// exception is a decision that is written down, and every count that uses it says how many there are.
// A code here is outside the denominator of both the name count and the text count: it cannot be
// pinned by a case, and it cannot have its message read, for the same reason.
const NO_POSITIVE_CASE = new Map([
    [
        'SemanticDiag::OperatorShapeConflict',
        'a shape is stated only from C++ (`Registry::stateShape`, called from the kernel\'s own'
            + ' registrations in src/kernel/builtin/executors/builtin.cpp and from a module\'s'
            + ' load), so no program can state one and no case can raise the refusal; the load that'
            + ' does raises it, and the test that reads the registry\'s side of it is'
            + ' `test::oper_shape`, which catches the exception rather than a diagnostic',
    ],
    [
        'InternalDiag::UnknownInternalError',
        'the compiler reports it when it reaches a state it has no code for; the tests that name it'
            + ' assert its absence (expect_output_not_contains), and making it happen would mean'
            + ' writing a defect into the compiler',
    ],
])
const NAME_COVERAGE_RECORDED = new Map([
    ['semantic', 0],
    ['internal', 0],
    ['lexical', 0],
    ['syntax', 0],
    ['runtime', 0],
])

// The sections, in the order the headers are included. `id` is also the stem of the two
// generated files; the type byte of the printed code is read from DiagType in base.h, under the
// name of the enum.
const SECTIONS = [
    { id: 'internal', enumName: 'InternalDiag', title: 'Internal' },
    { id: 'lexical', enumName: 'LexicalDiag', title: 'Lexical' },
    { id: 'syntax', enumName: 'SyntaxDiag', title: 'Syntax' },
    { id: 'semantic', enumName: 'SemanticDiag', title: 'Semantic' },
    { id: 'runtime', enumName: 'RuntimeDiag', title: 'Run time and passes' },
]
const SECTION_BY_ID = new Map(SECTIONS.map((s) => [s.id, s]))

/** DiagType::<EnumName> -> the type byte of the printed code. */
function readDiagTypes(root) {
    const file = path.join(root, 'src/kernel/include/camel/core/error/diagnostics/base.h')
    if (!fs.existsSync(file)) return null
    const text = fs
        .readFileSync(file, 'utf8')
        .replace(/\/\*[\s\S]*?\*\//g, '')
        .replace(/\/\/[^\n]*/g, '')
    const body = text.match(/enum class DiagType\s*:\s*uint8_t\s*\{([\s\S]*?)\}/)
    if (!body) return null
    const types = {}
    for (const m of body[1].matchAll(/(\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)/g)) {
        types[m[1]] = Number(m[2])
    }
    return types
}

// The range of a section is the range of its severity band: the low 20 bits are the number, and
// the severity nibble sits just above them. `0x000000`..`0x0FFFFF` is an error, `0x100000`..
// `0x1FFFFF` a warning; the section adds the type byte.
const SEVERITIES = {
    error: { id: 'error', label: 'Error', min: 0x000000, max: 0x0fffff },
    warn: { id: 'warn', label: 'Warn', min: 0x100000, max: 0x1fffff },
}

// The seventh column: what the declaration says about a machine-applicable edit. `edit` means the
// report attaches at least one where the text to write is known (DiagFix, and `data.fixes` of the
// JSON output); `none: <cause>` means it attaches none, and the cause is why. A new declaration
// has to say which, so "every diagnostic carries an edit or the reason it has none" is a property
// of the registry and not a habit.
//
// The cause is one word of a closed vocabulary, so `--check` can refuse anything else; a
// declaration may add a sentence of its own after it.
const FIX_CAUSES = {
    runtime: 'the report is raised while the program runs, so there is no source text to rewrite',
    choice: 'the repair is a decision only the writer can make (which name, which type, which value)',
    context: 'the repair is known but is not one text: it needs a second place, another file, or a restructuring',
    internal: 'the report is about the compiler itself, and there is nothing in the program to change',
}

function hex6(value) {
    return '0x' + value.toString(16).toUpperCase().padStart(6, '0')
}

function hex8(value) {
    return '0x' + value.toString(16).toUpperCase().padStart(8, '0')
}

/**
 * The brace rules of `substitute` in src/kernel/core/error/diagnostics/format.cpp, checked here so that
 * a pattern which would throw while a report is rendered is refused at the registry instead. A
 * message and a help are both put through it: `{}` and `{N}` are fields, `{{` and `}}` are
 * literal braces, a field carries no format specifier, and one pattern does not mix the two ways
 * of indexing. A program that meets a broken pattern would be told about an internal error, and
 * the position it should carry is lost, so the registry is the place to catch it.
 */
function substitutionProblem(pattern) {
    let automatic = false
    let explicit = false
    let i = 0
    while (i < pattern.length) {
        const current = pattern[i]
        if (current === '}') {
            if (pattern[i + 1] === '}') {
                i += 2
                continue
            }
            return "has an unmatched '}'"
        }
        if (current !== '{') {
            i += 1
            continue
        }
        if (pattern[i + 1] === '{') {
            i += 2
            continue
        }
        let cursor = i + 1
        while (cursor < pattern.length && pattern[cursor] >= '0' && pattern[cursor] <= '9') cursor += 1
        const digits = pattern.slice(i + 1, cursor)
        if (cursor >= pattern.length) return "has an unmatched '{'"
        if (pattern[cursor] === ':') return 'has a format specifier, which a diagnostic message carries none of'
        if (pattern[cursor] !== '}') {
            return `has a malformed field beginning '${pattern.slice(i, cursor + 1)}'`
        }
        if (digits) explicit = true
        else automatic = true
        if (explicit && automatic) return 'mixes {} and {N} fields'
        i = cursor + 1
    }
    return null
}

function fail(lines) {
    console.log(`diagnostics registry: ${lines.length} problem(s)`)
    for (const line of lines) console.log(`  - ${line}`)
    process.exit(1)
}

function stripLineBreaks(text) {
    return text.replace(/\r/g, '')
}

// ---- registry ---------------------------------------------------------------------------------

/**
 * Reads src/kernel/diagnostics/registry.tsv. Returns the declarations in file order, the layout comments
 * grouped by the band of the declaration that follows them, the raw lines (so `--write` can fill
 * in numbers without touching anything else) and every defect found.
 */
function readRegistry(root) {
    const file = path.join(root, REGISTRY_REL)
    if (!fs.existsSync(file)) {
        return { problems: [`${REGISTRY_REL} does not exist`], records: [], lines: [] }
    }
    const text = stripLineBreaks(fs.readFileSync(file, 'utf8'))
    const lines = text.split('\n')
    const records = []
    const layout = new Map()
    const problems = []
    const namesInSection = new Map()
    const valuesInSection = new Map()
    const warningNames = new Map()
    const namesAnywhere = new Map()
    let pending = []
    let lastBand = null
    for (let i = 0; i < lines.length; i++) {
        const raw = lines[i]
        const where = `${REGISTRY_REL}:${i + 1}`
        if (!raw.trim()) continue
        if (raw.startsWith('#')) {
            pending.push(raw.slice(1))
            continue
        }
        const fields = raw.split('\t')
        if (fields.length !== 7 && fields.length !== 8) {
            problems.push(
                `${where}: expected section, name, number, severity, message, help, fix and (optional) ` +
                    `stage separated by tabs (${fields.length} field(s))`
            )
            continue
        }
        const [sectionId, name, codeText, severityId, message] = fields
        const suggestion = fields[5]
        const fix = fields[6]
        const ownerStage = (fields[7] ?? '').trim()
        if (!OWNER_STAGES.has(ownerStage)) {
            problems.push(
                `${where}: ${ownerStage ? `'${ownerStage}' is not` : 'no'} stage is declared; every row says ` +
                    `which stage owns its rule (${[...OWNER_STAGES].join(', ')})`
            )
            continue
        }
        const section = SECTION_BY_ID.get(sectionId)
        const severity = SEVERITIES[severityId]
        if (!section) {
            problems.push(`${where}: '${sectionId}' is not a section (${[...SECTION_BY_ID.keys()].join(', ')})`)
            continue
        }
        if (!severity) {
            problems.push(`${where}: '${severityId}' is not a severity (error, warn)`)
            continue
        }
        if (!/^[A-Za-z_]\w*$/.test(name)) {
            problems.push(`${where}: '${name}' is not a C++ enumerator name`)
            continue
        }
        let code = null
        if (codeText !== '') {
            if (!/^0x[0-9A-F]{6}$/.test(codeText)) {
                problems.push(`${where}: '${codeText}' is not a number of six uppercase hex digits (0x1A2B3C)`)
                continue
            }
            code = Number(codeText)
            if (code < severity.min || code > severity.max) {
                problems.push(
                    `${sectionId}:${name} = ${hex6(code)} is outside the ${severityId} range ` +
                        `${hex6(severity.min)}..${hex6(severity.max)} of section ${sectionId}`
                )
            }
        }
        if (!message) problems.push(`${where}: ${sectionId}:${name} has an empty message`)
        // A brace that is not a field is a defect here, not when a program is told about its
        // error: see substitutionProblem.
        for (const [what, pattern] of [
            ['message', message],
            ['help', suggestion],
        ]) {
            const problem = substitutionProblem(pattern)
            if (problem) {
                problems.push(
                    `${where}: ${sectionId}:${name} ${what} ${problem}; write '{0}' or '{1}' for a ` +
                        `field and '{{' or '}}' for a literal brace`
                )
            }
        }
        // What the declaration says about an edit. `edit` promises that a report of this code
        // attaches one where the text is known, and a promise the reader is told in words to
        // carry out needs the words: an edit without help says nothing to a person.
        if (fix === 'edit') {
            if (!suggestion.trim()) {
                problems.push(
                    `${where}: ${sectionId}:${name} declares 'edit' and has no help; a report that ` +
                        `hands a tool the text to write says what it does to the reader too`
                )
            }
        } else if (fix.startsWith('none:')) {
            const parts = fix
                .slice('none:'.length)
                .split(':')
                .map((part) => part.trim())
            const cause = parts[0]
            if (!(cause in FIX_CAUSES)) {
                problems.push(
                    `${where}: '${cause}' is not a reason for having no edit ` +
                        `(${Object.keys(FIX_CAUSES).join(', ')})`
                )
            }
        } else {
            problems.push(
                `${where}: ${sectionId}:${name} says '${fix}' about an edit; write 'edit' or ` +
                    `'none: <cause>' (${Object.keys(FIX_CAUSES).join(', ')}), so that a new ` +
                    `diagnostic always says whether it carries an edit and why not when it does not`
            )
        }
        const key = `${sectionId}:${name}`
        if (namesInSection.has(key)) {
            problems.push(
                `${sectionId}: the name '${name}' is already declared (${REGISTRY_REL}:${namesInSection.get(key)})`
            )
        } else {
            namesInSection.set(key, i + 1)
        }
        // A name may be declared by more than one section. The name is the concept -- the shape a
        // value was stated to have does not meet the one it arrived with -- and the section is the
        // moment the compiler can say it: while the types are known, or only when the values run.
        // Requiring one name per registry made the second section spell the same concept differently,
        // which is two names for one thing.
        namesAnywhere.set(name, { section: sectionId, line: i + 1 })
        if (code !== null) {
            const vkey = `${sectionId}:${code}`
            if (valuesInSection.has(vkey)) {
                const other = valuesInSection.get(vkey)
                problems.push(
                    `${sectionId}: ${other.name} and ${name} have the same value ${hex6(code)}; ` +
                        `give the new declaration no number and let --write assign the next free one`
                )
            } else {
                valuesInSection.set(vkey, { name, line: i + 1 })
            }
        }
        if (severityId === 'warn') {
            const wkey = name.toLowerCase()
            if (warningNames.has(wkey) && warningNames.get(wkey) !== sectionId) {
                problems.push(
                    `the warning name '${name}' exists in ${warningNames.get(wkey)} and ${sectionId}; ` +
                        `-W options name warnings without the section`
                )
            }
            warningNames.set(wkey, sectionId)
        }
        const record = { section, severity, name, code, message, suggestion, fix, line: i + 1, index: i }
        records.push(record)
        const band = `${section.id}/${severity.id}`
        if (!layout.has(band)) layout.set(band, [])
        for (const comment of pending) layout.get(band).push({ kind: 'comment', text: comment })
        pending = []
        layout.get(band).push({ kind: 'entry', record })
        lastBand = band
    }
    if (pending.length) {
        if (!lastBand) {
            problems.push(`${REGISTRY_REL}: comments but no declaration`)
        } else {
            for (const comment of pending) layout.get(lastBand).push({ kind: 'comment', text: comment })
        }
    }
    return { problems, records, lines, layout }
}

/** Fills the number of every declaration that has none, at the end of its band. */
function assignNumbers(records) {
    const problems = []
    const next = new Map()
    for (const section of SECTIONS) {
        for (const severity of Object.values(SEVERITIES)) {
            const band = `${section.id}/${severity.id}`
            const codes = records.filter((r) => r.section === section && r.severity === severity && r.code !== null)
            next.set(band, codes.length ? Math.max(...codes.map((r) => r.code)) + 1 : severity.min)
        }
    }
    for (const record of records) {
        if (record.code !== null) continue
        const band = `${record.section.id}/${record.severity.id}`
        const value = next.get(band)
        if (value > record.severity.max) {
            problems.push(
                `${record.section.id}: section ${record.section.id}/${record.severity.id} has no free ` +
                    `number at or below ${hex6(record.severity.max)}`
            )
            continue
        }
        record.code = value
        record.assigned = true
        next.set(band, value + 1)
    }
    return problems
}

// ---- emitted files ----------------------------------------------------------------------------

// The note is wrapped where it is written, not left to a formatter: the registry's path is long
// enough since the move that one line no longer fits the width the tree is formatted at, and a
// formatter that rewrapped it would make every generated file differ from what this script emits --
// which `--check` reads as ten problems.
const HEADER_NOTE = [
    '// Generated by scripts/diagnostics-catalog.mjs from',
    '// src/kernel/diagnostics/registry.tsv. Do not edit: change the registry and run the script with',
    '// --write.',
]

function layoutFor(layout, section, severity) {
    return layout.get(`${section.id}/${severity.id}`) || []
}

function emitEnumBody(layout, section) {
    const out = []
    for (const severity of [SEVERITIES.error, SEVERITIES.warn]) {
        const items = layoutFor(layout, section, severity)
        let run = []
        const flush = () => {
            if (run.length === 0) return
            const width = Math.max(...run.map((r) => r.name.length))
            for (const r of run) out.push(`    ${r.name.padEnd(width)} = ${hex6(r.code)},`)
            run = []
        }
        for (const item of items) {
            if (item.kind === 'comment') {
                flush()
                out.push(item.text === '' ? '' : `    //${item.text}`)
            } else {
                run.push(item.record)
            }
        }
        flush()
    }
    return out
}

function emitHeader(layout, section) {
    return [
        '// Copyright (c) the OpenCML Organization',
        '// SPDX-License-Identifier: MIT',
        '',
        ...HEADER_NOTE,
        '',
        '// clang-format off',
        '',
        '#pragma once',
        '',
        '#include <cstdint>',
        '#include <unordered_map>',
        '',
        '#include "../base.h"',
        '',
        'namespace camel::core::error {',
        '',
        `enum class ${section.enumName} : uint32_t {`,
        ...emitEnumBody(layout, section),
        '};',
        '',
        `constexpr DiagType diagTypeOf(${section.enumName}) { return DiagType::${section.enumName}; }`,
        '',
        `const std::unordered_map<${section.enumName}, DiagInfo> &get${section.id[0].toUpperCase()}${section.id.slice(1)}DiagInfoMap();`,
        '',
        '} // namespace camel::core::error',
        '',
    ].join('\n')
}

function cppString(text) {
    return text
        .replaceAll('\\', '\\\\')
        .replaceAll('"', '\\"')
        .replaceAll('\n', '\\n')
        .replaceAll('\t', '\\t')
        .replaceAll('\r', '\\r')
        // A trigraph needs two `?` in a row; the compiler warns about `??'` and its siblings even
        // though C++17 ignores them, and a one-line literal puts them next to each other. Escape
        // the second `?` of such a pair: `?\?'` is the same string and no trigraph.
        .replace(/\?\?([=/'()!<>-])/g, '?\\?$1')
}

function emitTable(layout, section) {
    const out = [
        '// Copyright (c) the OpenCML Organization',
        '// SPDX-License-Identifier: MIT',
        '',
        ...HEADER_NOTE,
        '',
        '// clang-format off',
        '',
        `#include "camel/core/error/diagnostics/messages/${section.id}.h"`,
        '',
        'namespace camel::core::error {',
        '',
        `const std::unordered_map<${section.enumName}, DiagInfo> &get${section.id[0].toUpperCase()}${section.id.slice(1)}DiagInfoMap() {`,
        `    static const std::unordered_map<${section.enumName}, DiagInfo> infoMap = {`,
    ]
    for (const severity of [SEVERITIES.error, SEVERITIES.warn]) {
        for (const item of layoutFor(layout, section, severity)) {
            if (item.kind !== 'entry') continue
            const r = item.record
            out.push('        {')
            out.push(`            ${section.enumName}::${r.name},`)
            out.push('            {')
            out.push(`                ${JSON.stringify(r.name)},`)
            out.push(`                "${cppString(r.message)}",`)
            out.push(`                "${cppString(r.suggestion)}",`)
            out.push('            },')
            out.push('        },')
        }
    }
    out.push('    };')
    out.push('    return infoMap;')
    out.push('}')
    out.push('')
    out.push('} // namespace camel::core::error')
    out.push('')
    return out.join('\n')
}

function headerRel(section) {
    return `src/kernel/include/camel/core/error/diagnostics/messages/${section.id}.h`
}

function tableRel(section) {
    return `src/kernel/core/error/diagnostics/messages/${section.id}.cpp`
}

// ---- document ---------------------------------------------------------------------------------

function fence(text, lang = '') {
    const ticks = text.includes('```') ? '````' : '```'
    return `${ticks}${lang}\n${text}\n${ticks}`
}

function walk(dir, predicate, out = []) {
    if (!fs.existsSync(dir)) return out
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, predicate, out)
        else if (predicate(full)) out.push(full)
    }
    return out
}

const CORPORA_REL = path.join('test', 'tools', 'corpora.txt')

// The corpus directories the coverage reading walks, read from the one list that names them. A
// walk of a directory that is not there returns nothing, and nothing reads exactly like "no
// diagnostic is mentioned anywhere": the run would print a smaller number and call it a reading.
// So a directory in the list that is not there stops the run and is named.
function readCorpora(root) {
    const file = path.join(root, CORPORA_REL)
    if (!fs.existsSync(file)) {
        console.log(`diagnostics catalog: ${CORPORA_REL} does not exist`)
        console.log('  - the corpus directories are read from that file; without it there is no corpus to read')
        process.exit(1)
    }
    const dirs = []
    const missing = []
    for (const raw of stripLineBreaks(fs.readFileSync(file, 'utf8')).split('\n')) {
        const line = raw.trim()
        if (!line || line.startsWith('#')) continue
        const dir = path.resolve(root, line)
        if (fs.existsSync(dir) && fs.statSync(dir).isDirectory()) dirs.push(dir)
        else missing.push(line)
    }
    if (dirs.length === 0) {
        console.log(`diagnostics catalog: ${CORPORA_REL} names no directory`)
        process.exit(1)
    }
    if (missing.length) {
        console.log(
            `diagnostics catalog: ${CORPORA_REL} names ` +
                (missing.length === 1 ? 'a directory that is' : `${missing.length} directories that are`) +
                ' not there'
        )
        for (const dir of missing) console.log(`  - ${dir}`)
        process.exit(1)
    }
    return dirs
}

// What a case *asserts* about a diagnostic does not all live in the plan entry that runs it. Four
// more places hold it, and each is read here through the file the case names:
//
//   - a snapshot's golden file, named by `golden = "..."` and compared byte for byte
//     (`snapshot_compare = "text_exact"`), so a rendered name in it is required of the run;
//   - the cpp harness's expected output (`test/tools/cppexec/expect.txt`), against which every
//     program the harness runs is compared;
//   - a case script under `test/cases` -- `.mjs`, `.js` or `.py` -- whose assertions are
//     `assert name in output` or `stderr.includes(name)`: the text it reads is the report;
//   - a plan's `expect_output_contains` / `expect_stderr_contains` / `expect_stdout_contains`
//     needles and the strings a `verify_script` reads, both of which pass only when the run
//     produced the words.
//
// What stays out is the prose: a `desc`, a comment, and an `expect_..._not_contains` list, whose
// name must be *absent* and is therefore the opposite of an assertion.
function stripAbsenceLists(text) {
    const marker = /expect_[a-z_]*not_contains\s*=\s*\[/g
    let out = ''
    let last = 0
    for (let match = marker.exec(text); match; match = marker.exec(text)) {
        out += text.slice(last, match.index)
        let depth = 1
        let index = marker.lastIndex
        let quote = null
        for (; index < text.length; index++) {
            const char = text[index]
            if (quote) {
                if (char === '\\') index++
                else if (char === quote) quote = null
                continue
            }
            if (char === '"' || char === "'") quote = char
            else if (char === '[') depth++
            else if (char === ']') {
                depth--
                if (depth === 0) {
                    index++
                    break
                }
            }
        }
        last = index
        marker.lastIndex = index
    }
    return out + text.slice(last)
}

// The text of a file with the parts that only talk *about* a diagnostic taken out. A plan's `desc`
// is prose about the case, not something the case does; a comment is the same. An absence list goes
// too (see `stripAbsenceLists`).
function assertionText(text, file) {
    if (file.endsWith('.toml')) {
        return stripAbsenceLists(
            text
                .replace(/^\s*#.*$/gm, '')
                .replace(/desc\s*=\s*"""[\s\S]*?"""/g, '')
                .replace(/^\s*desc\s*=.*$/gm, '')
        )
    }
    if (/\.(mjs|js)$/.test(file)) {
        return text.replace(/\/\*[\s\S]*?\*\//g, '').replace(/^\s*\/\/.*$/gm, '')
    }
    if (file.endsWith('.py')) {
        return text.replace(/"""[\s\S]*?"""/g, '').replace(/^\s*#.*$/gm, '')
    }
    return text
}

// A section-qualified name and a number, read as whole words so a longer identifier or number that
// happens to contain them is not read as a mention. Both are normalised the way the registry spells
// them, so `code=0x30001F6` and `code=0x030001F6` are the same number.
function mentionsIn(text, out) {
    for (const match of text.matchAll(/\b(Internal|Lexical|Syntax|Semantic|Runtime)Diag::([A-Za-z_]\w*)/g)) {
        out.add(`${match[1]}Diag::${match[2]}`)
    }
    // The number a report prints: `code=0x030001F6` in a needle, `expect_diagnostic_code = "0x…"`
    // in a plan entry, `.code === '0x…'` in a `verify_script`. Normalised so the spelling of the
    // leading zeros does not decide whether two texts name the same code. No word boundary before
    // `code`: `expect_diagnostic_code` ends in `code` and `_` is a word character, so `\bcode` would
    // not see it.
    // `code=0x…`, `.code === '0x…'`, and the same field inside a JSON needle, where the quotes are
    // escaped in the TOML string: `"code":"0x00000002"` is written `\"code\":\"0x00000002\"` there.
    for (const match of text.matchAll(/(?:expect_diagnostic_code|\b\.?code)["\\']*\s*(?:={1,3}|:)\s*["\\']*(0[xX][0-9A-Fa-f]{1,8})/g)) {
        const value = Number(match[1])
        // Lower case, the spelling `asserted` has always held numbers in.
        if (Number.isFinite(value)) out.add(hex8(value).toLowerCase())
    }
    return out
}

// A plan's golden files are named relative to the plan, and only the ones an entry names are read:
// a snapshot no entry compares is a file of an old revision, not an assertion.
function goldenFiles(plans) {
    const files = []
    for (const plan of plans) {
        const text = fs.readFileSync(plan, 'utf8')
        for (const match of text.matchAll(/^\s*golden\s*=\s*["']([^"']+)["']/gm)) {
            const file = path.resolve(path.dirname(plan), match[1])
            if (fs.existsSync(file)) files.push(file)
        }
    }
    return files
}

function caseScripts(root) {
    return walk(path.join(root, 'test', 'cases'), (file) => /\.(mjs|js|py)$/.test(file))
}

// The expected output of the cpp harness: it is the assertion of every program that harness runs,
// and it is a file of `test/tools`, which the corpus list does not name because the corpus is the
// programs, not the table they are compared against.
function expectationFiles(root) {
    return [path.join(root, 'test', 'tools', 'cppexec', 'expect.txt')].filter((file) => fs.existsSync(file))
}

// The kinds an error value can carry. The bridge renders a fault with an empty `d.name` as
// `RuntimeDiag::<kind>` (`src/stdlib/std/cpp/standalone_bridge.cpp`), so a test that asserts that
// rendering names a *kind*, not a registered code -- the registry declares the codes a report can
// carry, and a kind is data the program chose. A kind is read from the stdlib that makes it: the
// literal `makeError` is given, and the name a `kindOf`-style helper returns.
function errorValueKinds(root) {
    const kinds = new Set()
    for (const file of walk(path.join(root, 'src', 'stdlib'), (f) => /\.(cpp|h|hpp|cc)$/.test(f))) {
        const text = fs.readFileSync(file, 'utf8')
        for (const match of text.matchAll(/\bmakeError\s*\(\s*"([A-Za-z_]\w*)"/g)) kinds.add(match[1])
        if (/\bkind(?:Of|Name)\s*\(/.test(text)) {
            for (const match of text.matchAll(/\breturn\s+"([A-Za-z_]\w*)";/g)) kinds.add(match[1])
        }
    }
    return kinds
}

// The kinds the standard library's own `fail('Kind', message)` calls raise. A fail kind is not an
// error value's kind: the error value is data, while a fail kind is the name a runtime report is
// printed under, so it belongs in the registry's runtime names. Only a real call counts: a Camel
// lexer keeps comments (`/// @example fail('Kind', message)` is documentation), the contents of
// strings and backtick formatted strings out of the code, so a name written in prose is not read.
function stdlibFailKinds(root) {
    const found = new Map()
    for (const file of walk(path.join(root, 'src', 'stdlib'), (f) => f.endsWith('.cml')).sort()) {
        const tokens = camelCodeTokens(fs.readFileSync(file, 'utf8'))
        for (let i = 0; i < tokens.length; i++) {
            if (tokens[i].kind !== 'ident' || tokens[i].text !== 'fail') continue
            if (tokens[i - 1]?.kind === 'punct' && tokens[i - 1].text === '.') continue
            if (tokens[i + 1]?.kind !== 'punct' || tokens[i + 1].text !== '(') continue
            const kind = tokens[i + 2]
            if (kind?.kind !== 'string') continue
            const next = tokens[i + 3]
            // The kind is the first argument; the message is the second, or it is left out.
            if (!next || next.kind !== 'punct' || (next.text !== ',' && next.text !== ')')) continue
            if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(kind.text)) continue
            const where = `${path.relative(root, file).split(path.sep).join('/')}:${kind.line}`
            if (!found.has(kind.text)) found.set(kind.text, [])
            found.get(kind.text).push(where)
        }
    }
    return found
}

// A small Camel lexer: enough to tell code from comments and strings. Block comments do not nest
// (the language says so); triple-quoted, raw and backtick strings are skipped as whole tokens.
function camelCodeTokens(text) {
    const tokens = []
    let line = 1
    const advanceLine = (from, to) => {
        for (let k = from; k < to; k++) if (text[k] === '\n') line++
    }
    let i = 0
    while (i < text.length) {
        const ch = text[i]
        if (ch === '\n') {
            line++
            i++
            continue
        }
        if (/\s/.test(ch)) {
            i++
            continue
        }
        if (ch === '/' && text[i + 1] === '/') {
            while (i < text.length && text[i] !== '\n') i++
            continue
        }
        if (ch === '/' && text[i + 1] === '*') {
            let j = i + 2
            while (j < text.length && !(text[j] === '*' && text[j + 1] === '/')) j++
            advanceLine(i, j)
            i = Math.min(j + 2, text.length)
            continue
        }
        if (ch === 'r' && /^r#*"/.test(text.slice(i))) {
            let hashes = 0
            while (text[i + 1 + hashes] === '#') hashes++
            const open = i + 1 + hashes
            let j = open + 1
            while (j < text.length) {
                if (text[j] === '"') {
                    let seen = 0
                    while (seen < hashes && text[j + 1 + seen] === '#') seen++
                    if (seen === hashes) break
                }
                j++
            }
            const valueLine = line + (text.slice(i, open + 1).match(/\n/g)?.length ?? 0)
            tokens.push({ kind: 'string', text: text.slice(open + 1, j), line: valueLine })
            const end = Math.min(j + 1 + hashes, text.length)
            advanceLine(i, end)
            i = end
            continue
        }
        if (ch === '"' || ch === "'" || ch === '`') {
            const startLine = line
            const delimiter = ch !== '`' && text.startsWith(ch.repeat(3), i) ? ch.repeat(3) : ch
            let j = i + delimiter.length
            let closed = false
            if (delimiter.length === 3) {
                while (j < text.length) {
                    if (text.startsWith(delimiter, j)) {
                        j += 3
                        closed = true
                        break
                    }
                    j++
                }
            } else {
                while (j < text.length) {
                    if (text[j] === ch) {
                        j++
                        closed = true
                        break
                    }
                    if (text[j] === '\\' && j + 1 < text.length) {
                        j += 2
                        continue
                    }
                    j++
                }
            }
            tokens.push({
                kind: 'string',
                text: text.slice(i + delimiter.length, closed ? j - delimiter.length : j),
                line: startLine,
            })
            advanceLine(i, j)
            i = j
            continue
        }
        if (/[A-Za-z_]/.test(ch)) {
            let j = i + 1
            while (j < text.length && /[A-Za-z0-9_]/.test(text[j])) j++
            tokens.push({ kind: 'ident', text: text.slice(i, j), line })
            i = j
            continue
        }
        tokens.push({ kind: 'punct', text: ch, line })
        i++
    }
    return tokens
}

// A fail kind the standard library raises must be a runtime name the registry declares. `fail`
// travels as `ProgramFault`, and the report takes the program's kind as its name, so the registry
// row is the declaration; the message is the program's own (`{0}`), not a sentence of the catalogue.
function stdlibFailKindProblems(root, records) {
    const declared = new Set(records.filter((r) => r.section.id === 'runtime').map((r) => r.name))
    const problems = []
    for (const [name, places] of stdlibFailKinds(root)) {
        if (declared.has(name)) continue
        problems.push(
            `the standard library raises fail('${name}', ...) at ${places.join(', ')}, and `
                + 'src/kernel/diagnostics/registry.tsv declares no runtime diagnostic of that name'
        )
    }
    return problems
}

// The codes some code constructs. A producer is an occurrence of the name in the compiler's own
// sources -- the block directories `kernel`, `compile`, `parse` and the modules under `lib` -- with
// comments removed and the message table left out (the table names every code, including one
// nothing raises). Not the `.of(...)` shape alone: a code can be chosen by a ternary inside the
// call (`of(cond ? SemanticDiag::A : SemanticDiag::B)`) or returned by a helper that picks one
// (`return SemanticDiag::NotDifferentiable`) and constructed by its caller. Both are producers, and
// a rule that read only `of(SemanticDiag::X)` would call ten live codes dead.
//
// The roots are spelled out rather than derived because a bare `'src'` is a word as much as a path:
// the rewrite that carried the move will not touch it, and a root list that no longer exists makes
// every code look unproduced, which is the reading this function exists to deny. Both layouts are
// listed: the four blocks under `src/` since the move, and their own names before it.

function producedNames(root) {
    const files = scanDirs(ENGINE_PARTS, root).flatMap((dir) =>
        walk(path.join(root, dir), (f) => /\.(cpp|h|hpp|cc)$/.test(f))
    ).filter((f) => !/[\\/]diagnostics[\\/]messages[\\/]/.test(f))
    const names = new Set()
    for (const file of files) {
        const text = fs
            .readFileSync(file, 'utf8')
            .replace(/\/\*[\s\S]*?\*\//g, '')
            .replace(/\/\/.*$/gm, '')
            // A switch label names a code to classify it, not to raise it: `case
            // RuntimeDiag::FileSystemError:` sits in the "does this fault isolate?" predicate, and
            // counting it kept that code looking alive while nothing constructed it.
            .replace(/\bcase\s+[A-Za-z_:]*Diag::[A-Za-z0-9_]+\s*:/g, '')
        // Every section, section-qualified: `SyntaxDiag::X` and `RuntimeDiag::X` are as much a
        // producer as `SemanticDiag::X`, and keeping the section in the key means a name that
        // appears under one cannot make a code of another look alive.
        for (const m of text.matchAll(/\b([A-Za-z]+Diag)::([A-Za-z0-9_]+)/g)) names.add(`${m[1]}::${m[2]}`)
    }
    // A `fail('Kind', message)` the standard library raises produces `RuntimeDiag::<kind>`: the
    // fault travels as `ProgramFault` and the report is named after the kind the program wrote, so
    // the call is the producer of the registered runtime name, as a `RuntimeDiag::X` occurrence in
    // C++ is. The same lexer as the registry check reads only real calls.
    for (const name of stdlibFailKinds(root).keys()) names.add(`RuntimeDiag::${name}`)
    return names
}

function loadTests(root) {
    const tests = []
    const unread = []
    for (const planPath of walk(path.join(root, 'test', 'plans'), (f) => f.endsWith('.plan.toml')).sort()) {
        let read
        try {
            read = loadPlanTests(planPath)
        } catch (error) {
            unread.push(`${path.relative(root, planPath).split(path.sep).join('/')}: ${String(error.message).split('\n')[0]}`)
            continue
        }
        for (const test of read.tests) tests.push({ ...test, planPath })
    }
    // A plan that cannot be read has no tests to count, and every figure built from these tests (the
    // page's examples, the pins) would be smaller than the tree's and read as the tree's. List them
    // and stop.
    if (unread.length > 0) fail(unread.map((line) => `plan not read: ${line}`))
    return tests
}

function stripLeadingComment(source) {
    return source.replace(/^\s*\/\*[\s\S]*?\*\/\s*/, '')
}

// The example each diagnostic shows, pinned once: `<Section>::<Name>` and the case that raises it.
// Pinning is what makes "add a test" unable to change another diagnostic's example -- see
// exampleFor. `--pin-examples` fills in the entries that have none and never rewrites a pin it
// finds; a pin whose case stops raising the diagnostic falls back to the search, and the page's
// diff is then the record of it.
function loadExamplePins(root) {
    const pins = new Map()
    const file = path.join(root, EXAMPLES_REL)
    if (!fs.existsSync(file)) return pins
    for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
        const text = line.replace(/\r$/, '')
        if (!text || text.startsWith('#')) continue
        const [name, example] = text.split('\t')
        if (name && example) pins.set(name.trim(), example.trim())
    }
    return pins
}

function writeExamplePins(root, pins) {
    const text = [
        '# The example each diagnostic shows in docs/diagnostics.md: the diagnostic, and the case',
        '# that raises it. `--pin-examples` fills in the ones missing and never rewrites the others:',
        '# adding a test must not move another diagnostic\'s example, and a pin is what makes that true.',
        ...[...pins.keys()]
            .sort()
            .map((name) => `${name}\t${pins.get(name)}`),
        '',
    ].join('\n')
    return writeFile(root, EXAMPLES_REL, text)
}

// The entry as its author wrote it, for the loose name search below: the runner's own bookkeeping
// (`__planPath`, `__backend`, `__knownFail`, ...) names no diagnostic and is not part of what the
// entry declares.
//
// Written once per test and kept. The search below asks about every test once per diagnostic, so
// serializing the same object again for each of the tree's 307 diagnostics was most of what this
// script cost: `node --cpu-prof` on the build host put 15.7 s of its 21.1 s in this function. A test
// is not written to after `loadTests` returns, so the reading cannot go stale.
const declaredText = new WeakMap()
function declaredFields(test) {
    let text = declaredText.get(test)
    if (text === undefined) {
        // `expect_output_not_contains` is left out: a test that asserts a code is *not* printed names
        // it no less than one that expects it, and reading that mention as "this test names the code"
        // made the case an example of a diagnostic it is written to prove is absent -- which is how
        // `InternalDiag::UnknownInternalError` stayed pinned to a case that asserts the opposite.
        text = JSON.stringify(test, (key, value) =>
            key.startsWith('__') || key === 'expect_output_not_contains' ? undefined : value
        )
        declaredText.set(test, text)
    }
    return text
}

// The tests each word appears in, counted once for the whole run. The name of a diagnostic is one
// word -- `readRegistry` refuses a name that is not `/^[A-Za-z_]\w*$/` -- so `\b<name>\b` against the
// text above is exactly "that text holds this word", and that text was being scanned once per
// diagnostic for the other half of the cost measured above. The same predicate, reading each test's
// words once instead of 307 times.
const declaredWords = new WeakMap()
function testsNamingWords(tests) {
    let index = declaredWords.get(tests)
    if (index) return index
    index = new Map()
    for (const test of tests) {
        const kept = new Set()
        for (const word of declaredFields(test).match(/[A-Za-z0-9_]+/g) || []) {
            if (kept.has(word)) continue
            kept.add(word)
            let named = index.get(word)
            if (!named) index.set(word, (named = new Set()))
            named.add(test)
        }
    }
    declaredWords.set(tests, index)
    return index
}

// A pin that nothing can honour is reported, not skipped. The page shows the search's pick while the
// table names another case, and `--verify-doc` compares the page with what this script generates from
// the same inputs, so it cannot see the table and the page disagree: a stale pin used to survive every
// check by making both sides consistently wrong. Which case an example shows is what the pin records,
// so a pin that stopped naming a case that raises the code is a repair, not a preference.
const pinMisses = []

function exampleFor(entry, tests, root, pins) {
    const candidates = []
    const code = hex8(entry.code)
    const named = testsNamingWords(tests).get(entry.name)
    for (const test of tests) {
        // An example must be a program that passes: a test the runner marks `known_fail` on the
        // back end it runs fails on purpose, and showing it would show the reader a program that
        // fails. The mark is the plan's own `known_fail` -- the runner expands an entry into one
        // test per back end and sets `__knownFail` on each -- so this reads the declaration the
        // suite runs by and not a second one.
        if (test.__knownFail) continue
        if (!test.case || (test.tool && test.tool !== 'camel')) continue
        const exact =
            test.expect_diagnostic_name === entry.fullName || test.expect_diagnostic_code === code
        if (!exact && !named?.has(test)) continue
        const casePath = path.resolve(path.dirname(test.planPath), test.case)
        if (!casePath.endsWith('.cml') || !fs.existsSync(casePath)) continue
        const source = stripLeadingComment(fs.readFileSync(casePath, 'utf8'))
            .replace(/\r\n/g, '\n')
            .trimEnd()
        const lines = source.split('\n').length
        candidates.push({ test, casePath, source, lines, exact })
    }
    const relOf = (candidate) => path.relative(root, candidate.casePath).replaceAll('\\', '/')
    // The example is pinned in src/kernel/diagnostics/examples.tsv once, and a pinned one is what the page
    // keeps: picking by position in the test list is only stable while nothing is added to it, so
    // a case a lane adds above another one used to move that diagnostic's example -- the page
    // changed for a reason that had nothing to do with the diagnostic. A pin moves only when the
    // case it names stops raising the diagnostic or is deleted, and then the diff says so.
    const pinned = pins.get(entry.fullName)
    let best = null
    if (pinned) {
        // One case can be cited by more than one test (a plan entry that also asks for JSON output,
        // a plan that runs it on another back end). The pin names the case; which of its citations
        // is shown keeps the preference the search had -- the one that expects this diagnostic by
        // name or number -- so pinning does not rewrite the command line under the example.
        const same = candidates.filter((c) => relOf(c) === pinned)
        best = same.find((c) => c.exact) || same[0] || null
    }
    if (!best) {
        const small = candidates.filter((c) => c.lines <= 40)
        best = small.find((c) => c.exact) || small[0]
    }
    if (pinned && !candidates.some((c) => relOf(c) === pinned)) {
        pinMisses.push(
            `${entry.fullName}: the pin names ${pinned}, which no longer raises it; ` +
                (best ? `the page shows ${relOf(best)} instead` : 'the page shows no example')
        )
    }
    if (!best) return null
    const rel = relOf(best)
    // `${backend}` is the pass a test written against every back end runs under on the page: a `run as`
    // line must be a command a reader can paste, and the default back end (`default_backend` in
    // test/vars.toml) is what `std::run` takes when no pass is written. `${test_tmp}` is this run's
    // scratch directory, which a reader has no run to take it from: the runner's own scratch is the
    // repository-relative `tmp/`, so that is the path the page names. `${cores}` is the number the
    // entry declares, the way the runner expands it for the entry's arguments: the run's width decides
    // how many tests run at once, not how many cores a test may keep busy (docs/test-plans.md). An
    // entry that declares none runs with one.
    const scope = { ...scopeFor(null, { casePath: rel, tmp: 'tmp' }), cores: String(best.test.cores ?? 1) }
    const args = expandArgs(best.test.args || [], scope)
    const envs = (best.test.envs || []).map((e) => `${e} `).join('')
    return { rel, source: best.source, command: `${envs}camel ${args.join(' ')}` }
}

function catalogEntries(records) {
    return records
        .map((r) => ({
            type: r.section.enumName,
            sectionId: r.section.id,
            title: r.section.title,
            name: r.name,
            fullName: `${r.section.enumName}::${r.name}`,
            code: ((r.section.type << 24) | r.code) >>> 0,
            severity: r.severity.label,
            message: r.section.id === 'runtime' ? r.message : r.message.replaceAll('{{', '{').replaceAll('}}', '}'),
            suggestion: r.section.id === 'runtime' ? r.suggestion : r.suggestion.replaceAll('{{', '{').replaceAll('}}', '}'),
            fix: r.fix,
        }))
        .sort((a, b) => a.code - b.code)
}

function emitDoc(entries, tests, root, pins) {
    const out = []
    out.push('# Diagnostics Reference')
    out.push('')
    out.push('<!-- Generated by scripts/diagnostics-catalog.mjs --write. Do not edit: the codes and')
    out.push('     messages are declared in src/kernel/diagnostics/registry.tsv, and each example is the one')
    out.push('     src/kernel/diagnostics/examples.tsv pins for it. Add one line there and run the script. -->')
    out.push('')
    out.push('Every diagnostic the compiler, the passes and the runtime can report. `camel explain <name or code>`')
    out.push('prints one entry.')
    out.push('')
    out.push('- **Code.** 32 bits: the type in the top 8 (`00` internal, `01` lexical, `02` syntax, `03` semantic,')
    out.push('  `04` run time and passes), the severity in the next 4 (`0` error, `1` warning, `2` info, `3` hint) and a number')
    out.push('  in the low 20. It is the `code` of the JSON output and of the language server.')
    out.push('- **Name.** `<Type>::<Name>`, the `data.name` of the JSON output. The command line names a warning by')
    out.push('  the part after `::`, ignoring case, `-` and `_`: `-Wno-ignored-side-effect`, `-Werror=IgnoredSideEffect`.')
    out.push('- **Message, help.** The templates; `{0}`, `{1}`, ... are filled in by the report.')
    out.push('- **Example.** A program of the test suite that raises the diagnostic, where one is small enough to show.')
    out.push('  A code no test raises today has `*No example*` instead: a fallback the compiler no longer reaches,')
    out.push('  or a check no pass in the tree breaks, is not shown by a program that would not raise it.')
    out.push('')
    out.push(
        `${entries.length} diagnostics: ${entries.filter((e) => e.severity === 'Error').length} errors, ` +
            `${entries.filter((e) => e.severity === 'Warn').length} warnings. ` +
            `${entries.filter((e) => e.fix === 'edit').length} carry a machine-applicable edit, ` +
            `${entries.filter((e) => e.fix !== 'edit').length} say why they carry none.`
    )
    out.push('')
    out.push('| Code | Name | Severity | Edit |')
    out.push('|------|------|----------|------|')
    for (const entry of entries) {
        out.push(
            `| \`${hex8(entry.code)}\` | [${entry.fullName}](#${entry.name.toLowerCase()}) | ` +
                `${entry.severity} | ${entry.fix === 'edit' ? 'yes' : 'no'} |`
        )
    }
    out.push('')
    let currentType = null
    for (const entry of entries) {
        if (entry.type !== currentType) {
            currentType = entry.type
            out.push(`## ${entry.title} (\`${entry.type}\`)`)
            out.push('')
        }
        out.push(`### ${entry.name}`)
        out.push('')
        out.push(`\`${hex8(entry.code)}\` · ${entry.severity} · \`${entry.fullName}\``)
        out.push('')
        out.push('**Fix**')
        out.push('')
        out.push(
            entry.fix === 'edit'
                ? 'A machine-applicable edit is attached where the report knows the text to write: ' +
                      '`data.fixes` of `--diag-format json` carries the range and the replacement.'
                : `None: ${entry.fix.slice('none:'.length).trim()}`
        )
        out.push('')
        out.push('**Message**')
        out.push('')
        out.push(fence(entry.message, 'text'))
        out.push('')
        if (entry.suggestion) {
            out.push('**Help**')
            out.push('')
            out.push(fence(entry.suggestion, 'text'))
            out.push('')
        }
        const example = exampleFor(entry, tests, root, pins)
        if (example) {
            out.push(`**Example** (\`${example.rel}\`, run as \`${example.command}\`)`)
            out.push('')
            out.push(fence(example.source, 'camel'))
            out.push('')
        } else {
            out.push('*No example: no test small enough to show raises it.*')
            out.push('')
        }
    }
    return out.join('\n') + '\n'
}

// ---- files ------------------------------------------------------------------------------------

function readFileOrEmpty(file) {
    return fs.existsSync(file) ? fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n') : ''
}

function verifyFile(root, rel, expected, problems) {
    const actual = readFileOrEmpty(path.join(root, rel))
    if (actual !== expected) {
        problems.push(
            `${rel} is not what src/kernel/diagnostics/registry.tsv produces; run ` +
                `\`node scripts/diagnostics-catalog.mjs --write\``
        )
    }
}

function writeFile(root, rel, text) {
    const file = path.join(root, rel)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    const current = readFileOrEmpty(file)
    if (current === text) return false
    fs.writeFileSync(file, text)
    return true
}

function rewriteRegistry(root, records, lines) {
    const byLine = new Map(records.map((r) => [r.index, r]))
    const out = lines.map((raw, i) => {
        const record = byLine.get(i)
        if (!record || !record.assigned) return raw
        const fields = raw.split('\t')
        fields[2] = hex6(record.code)
        return fields.join('\t')
    })
    const text = out.join('\n')
    if (text === stripLineBreaks(readFileOrEmpty(path.join(root, REGISTRY_REL)))) return false
    fs.writeFileSync(path.join(root, REGISTRY_REL), text)
    return true
}

// ---- entry ------------------------------------------------------------------------------------

const argv = process.argv.slice(2)
let mode = '--check'
let root = DEFAULT_ROOT
// `--section <id>` narrows the name-coverage modes to one section, so a single section can be read
// or checked while the others keep their numbers. It narrows the report, never the reading: the
// pins are collected the same way whichever sections are printed.
let sectionFilter = null
for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--root') {
        root = path.resolve(argv[++i] || '')
    } else if (argv[i] === '--section') {
        sectionFilter = argv[++i] || null
    } else {
        mode = argv[i]
    }
}
if (!['--check', '--write', '--generate', '--verify-doc', '--coverage', '--coverage-check', '--name-coverage', '--name-coverage-check', '--pinned-coverage', '--pinned-coverage-check', '--no-producer', '--no-producer-check', '--text-coverage', '--text-coverage-check', '--pin-examples'].includes(mode)) {
    console.log(
        'usage: node scripts/diagnostics-catalog.mjs --check | --write | --generate | --verify-doc | --coverage | --coverage-check | --name-coverage | --name-coverage-check | --no-producer | --no-producer-check | --text-coverage | --text-coverage-check | --pinned-coverage | --pinned-coverage-check | --pin-examples [--root DIR]'
    )
    process.exit(2)
}

if (['--write', '--verify-doc', '--pin-examples'].includes(mode)) {
    ;({ expandArgs, loadPlanTests } = await import('../test/tools/run-tests.mjs'))
}

const diagTypes = readDiagTypes(root)
if (!diagTypes) {
    fail([`src/kernel/include/camel/core/error/diagnostics/base.h: DiagType could not be read`])
}
for (const section of SECTIONS) {
    if (!(section.enumName in diagTypes)) {
        fail([`base.h: DiagType::${section.enumName} is missing for section ${section.id}`])
    }
    section.type = diagTypes[section.enumName]
}

const { problems, records, lines, layout } = readRegistry(root)
if (records.length === 0) {
    fail([...problems, 'no diagnostic was read from src/kernel/diagnostics/registry.tsv; nothing was checked'])
}
if (problems.length) fail(problems)

if (mode === '--coverage' || mode === '--coverage-check') {
    const entries = catalogEntries(records)
    // Where the tests are written is the plan tree; what they mention is the corpus, and the corpus
    // is the directories in its one list, not a second copy of the list here. Only the entries under
    // `test/` are read, though: the list names every directory the compiler readings run programs
    // from, and a benchmark or an example is a program, not a test -- its text cites the diagnostic
    // of some revision without asserting anything, and reading it here would compare against a
    // corpus this reading never meant (--coverage-check names each one it caught that way).
    const testTree = (dir) => path.relative(root, dir).split(path.sep)[0] === 'test'
    const files = [
        ...walk(path.join(root, 'test', 'plans'), () => true),
        ...readCorpora(root)
            .filter(testTree)
            // The file types this reading has always read under a case directory: the scripts and the
            // tables that assert a diagnostic, not the `.cml` programs they run (a program's text
            // states no expectation, and an old one cites the diagnostic of another revision).
            .flatMap((dir) => walk(dir, (f) => /\.(mjs|js|py|json|toml|md)$/.test(f))),
        ...expectationFiles(root),
    ]
    const corpus = files.map((f) => fs.readFileSync(f, 'utf8')).join('\n')
    // A test mentions a code by its name (`SemanticDiag::UnresolvedReference`, the `name=` field of
    // a report, the `expect_diagnostic_name` of a plan) or by the number it prints
    // (`code=0x0300000B`, `expect_diagnostic_code`). Both are read as whole words, so a longer
    // identifier or number that happens to contain them is not read as a mention.
    const wholeWord = (text, word) => new RegExp(`\\b${word}\\b`).test(text)
    const mentioned = (entry) =>
        wholeWord(corpus, entry.name) || wholeWord(corpus, hex8(entry.code))
    const missing = entries.filter((e) => !mentioned(e))
    if (mode === '--coverage') {
        console.log(`diagnostic codes mentioned by no test: ${missing.length} of ${entries.length}`)
        for (const e of missing) console.log(`  ${hex8(e.code)}  ${e.fullName}`)
        process.exit(0)
    }


    // The property is the bijection between the two sets -- every code the registry declares is
    // mentioned by a test, and every code a test mentions is one the registry declares -- and not a
    // count. A count of the declared codes moves with every diagnostic the language gains or loses
    // while the relation it was meant to guard does not, and it narrates the edits that moved it
    // instead of saying what is checked; with the relation asserted, adding or deleting a code
    // touches no plan. Each side must be non-empty, so a run that read no declaration or no
    // mention fails here instead of passing over nothing.
    //
    // The registry-to-test direction reads the whole test corpus: a plan's prose names a diagnostic
    // as much as its `expect_diagnostic_name` does. The test-to-registry direction reads the
    // citations a test acts on -- a section-qualified name, the `name=` field of a report, the
    // number a `code=` reports -- with comments and a plan's `desc` left out. An assertion that a
    // deleted diagnostic is absent stays a mention of it; a comment that says which diagnostic a
    // past revision produced does not, because it is a statement about history and not a test of
    // the code that exists.
    const assertedText = (file) => {
        const text = fs.readFileSync(file, 'utf8')
        if (file.endsWith('.toml')) return text.replace(/^\s*(#|desc\s*=).*$/gm, '')
        if (/\.(mjs|js)$/.test(file)) return text.replace(/\/\*[\s\S]*?\*\//g, '').replace(/^\s*\/\/.*$/gm, '')
        if (file.endsWith('.py')) return text.replace(/"""[\s\S]*?"""/g, '').replace(/^\s*#.*$/gm, '')
        return text
    }
    const asserted = files.map(assertedText).join('\n')
    // A section-qualified citation is kept with its section, so `LexicalDiag::UnterminatedComment`
    // is not read as `SyntaxDiag::UnterminatedComment`: the name is not the code.
    const citedNames = new Set(
        [...asserted.matchAll(/\b(Internal|Lexical|Syntax|Semantic|Runtime)Diag::([A-Za-z_]\w*)/g)].map(
            (m) => `${m[1]}Diag::${m[2]}`
        )
    )
    for (const match of asserted.matchAll(/\bname=([A-Za-z_]\w*), code=/g)) {
        citedNames.add(match[1])
    }
    const citedCodes = new Set()
    for (const match of asserted.matchAll(/\bcode=(0[xX][0-9A-Fa-f]{1,8})/g)) {
        citedCodes.add(hex8(Number(match[1])))
    }
    const inRegistryByName = new Set(entries.map((e) => e.fullName))
    const inRegistryByNameOnly = new Set(entries.map((e) => e.name))
    const inRegistryByCode = new Set(entries.map((e) => hex8(e.code)))
    // A name a test cites that the registry does not declare is a problem, with one exception: an
    // error value's *kind*. The bridge renders a fault whose report has no name of its own as
    // `RuntimeDiag::<kind>` (`src/stdlib/std/cpp/standalone_bridge.cpp`), and a case that asserts
    // that rendering -- the checkpoint refusal in `test/cases/modules/tiles/c2_training.py` asserts
    // `RuntimeDiag::IOError` -- names data the program chose, not a code the registry declares: the
    // registry lists the reports the compiler can make, and the kind of a value it handed back is
    // not one. The kinds are counted apart rather than dropped, so the reading still says which
    // names it set aside and why.
    const kinds = errorValueKinds(root)
    const dynamicKinds = [...citedNames]
        .filter((name) => !inRegistryByName.has(name) && !inRegistryByNameOnly.has(name))
        .filter((name) => {
            const match = /^RuntimeDiag::([A-Za-z_]\w*)$/.exec(name)
            return match !== null && kinds.has(match[1])
        })
        .sort()
    const dynamic = new Set(dynamicKinds)
    const inTestsOnly = [
        ...[...citedNames]
            .filter((name) => !inRegistryByName.has(name) && !inRegistryByNameOnly.has(name))
            .filter((name) => !dynamic.has(name))
            .map((n) => `'${n}'`),
        ...[...citedCodes].filter((code) => !inRegistryByCode.has(code)).map((c) => `'${c}'`),
    ].sort()
    if (dynamicKinds.length) {
        console.log(
            `dynamic kinds a report renders, which the registry does not declare: ${dynamicKinds.length}`
        )
        for (const name of dynamicKinds) {
            console.log(`  dynamic ${name}: an error value's kind, rendered \`RuntimeDiag::<kind>\``)
        }
    }
    const problems = []
    if (entries.length === 0) problems.push('the registry declares no code; nothing was compared')
    if (missing.length === entries.length) {
        problems.push('no test mentions a declared code; nothing was compared')
    }
    if (citedNames.size === 0 && citedCodes.size === 0) {
        problems.push('no test cites a code; nothing was compared')
    }
    for (const e of missing) {
        problems.push(
            `${hex8(e.code)} ${e.fullName} is declared and no test mentions it; name it in a test ` +
                `(\`name=${e.fullName}\`)`
        )
    }
    for (const member of inTestsOnly) {
        problems.push(`${member} is cited by a test and ${REGISTRY_REL} declares no such code`)
    }
    if (problems.length) {
        console.log(
            `diagnostics coverage: ${problems.length} problem(s); the registry declares ` +
                `${entries.length} code(s), the tests cite ${citedNames.size} name(s) and ` +
                `${citedCodes.size} number(s)`
        )
        for (const problem of problems) console.log(`  - ${problem}`)
        process.exit(1)
    }
    console.log(
        'every diagnostic code the registry declares is mentioned by a test, and every code a ' +
            'test cites is one the registry declares'
    )
    process.exit(0)
}

// ---- the stronger direction: a code a case acts on, not one the prose names -------------------
// `--coverage-check` asks that every code be *mentioned* by a test, and a plan's prose counts as a
// mention, so a sentence that would not notice the compiler emitting a different diagnostic keeps
// it green. This counts the other thing: a case that *pins* the report a run produced -- the name
// through `expect_diagnostic_name`, the number through `expect_diagnostic_code`, and the same two
// read out of a `verify_script` (`diagnostics[0].name === 'SemanticDiag::X'`, which usually pins the
// line and the column beside it). A code with none of those is a diagnostic whose identity no test
// would notice changing.
//
// Both checks stay, and both run in `compile.diag_catalog`: this one narrows what counts, it does
// not replace the wider one, because replacing it would drop the question "does any test at all
// exercise this code" for the codes this one still counts as unpinned, and the wider check is the
// layer that holds that question at zero.
//
// Measured again after the two pass-boundary guards got their cases (runtime 2 -> 0): a broken pass
// in `test::break_exit` / `test::break_ports` hands back the graph each guard refuses.
//
// Measured again after the deletion of FileSystemError (runtime 43 -> 42 codes): runtime 2 of 42.
//
// Measured again after the syntax round: syntax 0 of 19 (four cases: ExtraSemicolon,
// MissingInitializer, UnmatchedClosingDelimiter, ComparisonAcrossLines) and runtime 3 of 43 --
// RegexInvalid, TimeFormatFailed and FormatFailed are pinned by the golden snapshots of
// `diag_render`, whose text comparison requires the rendered name. The three left are the ones no
// minimal program reaches, listed in the round's report: PassBoundaryNodes and PassBoundaryPorts
// need a pass that returns a broken graph, and FileSystemError has no producer at all today.
//
// The ratchet is per section, because the sections stand in very different places and one number
// would hide the other four. Measured when the map was written (307 codes, before
// `FeatureNotSupported` was deleted): internal 0 of 1, lexical 0 of 5, syntax 5 of 19,
// semantic 0 of 238, runtime 6 of 43. A section whose number is low is not a section nobody tested:
// it is where the next case goes, one per round, starting with the one whose message carries a fact
// the reader needs.
//
// The count is a ratchet. `NAME_COVERAGE_RECORDED` is where the tree stands, the check fails when
// the set grows past it -- a case that stopped pinning its code is a regression here -- and it is
// lowered in the commit that adds a case, or in the commit that teaches this counter a form of
// assertion it was missing, which is a correction and is recorded as one. The list is printed so
// the next case can be picked without re-deriving it.
if (mode === '--name-coverage' || mode === '--name-coverage-check') {
    const entries = catalogEntries(records)
    const sectionOf = new Map(entries.map((e) => [e.name, e.type]))
    const plans = walk(path.join(root, 'test', 'plans'), (f) => f.endsWith('.plan.toml'))
    const pinned = new Set()
    for (const file of plans) {
        let text = fs
            .readFileSync(file, 'utf8')
            .replace(/^\s*#.*$/gm, '')
            .replace(/desc\s*=\s*"""([\s\S]*?)"""/g, '')
            .replace(/^\s*desc\s*=.*$/gm, '')
        // `expect_output_not_contains` requires the words to be *absent*, so a name there is the
        // opposite of a pin: drop those lists before anything reads a name out of a needle.
        //
        // One level of brackets is allowed inside the list, and that is not cosmetic. Read up to the
        // first `]`, a list written `["[Error]", "UnknownInternalError"]` is stripped only as far as
        // `["[Error]`, and the rest of it survives as text -- so the absence guard reads as a pin.
        // That is exactly what happened: `InternalDiag::UnknownInternalError` was counted as covered
        // by name for as long as this line was short-sighted, in the two plans that write a bracket
        // before the name (stream, tagged). This count must under-report a pin, never invent one.
        //
        // Measured over test/plans when this was fixed: 940 absence lists, 106 of them holding a
        // string with a bracket in it, spread over 31 plans, and 9 of those leaving a name after the
        // truncation. (The commit that made this change said "46 lists" -- that number was written
        // from the two plans it had looked at, not counted; these are counted.)
        text = text.replace(
            /expect_(?:output|stdout|stderr)_not_contains\s*=\s*\[((?:[^\[\]]|\[[^\[\]]*\])*)\]/g,
            ''
        )
        for (const m of text.matchAll(/expect_diagnostic_name\s*=\s*["']([A-Za-z]+)::([A-Za-z]+)["']/g)) {
            pinned.add(`${m[1]}::${m[2]}`)
        }
        for (const m of text.matchAll(/expect_diagnostic_code\s*=\s*["']?(0[xX][0-9A-Fa-f]{8})["']?/g)) {
            pinned.add(m[1].toLowerCase())
        }
        for (const m of text.matchAll(/\.name\s*===\s*["']([A-Za-z]+)::([A-Za-z]+)["']/g)) {
            pinned.add(`${m[1]}::${m[2]}`)
        }
        for (const m of text.matchAll(/\.code\s*===\s*["'](0[xX][0-9A-Fa-f]{8})["']/g)) {
            pinned.add(m[1].toLowerCase())
        }
        for (const n of text.matchAll(/name=([A-Za-z]+)::([A-Za-z]+)/g)) pinned.add(`${n[1]}::${n[2]}`)
        for (const c of text.matchAll(/\bcode=(0[xX][0-9A-Fa-f]{8})/g)) pinned.add(c[1].toLowerCase())
        for (const n of text.matchAll(/\b([A-Za-z]+Diag)::([A-Za-z0-9_]+)/g)) pinned.add(`${n[1]}::${n[2]}`)
        // The name on its own, without the section in front of it: a needle that requires the word
        // requires the name the compiler emitted, and the registered names are unique enough that a
        // word of them in a needle can only be that code. Only registered names are looked for, and
        // the `not_contains` lists and `desc` blocks are gone by now, so this cannot read prose or an
        // absence guard -- that is the pair of mistakes this counter has made: a reverse guard read as
        // a pin, and a file read as its own test.
        for (const [name, section] of sectionOf) {
            if (text.includes(name)) pinned.add(`${section}::${name}`)
        }
        // A snapshot test compares a whole report against a golden file, so a name in that file is
        // required text: the run has to print it exactly. Read the files the plan points at.
        for (const g of text.matchAll(/^\s*golden\s*=\s*["']([^"']+)["']/gm)) {
            const golden = path.resolve(path.dirname(file), g[1])
            if (!fs.existsSync(golden)) continue
            const body = fs.readFileSync(golden, 'utf8')
            for (const n of body.matchAll(/\b([A-Za-z]+Diag)::([A-Za-z0-9_]+)/g)) pinned.add(`${n[1]}::${n[2]}`)
            for (const [name, section] of sectionOf) {
                if (body.includes(name)) pinned.add(`${section}::${name}`)
            }
        }
        // A test can be a script rather than a plan case, and then the assertion is inside it:
        // `cml_contract.py` runs five refusals and asserts the name each one reports. Only a script
        // under `test/` is a case: this file is one too (`diag_catalog` runs it), and reading it let
        // its own comments pin a name that nothing asserted.
        for (const m of text.matchAll(/^\s*case\s*=\s*["']([^"']+)["']/gm)) {
            if (!/\.(py|mjs|js|sh)$/.test(m[1])) continue
            const script = path.resolve(path.dirname(file), m[1])
            if (!script.startsWith(path.join(root, 'test') + path.sep)) continue
            if (!fs.existsSync(script)) continue
            const body = fs.readFileSync(script, 'utf8')
            for (const [name, section] of sectionOf) {
                if (body.includes(`"${name}"`) || body.includes(`'${name}'`)) {
                    pinned.add(`${section}::${name}`)
                }
            }
        }
    }
    // A code nothing raises cannot be pinned by a case, so it is not a target: it is listed apart
    // and does not sit in the set this check refuses to see grow.
    const raised = producedNames(root)
    const report = SECTIONS.filter((s) => sectionFilter === null || s.id === sectionFilter).map((s) => {
        const all = entries.filter(
            (e) => e.sectionId === s.id && !NO_POSITIVE_CASE.has(e.fullName)
        )
        const unraisable = all.filter((e) => !raised.has(e.fullName))
        const target = all.filter((e) => raised.has(e.fullName))
        const missing = target.filter((e) => !pinned.has(e.fullName) && !pinned.has(hex8(e.code).toLowerCase()))
        return { id: s.id, target, missing, unraisable, recorded: NAME_COVERAGE_RECORDED.get(s.id) }
    })
    if (report.length === 0) {
        console.log(`name coverage: no section named '${sectionFilter}'`)
        process.exit(2)
    }
    for (const r of report) {
        console.log(
            `${r.id} codes with no case that asserts them by name: ${r.missing.length} of ${r.target.length}`
                + ` (recorded ${r.recorded})`
        )
        for (const e of r.missing) console.log(`  ${hex8(e.code)}  ${e.fullName}`)
    }
    const unraisable = report.flatMap((r) => r.unraisable)
    if (unraisable.length > 0) {
        console.log('no path raises these, so no case can pin them:')
        for (const e of unraisable) console.log(`  ${hex8(e.code)}  ${e.fullName}`)
    }
    if (mode === '--name-coverage') process.exit(0)
    if (report.every((r) => r.target.length === 0) || pinned.size === 0) {
        console.log('name coverage: the run read no code or no assertion, which is not a pass')
        process.exit(1)
    }
    for (const r of report) {
        if (r.recorded === undefined || r.recorded === null) {
            console.log(`name coverage: ${r.id} has no recorded value; add one to NAME_COVERAGE_RECORDED`)
            process.exit(1)
        }
        if (r.missing.length > r.recorded) {
            console.log(
                `name coverage: ${r.id} grew by ${r.missing.length - r.recorded} past the ${r.recorded}`
                    + ' this file records: a case that pinned its diagnostic stopped pinning it, or a'
                    + ` ${r.id} code was added with no case of its own. Fix that case, or add one and`
                    + ' lower the record in the same commit, with the reason the number moved.'
            )
            process.exit(1)
        }
    }
    process.exit(0)
}

// ---- whether a case reads the message a code prints -------------------------------------------
// The other three counts ask whether a code exists, is raised, and is named by a case. None of them
// reads the sentence the user sees, and a sentence nobody has ever read is broken as often as not:
// `PassBoundaryNodes` printed "... whose graph has no graph 1 of it has no exit node ..." and
// `PassBoundaryPorts` printed the graph where the node belonged, both from the day they were written
// until a case made them print. So this asks a fifth question, of each code: does some test's
// expected output contain a literal run of the code's own message?
//
// The comparison is against the registry's message with its placeholders as separators: only the
// text between `{0}`, `{1}` ... is fixed, and a run of at least `TEXT_ASSERTED_RUN` characters of it
// has to appear in a needle of a test that pins that code. A shorter template has no fixed run to
// compare and counts as not asserted -- there is nothing in it a reader could have read wrong.
//
// What this cannot see is the arguments: a template whose slots are filled with the wrong values
// (`{1}` given the whole sentence) still matches a needle that quotes the template's fixed text. That
// class was caught by the plan cases that run the program, which is why they exist; this check is for
// the sentence itself, which nothing else reads.
const TEXT_ASSERTED_RUN = 12

// 136 -> 135: `CaptureAfterRecursiveCall` (0x0000D2) is retired, and the one case that quoted its
// sentence, `compile.module_load/load.recursive_late_local_var`, is a case that runs.
const TEXT_COVERAGE_RECORDED = new Map([
    ['semantic', 135],
    ['internal', 0],
    ['lexical', 3],
    ['syntax', 14],
    ['runtime', 27],
])

if (mode === '--text-coverage' || mode === '--text-coverage-check') {
    const entries = catalogEntries(records)
    const sectionOf = new Map(entries.map((e) => [e.name, e.type]))
    const plans = walk(path.join(root, 'test', 'plans'), (f) => f.endsWith('.plan.toml'))
    // Code -> the needles of the tests that pin it.
    const needleOf = new Map()
    const addNeedles = (keys, needles) => {
        if (needles.length === 0) return
        for (const key of keys) {
            if (!needleOf.has(key)) needleOf.set(key, [])
            needleOf.get(key).push(needles.join('\n'))
        }
    }
    for (const file of plans) {
        const whole = fs
            .readFileSync(file, 'utf8')
            .replace(/^\s*#.*$/gm, '')
            .replace(/desc\s*=\s*"""([\s\S]*?)"""/g, '')
            .replace(/^\s*desc\s*=.*$/gm, '')
        for (const block of whole.split(/\[\[tests\]\]/).slice(1)) {
            const pins = new Set()
            for (const m of block.matchAll(/expect_diagnostic_name\s*=\s*["']([A-Za-z]+)::([A-Za-z]+)["']/g))
                pins.add(`${m[1]}::${m[2]}`)
            for (const m of block.matchAll(/expect_diagnostic_code\s*=\s*["']?(0[xX][0-9A-Fa-f]{8})["']?/g))
                pins.add(m[1].toLowerCase())
            for (const m of block.matchAll(/\b([A-Za-z]+Diag)::([A-Za-z0-9_]+)/g)) pins.add(`${m[1]}::${m[2]}`)
            for (const [name, section] of sectionOf) {
                if (block.includes(name)) pins.add(`${section}::${name}`)
            }
            if (pins.size === 0) continue
            const needles = []
            // One level of brackets is allowed inside the list: a needle is often a fragment of a
            // printed value, and 'f64[...]' or '[0, 3, 6, 9]' ends the match early when the list is
            // read up to the first ']'.
            for (const m of block.matchAll(
                /expect_(?:output|stdout|stderr)_contains\s*=\s*\[((?:[^\[\]]|\[[^\[\]]*\])*)\]/g
            )) {
                for (const s of m[1].matchAll(/"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'/g)) {
                    needles.push(s[1] ?? s[2])
                }
            }
            // A snapshot compares a whole report, so its golden file is expected output too -- and
            // the name in it is what pins the code, since the plan block itself may name none.
            for (const g of block.matchAll(/^\s*golden\s*=\s*["']([^"']+)["']/gm)) {
                const golden = path.resolve(path.dirname(file), g[1])
                if (!fs.existsSync(golden)) continue
                const body = fs.readFileSync(golden, 'utf8')
                needles.push(body)
                for (const m of body.matchAll(/\b([A-Za-z]+Diag)::([A-Za-z0-9_]+)/g)) {
                    pins.add(`${m[1]}::${m[2]}`)
                }
            }
            if (pins.size === 0) continue
            addNeedles(pins, needles)
        }
    }
    // The longest fixed run of a message: the text between its placeholders, most specific first.
    const fixedRuns = (message) =>
        message
            .split(/\{\d+\}/)
            .map((s) => s.trim())
            .filter((s) => s.length >= TEXT_ASSERTED_RUN)
            .sort((a, b) => b.length - a.length)
    const report = SECTIONS.filter((s) => sectionFilter === null || s.id === sectionFilter).map((s) => {
        const all = entries.filter((e) => e.sectionId === s.id && !NO_POSITIVE_CASE.has(e.fullName))
        const reading = all.filter((e) => {
            const runs = fixedRuns(e.message)
            if (runs.length === 0) return false
            const seen = [
                ...(needleOf.get(e.fullName) ?? []),
                ...(needleOf.get(hex8(e.code).toLowerCase()) ?? []),
            ]
            return seen.some((text) => runs.some((run) => text.includes(run)))
        })
        return { id: s.id, all, reading, recorded: TEXT_COVERAGE_RECORDED.get(s.id) }
    })
    if (report.length === 0) {
        console.log(`text coverage: no section named '${sectionFilter}'`)
        process.exit(2)
    }
    for (const [key, why] of NO_POSITIVE_CASE) {
        console.log(`  excepted: ${key} -- ${why}`)
    }
    for (const r of report) {
        console.log(
            `${r.id} codes whose message text a case asserts: ${r.reading.length} of ${r.all.length}`
                + ` (recorded ${r.recorded})`
        )
        for (const e of r.all) {
            const runs = fixedRuns(e.message)
            if (runs.length === 0 || r.reading.includes(e)) continue
            const why = runs.length === 0 ? 'no fixed text' : `no needle has "${runs[0]}"`
            console.log(`  ${hex8(e.code)}  ${e.fullName}: ${why}`)
        }
    }
    if (mode === '--text-coverage') process.exit(0)
    for (const r of report) {
        if (r.recorded === undefined || r.recorded === null) {
            console.log(`text coverage: ${r.id} has no recorded value; add one to TEXT_COVERAGE_RECORDED`)
            process.exit(1)
        }
        if (r.reading.length < r.recorded) {
            console.log(
                `text coverage: ${r.id} fell from ${r.recorded} to ${r.reading.length}: a case's`
                    + ' expected output stopped quoting the message of a code it pins, or the message'
                    + ' changed and no case followed it. Read the sentence, then make the case assert'
                    + ' it -- or lower the record in the commit that lowers it, and say why.'
            )
            process.exit(1)
        }
    }
    process.exit(0)
}

// ---- every registered code has a producer ------------------------------------------------------
// A diagnostic nobody constructs is either a path that should refuse and does not, or a row that
// outlived its last use. Either way the registry is claiming something about the compiler that the
// compiler does not do, and the audit entry "every registered diagnostic code has a producer" is
// the rule this holds. `FeatureNotSupported` was such a row for a month: after the generator
// refusal retired nothing constructed it, and no test could see that, because a code
// with no producer is also a code no case can pin.
//
// A producer is an occurrence of the name in code -- src, include, modules -- with comments and the
// message table left out. Not the `.of(...)` shape alone: a code can be chosen by a ternary inside
// the call (`of(cond ? SemanticDiag::A : SemanticDiag::B)`) or returned by a helper that picks one
// (`return SemanticDiag::NotDifferentiable`) and constructed by its caller, and both are producers.
if (mode === '--no-producer' || mode === '--no-producer-check') {
    const entries = catalogEntries(records)
    const produced = producedNames(root)
    const report = SECTIONS.filter((s) => sectionFilter === null || s.id === sectionFilter).map((s) => {
        const all = entries.filter((e) => e.sectionId === s.id)
        const dead = all.filter((e) => !produced.has(e.fullName))
        return { id: s.id, all, dead, recorded: NO_PRODUCER_RECORDED.get(s.id) }
    })
    if (report.length === 0) {
        console.log(`no producer: no section named '${sectionFilter}'`)
        process.exit(2)
    }
    for (const r of report) {
        console.log(
            `${r.id} codes no code constructs: ${r.dead.length} of ${r.all.length}`
                + ` (recorded ${r.recorded})`
        )
        for (const e of r.dead) console.log(`  ${hex8(e.code)}  ${e.fullName}`)
    }
    if (mode === '--no-producer') process.exit(0)
    for (const r of report) {
        if (r.recorded === undefined || r.recorded === null) {
            console.log(`no producer: ${r.id} has no recorded value; add one to NO_PRODUCER_RECORDED`)
            process.exit(1)
        }
        if (r.dead.length > r.recorded) {
            console.log(
                `no producer: ${r.id} grew by ${r.dead.length - r.recorded} past the ${r.recorded} this`
                    + ' file records. A registered code that nothing constructs is either a path that'
                    + ' should refuse and does not, or a row that outlived its last use. Find the path,'
                    + ' or delete the row in the commit that says which it was.'
            )
            process.exit(1)
        }
    }
    process.exit(0)
}

// ---- the gate that replaced the name counter: the registry enumerated, a code asserted by code ---
// P2-19. A code counts only when a plan asserts *it* (`expect_diagnostic_name`,
// `expect_diagnostic_code`, or the same two inside a `verify_script`); free text is not read, because
// free text was what could be pressed. A code no test can provoke is a named exception below, with its
// reason printed. `PINNED_COVERAGE_UNASSERTED` names the codes still standing on prose alone.
const PINNED_COVERAGE_EXCEPTIONS = [
    {
        fullName: 'InternalDiag::UnknownInternalError',
        reason:
            'the compiler reporting that it has no code for a state it reached; no program provokes it,'
            + ' so no case can pin it -- the registry entry exists so the reporter has something to say',
    },
    {
        fullName: 'SemanticDiag::OperatorShapeConflict',
        reason:
            'a shape is stated only from C++ (`Registry::stateShape`, from the kernel\'s own'
            + ' registrations and from a module\'s load), so no program can state one and no case can'
            + ' raise the refusal; `test::oper_shape` reads the registry\'s side of it as the'
            + ' exception it is (its fields and its sentence), and the load that raises it reports'
            + ' the diagnostic, which is why the code is also listed under `NO_POSITIVE_CASE`',
    },
    {
        fullName: 'SemanticDiag::OperatorAccessesUndeclared',
        reason:
            'raised at the load of the built-in module when one of its operators itemizes no accesses;'
            + ' every built-in operator itemizes them now, so a program cannot provoke it -- the load'
            + ' refuses before a program is read, and a case that pinned it would have to register an'
            + ' operator without a declaration, which is the mistake it refuses',
    },
]

// What this gate records is the set of codes no case asserts by code, one line per code with the
// reason it has none. The count is the length of this list: a code that arrives with no case is a
// line to add, and writing the case that was missing is the line to delete, so there is no number
// here to move by hand. Both directions fail the gate, and it names the code rather than a count --
// a count cannot say which code arrived, or which line went stale.
//
// The surface the gate reads is wider than the four forms a plan entry writes: the golden of a
// snapshot, an `expect_output_contains` / `expect_stderr_contains` needle, a `verify_script`
// string and a bare name in a case script all assert a diagnostic. What does not count is a code
// named only in prose -- a `desc`, the header of a test pass, a needle that matches a message
// without naming the code -- because prose is what could be pressed, and a code that stands only
// there is a case to write or a line here with the reason none can.
const PINNED_COVERAGE_UNASSERTED = [
    {
        fullName: 'SemanticDiag::NativeDeclarationOverlap',
        reason:
            'named in the `desc` of a plan and in no assertion: two declarations of one kernel name'
            + ' whose conditions exclude each other are overloads, and the case that says so does'
            + ' not pin the refusal the code names',
    },
    {
        fullName: 'SemanticDiag::OperatorSignatureUnresolved',
        reason:
            'the type of the value a call the compiler writes itself (`enter` or `cast`) reads or'
            + ' produces is not known where the call is written; the plans about a copy of a binding'
            + ' and about a conversion write values whose types are known, so no case reads that'
            + ' report back by the code -- it is named in the comment of `compile.copy_identity`',
    },
    {
        fullName: 'RuntimeDiag::PassBoundaryResources',
        reason:
            'named in the header of a test pass and mentioned in absence lists'
            + ' (`expect_output_not_contains`): a case expecting a refusal here would have to give a'
            + ' pass the wrong boundary resources on purpose, which is what those clauses keep out of'
            + ' the programs around them',
    },
    {
        fullName: 'RuntimeDiag::FieldNotFound',
        reason:
            'raised from the runtime and named in the comments of the emitters; no case asserts the'
            + ' code, and a program that reads a field a struct does not have is the case to write',
    },
    {
        fullName: 'RuntimeDiag::DeclaredSignatureMismatch',
        reason:
            'named in the `desc` of a plan about the block signature written outside the block, and'
            + ' in no assertion: the case checks the value, not the report',
    },
    {
        fullName: 'SemanticDiag::CacheBodyLoadFailed',
        reason:
            'raised only when a cached unit body passes the checks made before the program exists'
            + ' and then fails to bind into a program (`loadUnitBodies`, called from'
            + ' `src/compile/src/module_source.cpp` and from `encodeOwnProgramRoots`): a body only a damaged'
            + ' or hand-written cache container holds, which no program shapes -- a body that fails'
            + ' the trial load is a cache miss that compiles from source, with nothing reported'
            + ' (`test/tools/unit-cache-readback.test.mjs`)',
    },
    {
        fullName: 'SemanticDiag::ModuleCacheBodyMissing',
        reason:
            'raised when a unit whose declarations were read as facts from its cache record has no'
            + ' body the run can take (`src/compile/src/gir/program.cpp#Builder::buildFrom`): a'
            + ' record that states the declarations and not the body is a damaged or hand-written'
            + ' container -- the cache record is the compiler\'s own data and no program shapes it --'
            + ' and a body that fails its trial load is a cache miss that compiles from source, with'
            + ' nothing reported (`test/tools/unit-cache-readback.test.mjs`)',
    },
    {
        fullName: 'SemanticDiag::UnitOutputOutsideTheTable',
        reason:
            'raised from the check a unit\'s handover makes against the table of constants its'
            + ' output can carry (`src/compile/src/gir/program.cpp#Builder::checkUnitOutput`): a'
            + ' constant of a kind the table does not name is the node that makes it, so one standing'
            + ' in a static area is a defect of the compiler\'s own output, the warning still compiles'
            + ' and runs the program, and no program shapes it -- it is named in the comment of'
            + ' `compile.module_cache_constants`',
    },
]

if (mode === '--pinned-coverage' || mode === '--pinned-coverage-check') {
    const entries = catalogEntries(records)
    const plans = walk(path.join(root, 'test', 'plans'), (f) => f.endsWith('.plan.toml'))
    const asserted = new Set()
    // The assertion surface, as `assertionText` and `mentionsIn` describe it: the plan entries, the
    // golden files they name, the cpp harness's expected output, and the case scripts under
    // `test/cases`. A code counts when one of those texts names it (or its number, through the
    // `code=` form a report prints) and is not prose: a `desc`, a comment and an absence list are
    // taken out before a name is read.
    const read = (text, file) => mentionsIn(file ? assertionText(text, file) : text, asserted)
    for (const file of plans) read(fs.readFileSync(file, 'utf8'), file)
    for (const file of goldenFiles(plans)) read(fs.readFileSync(file, 'utf8'), null)
    for (const file of expectationFiles(root)) read(fs.readFileSync(file, 'utf8'), null)
    for (const file of caseScripts(root)) read(fs.readFileSync(file, 'utf8'), file)
    // A case script may name a diagnostic without its section: `check_refusal(file, "CmlBigConstant",
    // …)` compares the report's name, and `/PassNeedsExtraction/.test(output)` reads it out of the
    // text. Both assert the same identity a section-qualified name does, so a registry name written
    // bare in a case script counts too. Only the case scripts are read this way -- a plan writes the
    // name with its section, and a bare name in a plan's prose is the `desc` this reading drops.
    const byName = new Map(entries.map((entry) => [entry.name, entry.fullName]))
    const bareNames = new RegExp(`\\b(${entries.map((entry) => entry.name).join('|')})\\b`, 'g')
    for (const file of caseScripts(root)) {
        for (const match of assertionText(fs.readFileSync(file, 'utf8'), file).matchAll(bareNames)) {
            asserted.add(byName.get(match[1]))
        }
    }
    const excepted = new Set(PINNED_COVERAGE_EXCEPTIONS.map((e) => e.fullName))
    const missing = entries.filter(
        (e) => !excepted.has(e.fullName) && !asserted.has(e.fullName) && !asserted.has(hex8(e.code).toLowerCase())
    )
    const covered = entries.length - missing.length - excepted.size
    console.log(
        `diagnostic codes a case asserts by code: ${covered} of ${entries.length}`
            + ` (${excepted.size} named exception(s), ${missing.length} with no assertion)`
    )
    for (const e of PINNED_COVERAGE_EXCEPTIONS) console.log(`  excepted ${e.fullName}: ${e.reason}`)
    for (const e of missing) console.log(`  no assertion ${hex8(e.code)}  ${e.fullName}`)
    if (mode === '--pinned-coverage') process.exit(0)
    if (entries.length === 0 || asserted.size === 0) {
        console.log('pinned coverage: the run read no registry entry or no assertion, which is not a pass')
        process.exit(1)
    }
    const recorded = new Map(PINNED_COVERAGE_UNASSERTED.map((entry) => [entry.fullName, entry.reason]))
    const arrived = missing.filter((entry) => !recorded.has(entry.fullName))
    const stale = PINNED_COVERAGE_UNASSERTED.filter(
        (entry) => !missing.some((found) => found.fullName === entry.fullName)
    )
    if (arrived.length > 0 || stale.length > 0) {
        for (const entry of arrived)
            console.log(
                `pinned coverage: ${hex8(entry.code)}  ${entry.fullName} has no case asserting it and`
                    + ` no line in the record: write the case, or the line and its reason`
            )
        for (const entry of stale)
            console.log(
                `pinned coverage: ${entry.fullName} is recorded as unasserted and a case asserts it`
                    + ` now: drop its line in the commit that wrote the case`
            )
        console.log(
            `pinned coverage: ${missing.length} code(s) with no case asserting them,`
                + ` ${PINNED_COVERAGE_UNASSERTED.length} recorded`
        )
        process.exit(1)
    }
    process.exit(0)
}
if (mode === '--pin-examples') {
    const entries = catalogEntries(records)
    const tests = loadTests(root)
    const pins = loadExamplePins(root)
    const before = pins.size
    for (const entry of entries) {
        if (pins.has(entry.fullName)) continue
        const example = exampleFor(entry, tests, root, new Map())
        if (!example) continue
        pins.set(entry.fullName, example.rel)
    }
    const wrote = writeExamplePins(root, pins)
    console.log(
        `pinned ${pins.size - before} example(s), ${pins.size} in all` +
            `${wrote ? `, wrote ${EXAMPLES_REL}` : `, ${EXAMPLES_REL} unchanged`}`
    )
    process.exit(0)
}

if (mode === '--check' || mode === '--verify-doc') {
    const unnumbered = records.filter((r) => r.code === null)
    if (unnumbered.length) {
        fail(
            unnumbered.map(
                (r) =>
                    `${r.section.id}:${r.name} has no number yet; ` +
                    `run \`node scripts/diagnostics-catalog.mjs --write\` to take the next free one`
            )
        )
    }
}

if (mode === '--write' || mode === '--generate') {
    const assignmentProblems = assignNumbers(records)
    if (assignmentProblems.length) fail(assignmentProblems)
}

const emitted = []
for (const section of SECTIONS) {
    emitted.push([headerRel(section), emitHeader(layout, section)])
    emitted.push([tableRel(section), emitTable(layout, section)])
}

if (mode === '--check') {
    const verifyProblems = []
    for (const [rel, text] of emitted) verifyFile(root, rel, text, verifyProblems)
    verifyProblems.push(...stdlibFailKindProblems(root, records))
    if (verifyProblems.length) fail(verifyProblems)
    console.log(
        `diagnostics registry: ${records.length} codes, every one with a name, a message and what it ` +
            `says about an edit (${records.filter((r) => r.fix === 'edit').length} with one, ` +
            `${records.filter((r) => r.fix !== 'edit').length} with a reason), no value used twice, ` +
            `and the emitted headers agree`
    )
    process.exit(0)
}

if (mode === '--write' || mode === '--generate') {
    const wroteRegistry = rewriteRegistry(root, records, lines)
    let wrote = 0
    for (const [rel, text] of emitted) if (writeFile(root, rel, text)) wrote++
    if (mode === '--write') {
        const entries = catalogEntries(records)
        const tests = loadTests(root)
        const pins = loadExamplePins(root)
        // A diagnostic with no pin yet is shown from the search this run makes, and that example is
        // not kept: it can move when a test is added later, until `--pin-examples` writes it down.
        // The pin file is not written here: `--pin-examples` is its only writer, and this run only
        // reads it.
        //
        // The example of a code is the test that names it, so a code that no plan entry names yet
        // gets no pin: run this before the entry is written and the example the page shows stays
        // empty until a later run, which is not a second pass of this script -- the input changed,
        // not the writer. Write the plan entry first, or run `--pin-examples` after it.
        for (const entry of entries) {
            if (pins.has(entry.fullName)) continue
            const found = exampleFor(entry, tests, root, new Map())
            if (found) pins.set(entry.fullName, found.rel)
        }
        const doc = emitDoc(entries, tests, root, pins)
        // A page that names one case while the table names another is refused rather than written:
        // `--write` is what keeps them agreeing, and writing the disagreement down is how it spread.
        if (pinMisses.length) fail(pinMisses)
        if (writeFile(root, DOC_REL, doc)) wrote++
    }
    const assigned = records.filter((r) => r.assigned).length
    console.log(
        `${mode === '--write' ? 'wrote' : 'generated'} src/kernel/diagnostics/registry.tsv${wroteRegistry ? '' : ' (unchanged)'} ` +
            `and ${wrote} file(s); ${assigned} new number(s), ${records.length} codes`
    )
    process.exit(0)
}

if (mode === '--verify-doc') {
    const entries = catalogEntries(records)
    const expected = emitDoc(entries, loadTests(root), root, loadExamplePins(root))
    if (pinMisses.length) fail(pinMisses)
    const problems = []
    verifyFile(root, DOC_REL, expected, problems)
    if (problems.length) fail(problems)
    console.log('docs/diagnostics.md is up to date')
    process.exit(0)
}
