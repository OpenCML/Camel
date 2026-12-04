#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * RQ3-L8, the library rows: per library, the lines of Lang and of C++ under one counter.
 *
 * The paper's `tables/gen/libraries-rows.tex` says "lines of Lang and of C++ per library". The
 * decision-maker's counter for it, in the words it was given in (`CC2027/eval/draft-numbers.md`,
 * which is not on this machine): a line counts when, after removing comments and the contents of
 * string literals, it still holds a non-blank character. That one counter is used for both languages
 * here -- nothing about it is per-language -- and this script does nothing else: it walks
 * `src/stdlib`, counts characters, and never runs a compiler or a clock.
 *
 * What a library is:
 *   - its Lang is `src/stdlib/<lib>.cml` and every `.cml` under `src/stdlib/<lib>/`
 *     (a few libraries keep a `signatures/` tree of their own);
 *   - its C++ is every `.cpp`/`.h`/`.hpp`/`.cc`/`.inl` under `src/stdlib/<lib>/`, plus the C++ that
 *     lives apart from its library under `src/stdlib/std/cxx/<lib>/` (that is where `opt`'s native
 *     side is).
 *
 * Two things a reader cannot check by eye, so the script checks them itself and refuses to write a
 * table when either fails:
 *   - every file under `src/stdlib` is either counted into a library or named as excluded with the
 *     reason, and the two lists add up to `git ls-tree -r <tip> -- src/stdlib`: no file is silently
 *     skipped;
 *   - a library whose count is 0 is named in the run's output, because 0 is likelier a grouping that
 *     did not match than a library of no lines.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/count-library-lines.mjs --out <dir> [--tip <sha>] [--tree <dir>] [--repo <dir>]
 *
 *   --out    where `count-library-lines.csv` and `count-library-lines.meta.json` are written (required)
 *   --tip    the commit measured (default: HEAD of --repo)
 *   --tree   the checkout whose files are read (default: --repo); it must be the tip's tree
 *   --repo   the git repository the file list comes from (default: the repository this script is in)
 *
 * Exit: 0 when the reading was written and reconciles, 1 when it does not, 2 on usage.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import crypto from 'node:crypto'
import { execFileSync } from 'node:child_process'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));

const LANG_EXT = new Set(['.cml'])
const CPP_EXT = new Set(['.cpp', '.h', '.hpp', '.cc', '.inl'])
const STDLIB = 'src/stdlib'

// `--paper-rows`: the five rows the paper's `tables/gen/libraries-rows.tex` carries. A row is made of
// whole libraries (`library`) or of one file inside a library that is mostly something else (`file`), and
// the composition is the decision-maker's default mapping, written into the meta so it can be read back
// and overruled. `alternatives` records the reading that would be taken instead if a row were not a
// composition at all -- the numbers are computed for both, the CSV carries the mapping.
const PAPER_ROWS = [
    {
        label: 'Derivatives',
        english: 'derivatives',
        why: 'autodiff and vjp are the two derivative libraries; jvp is one ruleset inside `rulesets`, which stays one library otherwise',
        parts: [{ library: 'autodiff' }, { library: 'vjp' }, { file: 'src/stdlib/rulesets/jvp.cml' }]
    },
    {
        label: 'Batching',
        english: 'batching',
        why: 'transforms is the batching library; vmap is one ruleset inside `rulesets`',
        parts: [{ library: 'transforms' }, { file: 'src/stdlib/rulesets/vmap.cml' }]
    },
    {
        label: 'Quantization',
        english: 'quantization',
        why: 'int8 is one ruleset inside `rulesets`; the alternative keeps the whole `rulesets` library in this row',
        parts: [{ file: 'src/stdlib/rulesets/int8.cml' }],
        alternatives: [{ what: 'the whole `rulesets` library (the row is not a file-level composition)', select: { library: 'rulesets' } }]
    },
    { label: 'Optimizer', english: 'optimizer', why: 'the opt library', parts: [{ library: 'opt' }] },
    { label: 'ONNX export', english: 'onnx export', why: 'the onnx library', parts: [{ library: 'onnx' }] }
]

