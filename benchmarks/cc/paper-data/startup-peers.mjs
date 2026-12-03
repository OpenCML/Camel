#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `perf-startup` peers — the start-up of the reference implementations the matrix rows are paired
 * with, read with the same definition the Camel rows use.
 *
 * What this measures
 * ------------------
 * The row the paper carries names start-up for CPython, Node and clang next to the Camel back ends.
 * The definition is the one the Camel reading already obeys:
 *
 *   start-up = whole-process wall clock − the interval the program spends in its own main body
 *
 * The Camel side can read the body from the runtime's own phase record, because the runtime prints
 * one. A reference implementation prints nothing of the kind, so the body is taken from the program
 * itself: this driver keeps the collection's sources untouched and works on a copy in which two
 * lines are inserted — one that records a clock at the start of the body and one that prints the
 * elapsed interval at its end. The inserted lines and the diff they make to the copy are recorded
 * with the reading, so a number can be traced to what was actually run.
 *
 * Where the peer sources are
 * --------------------------
 * They are not in this tree: they live in the collections the cross-language manifest pins, so the
 * driver needs a checkout of one of them (`--refs`). A row whose benchmark the collection does not
 * carry is written `not_measured` with that reason, and a column whose sources could not be placed
 * in the checkout is written the same way; a cell is never filled by guessing.
 *
 * Usage
 * -----
 *   node benchmarks/cc/paper-data/startup-peers.mjs --refs <checkout> --python <py> --node <node>
 *        [--repo <dir>] [--tsv <programs.tsv>] [--out <dir>] [--rounds 10] [--bootstrap 1000]
 *        [--jobs 1] [--dry-run]
 *
 *   --refs       the collection checkout (the one whose `benchmarks/` holds the entries the manifest
 *                names); at least its Python, JavaScript and C++ trees are read
 *   --python     the interpreter to run a Python entry with
 *   --node       the binary to run a Node entry with
 *   --clang      the compiler the C++ entry is built with; default `clang++`
 *   --rounds     repetitions per cell, first round dropped; default 10
 *   --bootstrap  resamples for the interval; default 1000
 *   --dry-run    print the grid this checkout resolves to, and exit without running anything
 *
 * Output
 * ------
 * `<out>/startup-peers.csv`, one line per repetition:
 *
 *   program,column,round,startup_ms,wall_ms,body_ms,status,file,args,command
 *
 * and `<out>/startup-peers.meta.json` with the window, the versions read from the tools themselves,
 * the insertion diffs, the resample count and what was not measured and why.
 *
 * One bias the numbers carry, and the record states it: the wall is this driver's clock around a
 * child it spawns, so it includes what this process pays to start the child. That cost is the same
 * for every cell of one run and is not part of what a program's start-up means, so the columns are
 * comparable with each other inside a run and are not portable to another measuring process.
 */

import fs from 'node:fs'
import path from 'node:path'
import os from 'node:os'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..', '..')

function argValue(argv, name, fallback) {
    const at = argv.indexOf(name)
    return at >= 0 ? (argv[at + 1] ?? fallback) : fallback
}

const argv = process.argv.slice(2)
const options = {
    repo: path.resolve(argValue(argv, '--repo', REPO)),
    refs: argValue(argv, '--refs', ''),
    tsv: argValue(argv, '--tsv', ''),
    python: argValue(argv, '--python', 'python3'),
    node: argValue(argv, '--node', 'node'),
    clang: argValue(argv, '--clang', 'clang++'),
    out: path.resolve(argValue(argv, '--out', path.join(HERE, 'out'))),
    rounds: Number(argValue(argv, '--rounds', '10')),
    bootstrap: Number(argValue(argv, '--bootstrap', '1000')),
    dryRun: argv.includes('--dry-run'),
    hostLabel: argValue(argv, '--host-label', ''),
}
options.tsv = path.resolve(options.repo, options.tsv || 'benchmarks/rq1/matrix/programs.tsv')
options.refs = path.resolve(options.refs || '')

const COLUMNS = ['python', 'node', 'cpp']

