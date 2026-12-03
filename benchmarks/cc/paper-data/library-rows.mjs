#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * RQ3-L8, the library rows: per library, the lines of Lang and of C++.
 *
 * The paper's `tables/gen/libraries-rows.tex` says "lines of Lang and of C++ per library", and the
 * reading spec leaves the instrument "to come". This is that instrument, and it is deliberately thin:
 * it walks `src/stdlib` only, counts characters, and never runs a compiler or a clock.
 *
 * What a library is here:
 *   - its Lang is `src/stdlib/<lib>.cml` and every `.cml` under `src/stdlib/<lib>/`
 *     (a few libraries keep a `signatures/` tree of their own);
 *   - its C++ is every `.cpp`/`.h`/`.hpp`/`.cc`/`.inl` under `src/stdlib/<lib>/`, plus the C++ that
 *     lives apart from its library under `src/stdlib/std/cxx/<lib>/` (that is where `opt`'s native
 *     side is).
 * Every other file under `src/stdlib` is listed in the meta as excluded, with the reason, so the
 * counted files and the excluded ones add up to the exact `git ls-tree -r <tip> -- src/stdlib` list:
 * a file that is neither counted nor named is a defect of this script, and it exits non-zero saying so.
 *
 * Two readings per side, because the paper asks for lines and a reader will ask which lines:
 *   `*_lines_total`       every line the file has (a final newline does not make a line of its own)
 *   `*_lines_code`        a line counts when, after removing comments and the contents of string
 *                         literals, a non-blank character remains -- blank and comment-only lines do
 *                         not count. `//` and `/* ... *​/` are the comment forms of both languages.
 *                         A `#` is NOT a comment: in Lang `#op(...)`/`#impl(...)` are directives that
 *                         the compiler reads, and in C++ a `#` line is a preprocessor directive.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/library-rows.mjs --out <dir> [--tip <sha>] [--tree <dir>] [--repo <dir>]
 *
 *   --out    where `library-rows.csv` and `library-rows.meta.json` are written (required)
 *   --tip    the commit measured (default: HEAD of --repo)
 *   --tree   the checkout whose files are read (default: --repo); it must be the tip's tree
 *   --repo   the git repository the file list comes from (default: the repository this script is in)
 *
 * Exit: 0 when the reading was written and the counts reconcile, 1 when they do not, 2 on usage.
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

function usage(message) {
    console.error(`library-rows: ${message}`)
    console.error('usage: node benchmarks/cc/paper-data/library-rows.mjs --out <dir> [--tip <sha>] [--tree <dir>] [--repo <dir>]')
    process.exit(2)
}

function parseArgs(argv) {
    const out = { out: '', tip: '', tree: '', repo: '' }
    for (let i = 0; i < argv.length; i += 1) {
        const flag = argv[i]
        const value = argv[i + 1]
        if (!flag.startsWith('--')) usage(`unexpected argument '${flag}'`)
        if (value === undefined) usage(`${flag} needs a value`)
        i += 1
        switch (flag) {
            case '--out': out.out = value; break
            case '--tip': out.tip = value; break
            case '--tree': out.tree = value; break
            case '--repo': out.repo = value; break
            default: usage(`unknown flag '${flag}'`)
        }
    }
    if (!out.out) usage('--out is required')
    return out
}

function git(repo, args) {
    return execFileSync('git', ['-C', repo, ...args], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 }) .trim()
}

/**
 * The lines of `text` that hold code, by one counter for both languages: strip `//` to end of line,
 * `/* ... *​/`, and the contents of `"..."`/`'...'` literals; a line counts when a non-blank character
 * remains. Returns { total, code }.
 */
function countLines(text) {
    const total = text.length === 0 ? 0 : text.split('\n').length - (text.endsWith('\n') ? 1 : 0)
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
        } else if (state === 'line') {
            // nothing: the newline above closes it
        } else if (state === 'block') {
            if (c === '*' && next === '/') { state = 'code'; i += 1 }
        } else if (state === 'str') {
            if (c === '\\') { i += 1; continue }
            if (c === quote) state = 'code'
        }
    }
    if (has) code += 1
    return { total, code }
}