const COUNTER =
    'a line counts when, after removing comments (`//` to end of line, `/* ... */`) and the contents ' +
    'of string literals (`"..."`, `\'...\'`), it still holds a non-blank character; blank lines and ' +
    'comment-only lines do not count. One counter for both languages. A `#` is not a comment: in Lang ' +
    '`#op(...)`/`#impl(...)` are directives the compiler reads, and in C++ a `#` line is a ' +
    'preprocessor directive. The archive (`CC2027/eval/draft-numbers.md`) is not on this machine; the ' +
    'counter is taken from the decision-maker\'s sentence, so it is not byte-comparable with the ' +
    'archive\'s numbers until the archive arrives.'

function usage(message) {
    console.error(`count-library-lines: ${message}`)
    console.error('usage: node benchmarks/cc/paper-data/count-library-lines.mjs --out <dir> [--tip <sha>] [--tree <dir>] [--repo <dir>]')
    process.exit(2)
}

function parseArgs(argv) {
    const out = { out: '', tip: '', tree: '', repo: '', paper: false }
    for (let i = 0; i < argv.length; i += 1) {
        const flag = argv[i]
        if (!flag.startsWith('--')) usage(`unexpected argument '${flag}'`)
        if (flag === '--paper-rows') { out.paper = true; continue }
        const value = argv[i + 1]
        if (value === undefined) usage(`${flag} needs a value`)
        i += 1
        switch (flag) {
            case '--out': out.out = value; break
            case '--tip': out.tip = value; break
            case '--tree': out.tree = value; break
            case '--repo': out.repo = value; break
            case '--paper-rows': out.paper = true; break
            default: usage(`unknown flag '${flag}'`)
        }
    }
    if (!out.out) usage('--out is required')
    return out
}

function git(repo, args) {
    return execFileSync('git', ['-C', repo, ...args], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 }).trim()
}

/**
 * The lines of `text` that hold code: strip `//` to end of line, a block comment, and the contents of
 * `"..."`/`'...'` literals; a line counts when a non-blank character remains. The one counter both
 * columns are read with.
 */
function codeLines(text) {
    let code = 0
    let has = false
    let state = 'code'
    let quote = ''
    for (let i = 0; i < text.length; i += 1) {
        const c = text[i]
        const next = i + 1 < text.length ? text[i + 1] : ''
        if (c === '\n') {
            if (has) code += 1
            has = false
            if (state === 'line') state = 'code'
            continue
        }
        if (state === 'code') {
            if (c === '/' && next === '/') { state = 'line'; i += 1; continue }
            if (c === '/' && next === '*') { state = 'block'; i += 1; continue }
            if (c === '"' || c === "'") { state = 'str'; quote = c; has = true; continue }
            if (!/\s/.test(c)) has = true
        } else if (state === 'block') {
            if (c === '*' && next === '/') { state = 'code'; i += 1 }
        } else if (state === 'str') {
            if (c === '\\') { i += 1; continue }
            if (c === quote) state = 'code'
        }
    }
    if (has) code += 1
    return code
}

/** Which library a file under `src/stdlib` belongs to, and which column reads it. */
function classify(rel) {
    const parts = rel.split('/')
    const name = parts[parts.length - 1]
    const ext = path.extname(name).toLowerCase()
    // The native side of a library can live apart, under `std/cxx/<lib>/`.
    if (parts.length > 4 && parts[2] === 'std' && parts[3] === 'cxx') {
        const library = parts[4]
        if (LANG_EXT.has(ext)) return { kind: 'lang', library }
        if (CPP_EXT.has(ext)) return { kind: 'cpp', library }
        return { kind: 'excluded', why: `not a counted source extension (${ext || name})` }
    }
    if (parts.length === 3 && LANG_EXT.has(ext)) return { kind: 'lang', library: name.slice(0, -4) }
    if (parts.length > 3) {
        const library = parts[2]
        if (LANG_EXT.has(ext)) return { kind: 'lang', library }
        if (CPP_EXT.has(ext)) return { kind: 'cpp', library }
        return { kind: 'excluded', why: `not a counted source extension (${ext || name})` }
    }
    return { kind: 'excluded', why: `not a source file this counter reads (${ext || name})` }
}

function sha256(file) {
    return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
}