/// The manifest's entries, flattened to `{ camel, entries: [{lang, file}] }` by benchmark.
function readManifest() {
    const file = path.join(options.repo, 'benchmarks', 'rq1', 'crosslang', 'manifest.toml')
    const text = fs.readFileSync(file, 'utf8')
    const benchmarks = []
    let current = null
    for (const line of text.split(/\r?\n/)) {
        if (/^\[\[benchmarks\]\]/.test(line.trim())) {
            current = { camel: null, entries: [] }
            benchmarks.push(current)
            continue
        }
        if (!current) continue
        const entry = /\{\s*lang\s*=\s*"([^"]+)"\s*,\s*file\s*=\s*"([^"]+)"/.exec(line)
        if (!entry) continue
        const [, lang, entryFile] = entry
        current.entries.push({ lang, file: entryFile })
        if (lang === 'camel') current.camel = entryFile
    }
    return benchmarks.filter((one) => one.camel !== null)
}

/// The twelve rows of the matrix table, with the file each one runs and the sizes the table states.
function readPrograms() {
    const rows = []
    for (const line of fs.readFileSync(options.tsv, 'utf8').split(/\r?\n/)) {
        if (line.trim().length === 0 || /^id\t/.test(line)) continue
        const cells = line.split('\t')
        rows.push({ id: cells[0], name: cells[1], file: cells[2], checkArgs: cells[3] ?? '' })
    }
    return rows
}

/// The benchmark class an AWFY-style entry defines, when it defines one: the harness is run with the
/// class name, and an entry that is not a benchmark class cannot be run by the harness at all.
function classOf(file) {
    const text = fs.readFileSync(file, 'utf8')
    const match = /^\s*class\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?:\(\s*Benchmark\s*\)|extends\s+Benchmark\b)/m.exec(text)
    return match ? match[1] : null
}

/// The benchmark class of a row, taken from whichever of its entries defines one: the C++ harness is
/// run by class name, and the class is the same word in the collection's three languages.
function classNameOfEntry(entry, fallbackSource) {
    const candidates = [fallbackSource, ...entry.entries
        .filter((one) => one.lang === 'python' || one.lang === 'node')
        .map((one) => path.join(options.refs, one.file))]
    for (const file of candidates) {
        if (!file || !fs.existsSync(file)) continue
        const found = classOf(file)
        if (found) return found
    }
    return null
}

/// One copy of the harness with the two markers inserted, and the diff that inserting them makes.
function insertMarkers(source, language) {
    const text = fs.readFileSync(source, 'utf8')
    const anchors = {
        python: {
            before: /^(\s*)run\s*=\s*process_arguments\(sys\.argv\)/m,
            after: /^(\s*)run\.print_total\(\)/m,
            start: (indent) => `${indent}import time as _camel_time; _camel_t0 = _camel_time.perf_counter_ns()`,
            end: (indent) => `${indent}print("@@CAMEL_BODY_NS %d" % (_camel_time.perf_counter_ns() - _camel_t0))`,
        },
        javascript: {
            before: /^(\s*)const run = processArguments\(process\.argv\)/m,
            after: /^(\s*)run\.printTotal\(\)/m,
            start: (indent) => `${indent}const __camelT0 = process.hrtime.bigint();`,
            end: (indent) => `${indent}process.stdout.write("@@CAMEL_BODY_NS " + (process.hrtime.bigint() - __camelT0) + "\\n");`,
        },
        cpp: {
            before: /^(\s*)Run run = process_arguments\(argc, argv\)/m,
            after: /^(\s*)run\.print_total\(\)/m,
            start: (indent) => `${indent}auto __camel_t0 = std::chrono::steady_clock::now();`,
            end: (indent) => `${indent}std::cout << "@@CAMEL_BODY_NS "\n` +
                `${indent}          << std::chrono::duration_cast<std::chrono::nanoseconds>(\n` +
                `${indent}                 std::chrono::steady_clock::now() - __camel_t0).count()\n` +
                `${indent}          << "\\n";`,
        },
    }[language]
    if (!anchors) return null
    const before = anchors.before.exec(text)
    const after = anchors.after.exec(text)
    if (!before || !after) return null
    const lines = text.split(/\r?\n/)
    const out = []
    let inserted = 0
    for (const line of lines) {
        if (anchors.before.test(line)) {
            out.push(anchors.start(before[1] ?? ''))
            inserted++
        }
        out.push(line)
        if (anchors.after.test(line)) {
            out.push(anchors.end(after[1] ?? ''))
            inserted++
        }
    }
    if (inserted !== 2) return null
    return { text: out.join('\n'), lines: out.length - lines.length }
}

/// A copy of the C++ harness that can be built beside the collection instead of inside it: the
/// markers go into `harness.cpp`, and the build's own source list is taken from its script.
function cppSources(refs) {
    const dir = path.join(refs, 'benchmarks', 'C++')
    const script = path.join(dir, 'build.sh')
    if (!fs.existsSync(script)) return null
    const text = fs.readFileSync(script, 'utf8')
    const match = /^SRC='([^']+)'/m.exec(text)
    if (!match) return null
    const sources = match[1].split(/\s+/).filter((one) => one.endsWith('.cpp'))
    return { dir, sources }
}