/** Which library a file under `src/stdlib` belongs to, and which counter reads it. */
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
        console.error(`library-rows: ${STDLIB} holds no files at ${tip}; the tip or the path is wrong`)
        process.exit(1)
    }
    const tipTree = git(repo, ['rev-parse', `${tip}^{tree}`])

    const rows = new Map()
    const excluded = []
    const counted = []
    for (const rel of listed) {
        const what = classify(rel)
        const abs = path.join(treeDir, ...rel.split('/'))
        if (what.kind === 'excluded') {
            excluded.push({ path: rel, why: what.why })
            continue
        }
        if (!fs.existsSync(abs)) {
            console.error(`library-rows: ${rel} is in ${tip} but not in ${treeDir}; --tree is not this tip's tree`)
            process.exit(1)
        }
        const { total, code } = countLines(fs.readFileSync(abs, 'utf8'))
        const row = rows.get(what.library) ?? {
            library: what.library, lang_files: 0, cpp_files: 0,
            lang_lines_total: 0, lang_lines_code: 0, cpp_lines_total: 0, cpp_lines_code: 0,
        }
        if (what.kind === 'lang') {
            row.lang_files += 1
            row.lang_lines_total += total
            row.lang_lines_code += code
        } else {
            row.cpp_files += 1
            row.cpp_lines_total += total
            row.cpp_lines_code += code
        }
        rows.set(what.library, row)
        counted.push(rel)
    }

    // Every file of the tip is either counted or named: a file that is neither is this script's defect.
    if (counted.length + excluded.length !== listed.length) {
        console.error(`library-rows: ${counted.length} counted + ${excluded.length} excluded != ${listed.length} listed`)
        process.exit(1)
    }
    const seen = new Set([...counted, ...excluded.map((one) => one.path)])
    const missing = listed.filter((rel) => !seen.has(rel))
    if (missing.length > 0) {
        console.error(`library-rows: ${missing.length} file(s) of ${tip} are in neither list: ${missing.join(', ')}`)
        process.exit(1)
    }

    const outRows = [...rows.values()].sort((a, b) =>
        b.lang_lines_code - a.lang_lines_code || a.library.localeCompare(b.library))

    const header = ['library', 'lang_lines_total', 'lang_lines_code', 'cpp_lines_total', 'cpp_lines_code', 'cpp_files', 'lang_files']
    const csv = [header.join(',')]
    for (const row of outRows) {
        csv.push([row.library, row.lang_lines_total, row.lang_lines_code, row.cpp_lines_total, row.cpp_lines_code, row.cpp_files, row.lang_files].join(','))
    }
    // A totals row is derived, and says so in its name: it is not a library.
    const totals = outRows.reduce((sum, row) => ({
        lang_lines_total: sum.lang_lines_total + row.lang_lines_total,
        lang_lines_code: sum.lang_lines_code + row.lang_lines_code,
        cpp_lines_total: sum.cpp_lines_total + row.cpp_lines_total,
        cpp_lines_code: sum.cpp_lines_code + row.cpp_lines_code,
        cpp_files: sum.cpp_files + row.cpp_files,
        lang_files: sum.lang_files + row.lang_files,
    }), { lang_lines_total: 0, lang_lines_code: 0, cpp_lines_total: 0, cpp_lines_code: 0, cpp_files: 0, lang_files: 0 })
    csv.push(['ALL (' + outRows.length + ' libraries)', totals.lang_lines_total, totals.lang_lines_code, totals.cpp_lines_total, totals.cpp_lines_code, totals.cpp_files, totals.lang_files].join(','))

    fs.mkdirSync(args.out, { recursive: true })
    const csvPath = path.join(args.out, 'library-rows.csv')
    fs.writeFileSync(csvPath, `${csv.join('\n')}\n`)

    const scriptPath = fileURLToPath(import.meta.url)
    const meta = {
        reading: 'RQ3-L8',
        what: 'lines of Lang and of C++ per library',
        counted_at: new Date().toISOString(),
        tip,
        tree: tipTree,
        tree_dir: treeDir,
        tree_clean: git(repo, ['status', '--porcelain']).length === 0,
        repo,
        counter:
            'total = the lines the file has (a final newline makes no extra line); code = a line that, after removing // and /* */ comments and the contents of string literals, still has a non-blank character. A # is not a comment: in Lang #op(...)/#impl(...) are directives, in C++ a # line is a preprocessor directive.',
        libraries: {
            lang: 'src/stdlib/<lib>.cml and every .cml under src/stdlib/<lib>/',
            cpp: 'every .cpp/.h/.hpp/.cc/.inl under src/stdlib/<lib>/, plus src/stdlib/std/cxx/<lib>/',
        },
        files: {
            listed_under_src_stdlib: listed.length,
            counted: counted.length,
            excluded: excluded.length,
            counted_lang: counted.filter((rel) => classify(rel).kind === 'lang').length,
            counted_cpp: counted.filter((rel) => classify(rel).kind === 'cpp').length,
            excluded_by_reason: [...new Set(excluded.map((one) => one.why))].sort().map((why) => ({
                why,
                count: excluded.filter((one) => one.why === why).length,
                examples: excluded.filter((one) => one.why === why).slice(0, 5).map((one) => one.path),
            })),
        },
        totals,
        script: {
            path: 'benchmarks/cc/paper-data/library-rows.mjs',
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
        command: `node benchmarks/cc/paper-data/library-rows.mjs --out ${args.out} --tip ${tip} --tree ${treeDir} --repo ${repo}`,
        tools: 'node only: no third-party parser, no compiler, no clock',
    }
    const metaPath = path.join(args.out, 'library-rows.meta.json')
    fs.writeFileSync(metaPath, `${JSON.stringify(meta, null, 2)}\n`)

    const pad = (text, width) => String(text).padStart(width)
    console.log(`${'library'.padEnd(14)}${pad('lang_total', 11)}${pad('lang_code', 10)}${pad('cpp_total', 10)}${pad('cpp_code', 9)}${pad('cpp_files', 10)}${pad('lang_files', 11)}`)
    for (const row of outRows.slice(0, 12)) {
        console.log(`${row.library.padEnd(14)}${pad(row.lang_lines_total, 11)}${pad(row.lang_lines_code, 10)}${pad(row.cpp_lines_total, 10)}${pad(row.cpp_lines_code, 9)}${pad(row.cpp_files, 10)}${pad(row.lang_files, 11)}`)
    }
    if (outRows.length > 12) console.log(`(top 12 of ${outRows.length} rows; the CSV has every row)`)
    console.log(`${'ALL'.padEnd(14)}${pad(totals.lang_lines_total, 11)}${pad(totals.lang_lines_code, 10)}${pad(totals.cpp_lines_total, 10)}${pad(totals.cpp_lines_code, 9)}${pad(totals.cpp_files, 10)}${pad(totals.lang_files, 11)}`)
    console.log(`library-rows: ${counted.length} file(s) counted, ${excluded.length} excluded, ${listed.length} listed under ${STDLIB} at ${tip.slice(0, 12)}`)
    console.log(`library-rows: ${csvPath}`)
    console.log(`library-rows: ${metaPath}`)
}

main()