function main() {
    const args = parseArgs(process.argv.slice(2))
    const repo = args.repo ? path.resolve(args.repo) : path.resolve(here, '..', '..', '..')
    const tip = args.tip || git(repo, ['rev-parse', 'HEAD'])
    const treeDir = path.resolve(args.tree ? args.tree : repo)

    const listed = git(repo, ['ls-tree', '-r', '--name-only', tip, '--', STDLIB]).split('\n').filter(Boolean)
    if (listed.length === 0) {
        console.error(`count-library-lines: ${STDLIB} holds no files at ${tip}; the tip or the path is wrong`)
        process.exit(1)
    }
    const tipTree = git(repo, ['rev-parse', `${tip}^{tree}`])

    const rows = new Map()
    const assignments = []
    const excluded = []
    for (const rel of listed) {
        const what = classify(rel)
        if (what.kind === 'excluded') {
            excluded.push({ path: rel, why: what.why })
            continue
        }
        const abs = path.join(treeDir, ...rel.split('/'))
        if (!fs.existsSync(abs)) {
            console.error(`count-library-lines: ${rel} is in ${tip} but not in ${treeDir}; --tree is not this tip's tree`)
            process.exit(1)
        }
        const lines = codeLines(fs.readFileSync(abs, 'utf8'))
        const row = rows.get(what.library) ?? { library: what.library, lang_files: 0, lang_lines: 0, cpp_files: 0, cpp_lines: 0 }
        if (what.kind === 'lang') {
            row.lang_files += 1
            row.lang_lines += lines
        } else {
            row.cpp_files += 1
            row.cpp_lines += lines
        }
        rows.set(what.library, row)
        assignments.push({ path: rel, library: what.library, side: what.kind, lines })
    }

    // Every file of the tip is either counted or named. A file in neither list is this script's defect.
    const named = new Set([...assignments.map((one) => one.path), ...excluded.map((one) => one.path)])
    const missing = listed.filter((rel) => !named.has(rel))
    const doubled = assignments.length + excluded.length - named.size
    if (missing.length > 0 || doubled !== 0 || named.size !== listed.length) {
        console.error(`count-library-lines: ${assignments.length} counted + ${excluded.length} excluded != ${listed.length} listed`
            + (missing.length > 0 ? `; in neither list: ${missing.join(', ')}` : '')
            + (doubled !== 0 ? `; ${doubled} file(s) in both lists` : ''))
        process.exit(1)
    }
    const lost = listed.filter((rel) => {
        const abs = path.join(treeDir, ...rel.split('/'))
        return classify(rel).kind !== 'excluded' && !fs.existsSync(abs)
    })
    if (lost.length > 0) {
        console.error(`count-library-lines: ${lost.length} counted file(s) do not exist in ${treeDir}: ${lost.join(', ')}`)
        process.exit(1)
    }

    const libraryRows = [...rows.values()].sort((a, b) =>
        b.lang_lines - a.lang_lines || b.cpp_lines - a.cpp_lines || a.library.localeCompare(b.library))
    const zero = libraryRows.filter((row) => row.lang_lines === 0 && row.cpp_lines === 0).map((row) => row.library)
    const libraryTotals = libraryRows.reduce((sum, row) => ({
        lang_files: sum.lang_files + row.lang_files,
        lang_lines: sum.lang_lines + row.lang_lines,
        cpp_files: sum.cpp_files + row.cpp_files,
        cpp_lines: sum.cpp_lines + row.cpp_lines,
    }), { lang_files: 0, lang_lines: 0, cpp_files: 0, cpp_lines: 0 })

    // `--paper-rows` replaces the 48 library rows with the five rows the paper's table carries. Each row is
    // the sum of the files its parts select, and no file may land in two rows: a double count would make
    // the five rows add up to more than the tree, which the check below would catch anyway.
    let csvRows = libraryRows.map((row) => ({ name: row.library, ...row }))
    let paper = null
    if (args.paper) {
        const byPath = new Map(assignments.map((one) => [one.path, one]))
        const used = new Set()
        const selectAlt = (select) => assignments.filter((one) => (select.library ? one.library === select.library : one.path === select.file))
        paper = PAPER_ROWS.map((def) => {
            const files = []
            for (const part of def.parts) {
                const selected = part.file
                    ? [byPath.get(part.file)].filter(Boolean)
                    : assignments.filter((one) => one.library === part.library)
                if (selected.length === 0) {
                    console.error(`count-library-lines: paper row '${def.label}' selects no file: ${part.file ?? `library '${part.library}'`}`)
                    process.exit(1)
                }
                for (const one of selected) {
                    if (used.has(one.path)) {
                        console.error(`count-library-lines: ${one.path} lands in two paper rows; the five rows would double count`)
                        process.exit(1)
                    }
                    used.add(one.path)
                    files.push(one)
                }
            }
            const lang = files.filter((one) => one.side === 'lang')
            const cpp = files.filter((one) => one.side === 'cpp')
            const sum = (list) => list.reduce((total, one) => total + one.lines, 0)
            const row = {
                label: def.label,
                english: def.english,
                why: def.why,
                parts: def.parts.map((part) => part.file ?? `library ${part.library}`),
                lang_files: lang.length,
                lang_lines: sum(lang),
                cpp_files: cpp.length,
                cpp_lines: sum(cpp),
                composition: files.map((one) => ({ path: one.path, library: one.library, side: one.side, lines: one.lines }))
            }
            if (def.alternatives) {
                row.alternatives = def.alternatives.map((alternative) => {
                    const list = selectAlt(alternative.select)
                    const altLang = list.filter((one) => one.side === 'lang')
                    const altCpp = list.filter((one) => one.side === 'cpp')
                    return {
                        what: alternative.what,
                        lang_files: altLang.length,
                        lang_lines: sum(altLang),
                        cpp_files: altCpp.length,
                        cpp_lines: sum(altCpp),
                        composition: list.map((one) => ({ path: one.path, side: one.side, lines: one.lines }))
                    }
                })
            }
            return row
        })
        if (paper.reduce((total, row) => total + row.lang_lines, 0) > libraryTotals.lang_lines
            || paper.reduce((total, row) => total + row.cpp_lines, 0) > libraryTotals.cpp_lines) {
            console.error('count-library-lines: the five paper rows add up to more than the tree; a file is counted twice')
            process.exit(1)
        }
        csvRows = paper.map((row) => ({
            name: row.label, lang_files: row.lang_files, lang_lines: row.lang_lines, cpp_files: row.cpp_files, cpp_lines: row.cpp_lines
        }))
    }

    const header = ['library', 'lang_files', 'lang_lines', 'cpp_files', 'cpp_lines']
    const csv = [header.join(',')]
    for (const row of csvRows) {
        csv.push([row.name, row.lang_files, row.lang_lines, row.cpp_files, row.cpp_lines].join(','))
    }

    fs.mkdirSync(args.out, { recursive: true })
    const baseName = args.paper ? 'count-library-lines-paper' : 'count-library-lines'
    const csvPath = path.join(args.out, `${baseName}.csv`)
    fs.writeFileSync(csvPath, `${csv.join('\n')}\n`)

    const scriptPath = fileURLToPath(import.meta.url)
    const meta = {
        reading: 'RQ3-L8',
        what: 'lines of Lang and of C++, per library, one counter',
        counted_at: new Date().toISOString(),
        tip,
        tree: tipTree,
        tree_dir: treeDir,
        tree_clean: git(repo, ['status', '--porcelain']).length === 0,
        repo,
        counter: COUNTER,
        archive: {
            looked_for: 'CC2027/eval/draft-numbers.md (the archive copy of how the original numbers were counted)',
            present_on_this_machine: false,
            note: 'the archive is not on this machine, so the counter is the decision-maker sentence as given; '
                + 'these numbers are not byte-comparable with the archive\'s until the archive arrives',
        },
        libraries: {
            lang: 'src/stdlib/<lib>.cml and every .cml under src/stdlib/<lib>/',
            cpp: 'every .cpp/.h/.hpp/.cc/.inl under src/stdlib/<lib>/, plus src/stdlib/std/cxx/<lib>/',
        },
        files: {
            listed_under_src_stdlib: listed.length,
            counted: assignments.length,
            excluded: excluded.length,
            counted_lang: assignments.filter((one) => one.side === 'lang').length,
            counted_cpp: assignments.filter((one) => one.side === 'cpp').length,
            excluded_by_reason: [...new Set(excluded.map((one) => one.why))].sort().map((why) => ({
                why,
                count: excluded.filter((one) => one.why === why).length,
                examples: excluded.filter((one) => one.why === why).slice(0, 5).map((one) => one.path),
            })),
        },
        table: args.paper ? `the five paper rows: ${paper.map((row) => row.label).join(" / ")}` : `one row per library: ${libraryRows.length} rows`,
        libraries_in_table: args.paper ? paper.length : libraryRows.length,
        zero_line_libraries: zero,
        totals: libraryTotals,
        note_48_libraries: args.paper
            ? {
                lang_files: libraryTotals.lang_files,
                lang_lines: libraryTotals.lang_lines,
                cpp_files: libraryTotals.cpp_files,
                cpp_lines: libraryTotals.cpp_lines,
                note: `the whole src/stdlib tree counts ${libraryTotals.lang_lines} Lang lines in ${libraryTotals.lang_files} files and ${libraryTotals.cpp_lines} C++ lines in ${libraryTotals.cpp_files} files across ${libraryRows.length} libraries; the five paper rows are a subset of it (${paper.reduce((total, row) => total + row.lang_lines, 0)} and ${paper.reduce((total, row) => total + row.cpp_lines, 0)}), and this note is not a CSV row`
            }
            : null,
        paper_rows: paper,
        assignments: assignments.map((one) => ({ path: one.path, library: one.library, side: one.side, lines: one.lines })),
        excluded_files: excluded,
        script: {
            path: 'benchmarks/cc/paper-data/count-library-lines.mjs',
            sha256: sha256(scriptPath),
        },
        machine: {
            platform: process.platform,
            release: os.release(),
            arch: os.arch(),
            cpu: os.cpus()[0] ? os.cpus()[0].model : 'unknown',
            cpus: os.cpus().length,
            node: process.version,
            host: os.hostname(),
        },
        command: `node benchmarks/cc/paper-data/count-library-lines.mjs --out ${args.out} --tip ${tip} --tree ${treeDir} --repo ${repo}`,
        tools: 'node only: no third-party parser, no compiler, no clock',
    }
    const metaPath = path.join(args.out, `${baseName}.meta.json`)
    fs.writeFileSync(metaPath, `${JSON.stringify(meta, null, 2)}\n`)

    const pad = (text, width) => {
        const text_ = String(text)
        // A CJK row label is two columns wide per character; pad by display width so the table lines up.
        const width_ = [...text_].reduce((sum, ch) => sum + (/[\u4e00-\u9fff]/.test(ch) ? 2 : 1), 0)
        return ' '.repeat(Math.max(0, width - width_)) + text_
    }
    console.log(`${'library'.padEnd(14)}${pad('lang_files', 11)}${pad('lang_lines', 11)}${pad('cpp_files', 10)}${pad('cpp_lines', 10)}`)
    const shown = args.paper ? csvRows : csvRows.slice(0, 12)
    for (const row of shown) {
        console.log(`${pad(row.name, 14)}${pad(row.lang_files, 11)}${pad(row.lang_lines, 11)}${pad(row.cpp_files, 10)}${pad(row.cpp_lines, 10)}`)
    }
    if (!args.paper && csvRows.length > 12) console.log(`(top 12 of ${csvRows.length} rows; the CSV has every row)`)
    console.log(`${`${args.paper ? 'whole tree' : 'ALL'}`.padEnd(14)}${pad(libraryTotals.lang_files, 11)}${pad(libraryTotals.lang_lines, 11)}${pad(libraryTotals.cpp_files, 10)}${pad(libraryTotals.cpp_lines, 10)}`)
    if (args.paper) {
        console.log(`count-library-lines: note (not a CSV row): the whole tree is ${libraryTotals.lang_lines} Lang lines in ${libraryTotals.lang_files} files and ${libraryTotals.cpp_lines} C++ lines in ${libraryTotals.cpp_files} files, across ${libraryRows.length} libraries`)
    }
    if (zero.length > 0) {
        console.log(`count-library-lines: ${zero.length} library(ies) count 0 lines -- check the grouping: ${zero.join(', ')}`)
    } else {
        console.log('count-library-lines: no library counts 0 lines')
    }
    console.log(`count-library-lines: ${assignments.length} file(s) counted, ${excluded.length} excluded, ${listed.length} listed under ${STDLIB} at ${tip.slice(0, 12)}`)
    console.log(`count-library-lines: ${csvPath}`)
    console.log(`count-library-lines: ${metaPath}`)
}

main()