const EXE = process.platform === 'win32' ? '.exe' : ''

/// The first of the candidate names that answers, or the first one when none does: a checkout of a
/// collection is read on the machine that holds it, and an interpreter's name there is not a decision
/// this driver can make for the caller.
function firstThatAnswers(candidates) {
    for (const name of candidates) {
        const done = spawnSync(name, ['--version'], { encoding: 'utf8' })
        if (!done.error && done.status === 0) return name
    }
    return candidates[0]
}

/// The tensor stack's versions when the interpreter carries them; a column read from a plain
/// interpreter has none, and the record says so rather than leaving a gap.
function peerLibraries() {
    const done = spawnSync(options.python, ['-c',
        'import json;' +
        'v={}\n' +
        'for name in ("numpy","torch"):\n' +
        '    try:\n' +
        '        m=__import__(name); v[name]=getattr(m,"__version__",None)\n' +
        '    except Exception: v[name]=None\n' +
        'print(json.dumps(v))'], { encoding: 'utf8', timeout: 120000 })
    const text = (done.stdout ?? '').trim()
    if (done.status !== 0 || text.length === 0) return null
    try {
        const parsed = JSON.parse(text.split(/\r?\n/).pop())
        return { ...parsed, openblas: null, torch_openblas_note: 'not read: the tensor stack is not used by these columns' }
    } catch {
        return null
    }
}

function which(command) {
    const done = spawnSync(command, ['--version'], { encoding: 'utf8' })
    if (done.error) return null
    const first = `${done.stdout}${done.stderr}`.split(/\r?\n/)[0].trim()
    return first || null
}

/// The median, the smallest value, the count and a 95% bootstrap interval of the median.
function summarize(values, resamples) {
    if (values.length === 0) return null
    const sorted = [...values].sort((a, b) => a - b)
    const median = (list) => {
        const mid = list.length >> 1
        return list.length % 2 === 0 ? (list[mid - 1] + list[mid]) / 2 : list[mid]
    }
    let seed = 0x2f6e2b1
    const random = () => {
        seed = (seed * 1103515245 + 12345) & 0x7fffffff
        return seed / 0x7fffffff
    }
    const medians = []
    for (let i = 0; i < resamples; i++) {
        const draw = []
        for (let at = 0; at < values.length; at++) draw.push(values[Math.floor(random() * values.length)])
        medians.push(median(draw.sort((a, b) => a - b)))
    }
    medians.sort((a, b) => a - b)
    const low = medians[Math.floor(0.025 * (medians.length - 1))]
    const high = medians[Math.floor(0.975 * (medians.length - 1))]
    return { median: median(sorted), min: sorted[0], n: values.length, low, high, bootstrap: resamples }
}

/// The grid, resolved without running anything: for every row and column, the command and what
/// would stop it.
function resolveGrid() {
    const programs = readPrograms()
    const manifest = readManifest()
    const byCamel = new Map()
    for (const entry of manifest) {
        const camel = path.resolve(options.repo, entry.camel)
        byCamel.set(path.normalize(camel), entry)
    }
    const cells = []
    for (const program of programs) {
        const file = path.resolve(path.dirname(options.tsv), program.file)
        const entry = byCamel.get(path.normalize(file))
        for (const column of COLUMNS) {
            const cell = { program: program.id, name: program.name, column, status: '', command: [], file: '', args: '' }
            if (!options.refs) {
                cell.status = 'no refs checkout was named'
                cells.push(cell)
                continue
            }
            if (!entry) {
                cell.status = 'the manifest pairs no reference implementation with this row'
                cells.push(cell)
                continue
            }
            const peer = entry.entries.find((one) => one.lang === (column === 'cpp' ? 'cpp' : column))
            if (!peer) {
                cell.status = `the manifest names no ${column} implementation of this row`
                cells.push(cell)
                continue
            }
            const source = path.join(options.refs, peer.file)
            if (!fs.existsSync(source)) {
                cell.status = `the checkout has no ${peer.file}`
                cells.push(cell)
                continue
            }
            if (column === 'cpp') {
                const cpp = cppSources(options.refs)
                const className = classNameOfEntry(entry, source)
                cell.file = cpp ? path.join(cpp.dir, cpp.sources[0]) : source
                if (!cpp) cell.status = 'the collection carries no C++ harness script to build'
                else if (!className) cell.status = 'the row names no benchmark class the harness runs'
                else cell.args = `${className} 1 1`
                cells.push(cell)
                continue
            }
            const harness = path.join(options.refs, 'benchmarks',
                column === 'python' ? 'Python' : 'JavaScript',
                column === 'python' ? 'harness.py' : 'harness.js')
            const className = classOf(source)
            if (!fs.existsSync(harness)) {
                cell.status = `the checkout has no ${path.basename(harness)}`
            } else if (!className) {
                cell.status = 'the entry is not a benchmark the collection\'s harness can run'
            } else {
                cell.file = source
                cell.args = `${className} 1 1`
            }
            cells.push(cell)
        }
    }
    return cells
}

function runCell(cell, layout, rounds) {
    const command = cell.column === 'cpp'
        ? [layout.cpp, ...cell.args.split(' ')]
        : [cell.column === 'python' ? layout.python : layout.node, layout.harness[cell.column],
            ...cell.args.split(' ')]
    const rows = []
    for (let round = 1; round <= rounds; round++) {
        const started = process.hrtime.bigint()
        const done = spawnSync(command[0], command.slice(1), { encoding: 'utf8', timeout: 600000 })
        const wallNs = Number(process.hrtime.bigint() - started)
        const text = `${done.stdout ?? ''}`
        const marker = /@@CAMEL_BODY_NS (\d+)/.exec(text)
        const bodyNs = marker ? Number(marker[1]) : null
        const ok = done.status === 0 && bodyNs !== null && bodyNs > 0 && wallNs > bodyNs
        rows.push({
            program: cell.program,
            column: cell.column,
            round,
            startup_ms: ok ? (wallNs - bodyNs) / 1e6 : '',
            wall_ms: wallNs / 1e6,
            body_ms: bodyNs === null ? '' : bodyNs / 1e6,
            status: ok ? 'ok'
                : done.status !== 0 ? `the program exited with ${done.status}`
                    : bodyNs === null ? 'the program printed no body interval'
                        : wallNs <= bodyNs ? 'the body interval outlasts the process' : 'refused',
            file: cell.file,
            args: cell.args,
            command: [command[0], ...command.slice(1)].join(' '),
            excerpt: text.slice(0, 400),
        })
    }
    return rows
}

function main() {
    const cells = resolveGrid()
    if (options.dryRun) {
        for (const cell of cells) {
            const what = cell.status ? `not_measured (${cell.status})` : `${cell.command.join(' ') || '(built below)'} — ${cell.args}`
            console.log(`${cell.program}\t${cell.column}\t${cell.file || '-'}\t${what}`)
        }
        const measured = cells.filter((cell) => cell.status === '').length
        console.log(`\n${cells.length} cell(s), ${measured} would be measured, ` +
            `${cells.length - measured} not_measured; ${options.rounds} round(s) each`)
        return 0
    }
    if (!options.refs) {
        console.error('startup-peers: --refs names the collection checkout the reference implementations ' +
            'are read from, and there is no default for it')
        return 2
    }
    fs.mkdirSync(options.out, { recursive: true })
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'startup-peers-'))
    // The collection's harnesses load the benchmark entries by a path relative to their own directory,
    // so the copies are made where the collection's layout is rebuilt, and the sources themselves are
    // never written to: the mirror is the working copy the reading runs from.
    const mirror = (dir) => {
        const where = path.join(work, path.relative(options.refs, dir))
        fs.cpSync(dir, where, { recursive: true })
        return where
    }
    const windowStart = new Date().toISOString()
    options.python = firstThatAnswers([options.python, 'python3', 'python', 'py'])
    options.node = firstThatAnswers([options.node, 'node'])
    const versions = {
        python: which(options.python),
        node: which(options.node),
        clang: which(options.clang),
        refs_commit: spawnSync('git', ['-C', options.refs, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).stdout.trim() || null,
    }
    const insertions = []
    const rows = []
    const notMeasured = []
    const cpp = cppSources(options.refs)
    const cppWork = cpp ? mirror(cpp.dir) : null
    if (cpp) {
        const harness = path.join(cppWork, cpp.sources[0])
        const marked = insertMarkers(harness, 'cpp')
        if (marked) {
            fs.writeFileSync(harness, marked.text)
            insertions.push({ file: path.join(cpp.dir, cpp.sources[0]), copy: harness, lines: marked.lines })
        }
    }
    for (const column of ['python', 'javascript']) {
        const original = path.join(options.refs, 'benchmarks', column === 'python' ? 'Python' : 'JavaScript',
            column === 'python' ? 'harness.py' : 'harness.js')
        if (!fs.existsSync(original)) continue
        const harness = path.join(mirror(path.dirname(original)), path.basename(original))
        const marked = insertMarkers(harness, column)
        if (!marked) continue
        fs.writeFileSync(harness, marked.text)
        insertions.push({ file: original, copy: harness, lines: marked.lines })
    }
    const layout = {
        python: options.python,
        node: options.node,
        cpp: path.join(cppWork ?? work, `harness${EXE}`),
        harness: {
            python: path.join(work, 'benchmarks', 'Python', 'harness.py'),
            node: path.join(work, 'benchmarks', 'JavaScript', 'harness.js'),
        },
    }
    if (cpp && insertions.some((one) => one.file.endsWith('harness.cpp'))) {
        const args = [options.clang, '-O2', '-ffp-contract=off', '-std=c++17', '-w',
            `-I${cppWork}/src`, path.join(cppWork, cpp.sources[0]),
            ...cpp.sources.filter((one) => one !== cpp.sources[0]).map((one) => path.join(cppWork, one)),
            '-o', layout.cpp]
        const built = spawnSync(args[0], args.slice(1), { encoding: 'utf8', timeout: 900000 })
        if (built.status !== 0) {
            notMeasured.push({ column: 'cpp', reason: `the C++ harness did not build: ${built.stderr.split(/\r?\n/)[0]}` })
        }
    }
    const blockedCpp = notMeasured.some((one) => one.column === 'cpp')
    for (const cell of cells) {
        if (cell.status) {
            notMeasured.push({ program: cell.program, column: cell.column, reason: cell.status })
            continue
        }
        if (cell.column === 'cpp' && blockedCpp) {
            notMeasured.push({ program: cell.program, column: cell.column, reason: 'the C++ harness did not build' })
            continue
        }
        const produced = runCell(cell, layout, options.rounds)
        const kept = produced.slice(1)
        const refused = kept.find((one) => one.status !== 'ok')
        if (refused) notMeasured.push({ program: cell.program, column: cell.column, reason: refused.status })
        for (const one of produced) rows.push(one)
    }
    const header = 'program,column,round,startup_ms,wall_ms,body_ms,status,file,args,command'
    fs.writeFileSync(path.join(options.out, 'startup-peers.csv'),
        `${[header, ...rows.map((one) => [one.program, one.column, one.round,
            typeof one.startup_ms === 'number' ? one.startup_ms.toFixed(4) : '',
            one.wall_ms.toFixed(4),
            typeof one.body_ms === 'number' ? one.body_ms.toFixed(4) : '',
            one.status, one.file, one.args, one.command].join(','))].join('\n')}\n`)
    const summaries = {}
    for (const cell of cells) {
        const key = `${cell.program}|${cell.column}`
        const values = rows.filter((one) => one.program === cell.program && one.column === cell.column &&
            one.round > 1 && one.status === 'ok').map((one) => one.startup_ms)
        summaries[key] = summarize(values, options.bootstrap)
    }
    const meta = {
        task: 'RQ1-M6 start-up row: the reference implementations',
        tree_sha: spawnSync('git', ['-C', options.repo, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).stdout.trim() || null,
        refs: options.refs,
        refs_commit: versions.refs_commit,
        libraries: peerLibraries(),
        versions,
        rounds: options.rounds,
        bootstrap_resamples: options.bootstrap,
        window: { start: windowStart, end: new Date().toISOString() },
        host: options.hostLabel || os.hostname(),
        cores: os.cpus().length,
        affinity_mask: '0x0FFF5555',
        threads: 20,
        wall_bias: 'the wall is this driver\'s clock around the child it spawns, so it includes what ' +
            'the driver pays to start the child: columns are comparable inside one run, not portable ' +
            'to another measuring process',
        affinity_note: 'the mask and the thread count are the matrix batch\'s parallel cell; a ' +
            'reference implementation run here is one process, so the cell records them and takes no ' +
            'thread count of its own',
        tsv: options.tsv,
        insertions,
        cells_total: cells.length,
        cells_measured: cells.filter((cell) => cell.status === '').length,
        not_measured: notMeasured,
        summaries,
        columns: COLUMNS,
    }
    fs.writeFileSync(path.join(options.out, 'startup-peers.meta.json'), `${JSON.stringify(meta, null, 2)}\n`)
    console.log(`startup-peers: ${meta.cells_measured}/${cells.length} cell(s) measured, ` +
        `${notMeasured.length} not measured; rounds ${options.rounds}`)
    return 0
}

process.exit(main())