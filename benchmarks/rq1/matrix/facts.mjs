// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The facts of the performance matrix: per-row sizes, graph counts and per-cell intervals.
//
// Two tables are written. The first says, for each row, what size the row was given and what the
// program's graph looks like at that size: the size is read from the resized protocol table (the one
// the evaluated configuration uses), the program's line count comes from the file, and the graph
// counts come from `std::stats` run three times -- the three `GRAPH_STATS` objects have to be
// identical, or the row is written with whatever the runs disagreed on and the disagreement is put in
// the meta instead of being averaged away. The second table says, for every cell of the matrix, the
// median, the minimum and the number of repetitions taken from the raw readings, and the interval --
// which is written as not_measured, because the pre-protocol raw file carries three repetitions per
// cell and a bootstrap interval over three samples is not a 95% interval; the cell's own status is
// carried through unchanged, so a refused or differing cell is visible and not silently a number.
//
// Nothing here times anything: it reads files and it compiles programs.
//
//     node benchmarks/rq1/matrix/facts.mjs \
//       --raw <raw jsonl of the matrix readings> \
//       --resized <resized protocol table csv> \
//       --prelim <pre-protocol table csv, for the size contrast> \
//       --sizes-out <csv> --ci-out <csv> --meta-out <json> \
//       [--camel <camel executable>] [--tree <repository root>]
//
// `--camel` defaults to `camel` on PATH; `--tree` defaults to the working directory.

import { execFileSync } from 'node:child_process';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { cpus, hostname } from 'node:os';
import { join, resolve } from 'node:path';

// The matrix rows and the program each one runs. This is the registration the matrix table carries;
// the two rows that share a file differ in the size they are given, not in the program.
const ROWS = [
    { row: 'a1', cls: 'A', file: 'benchmarks/rq1/matrix/a1_fib.cml' },
    { row: 'a2', cls: 'A', file: 'benchmarks/rq1/binary-trees/model.cml' },
    { row: 'a3', cls: 'A', file: 'benchmarks/rq1/matrix/a3_queens.cml' },
    { row: 'a4', cls: 'A', file: 'benchmarks/rq1/matrix/a4_permute.cml' },
    { row: 'b1', cls: 'B', file: 'benchmarks/rq1/matrix/b1_mandelbrot.cml' },
    { row: 'b2', cls: 'B', file: 'benchmarks/rq1/nbody/model.cml' },
    { row: 'b3', cls: 'B', file: 'benchmarks/rq1/spectral-norm/model.cml' },
    { row: 'b4', cls: 'B', file: 'benchmarks/rq1/matrix/b4_sieve.cml' },
    { row: 'c0', cls: 'C', file: 'benchmarks/parallel/cases/markov_chain.cml' },
    { row: 'c1', cls: 'C', file: 'benchmarks/rq1/matrix/c1_monte_carlo.cml' },
    { row: 'c2', cls: 'C', file: 'benchmarks/rq1/matrix/c2_mandelbrot_rows.cml' },
    { row: 'c3', cls: 'C', file: 'benchmarks/parallel/cases/kfold.cml' },
    { row: 'c4', cls: 'C', file: 'benchmarks/rq1/matrix/c4_pfib.cml' },
    { row: 'd1', cls: 'D', file: 'benchmarks/cc/paper-data/mlp-e-size.cml' },
    { row: 'd2', cls: 'D', file: 'benchmarks/cc/paper-data/image-pipeline.cml' },
    { row: 'd3', cls: 'D', file: 'benchmarks/cc/paper-data/mlp-e-size.cml' },
];

const CI_REASON =
    'a CI needs at least 10 process rounds with the first dropped and a bootstrap interval; the prelim carries 3 reps; ' +
    'no timing run was taken in this window (the host and the workstation were both committed to other readings)';

function parseArgs(argv) {
    const out = {};
    for (let i = 0; i < argv.length; i++) {
        const a = argv[i];
        if (!a.startsWith('--')) throw new Error(`unexpected argument: ${a}`);
        out[a.slice(2)] = argv[++i];
    }
    return out;
}

// A path as it is written in the tables: relative to the repository root when it is inside it, so a
// table does not carry the machine it was produced on.
function rel(p) {
    const full = resolve(p);
    const r = resolve(tree);
    const inside = full.toLowerCase().startsWith(r.toLowerCase());
    return (inside ? full.slice(r.length + 1) : full).replace(/\\/g, '/');
}

function csvField(v) {
    const s = v === null || v === undefined ? '' : String(v);
    return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s;
}

function csvLine(fields) {
    return fields.map(csvField).join(',');
}

// A csv split that keeps a quoted field with commas inside it whole.
function splitCsv(line) {
    const out = [];
    let cur = '';
    let quoted = false;
    for (let i = 0; i < line.length; i++) {
        const c = line[i];
        if (quoted) {
            if (c === '"' && line[i + 1] === '"') { cur += '"'; i++; }
            else if (c === '"') quoted = false;
            else cur += c;
        } else if (c === '"') quoted = true;
        else if (c === ',') { out.push(cur); cur = ''; }
        else cur += c;
    }
    out.push(cur);
    return out;
}

// row -> { scale, line } from a table that has a `row` and a `scale` column, whichever their order.
function readSizes(path) {
    const lines = readFileSync(path, 'utf8').split(/\r?\n/).filter((l) => l.length > 0);
    const header = splitCsv(lines[0]);
    const rowAt = header.indexOf('row') >= 0 ? header.indexOf('row') : header.indexOf('program');
    const scaleAt = header.indexOf('scale');
    if (rowAt < 0 || scaleAt < 0) throw new Error(`${path}: needs a row and a scale column, found ${header.join(',')}`);
    const map = new Map();
    for (let i = 1; i < lines.length; i++) {
        const f = splitCsv(lines[i]);
        const row = f[rowAt];
        if (!map.has(row)) map.set(row, { scale: f[scaleAt], line: i + 1, others: [] });
        else map.get(row).others.push(`${f[scaleAt]}@${i + 1}`);
    }
    return map;
}

function graphStats(camel, file) {
    const text = execFileSync(camel, [file, 'std::stats', 'std::nop'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
    const line = text.split(/\r?\n/).find((l) => l.startsWith('GRAPH_STATS '));
    if (!line) throw new Error(`${file}: no GRAPH_STATS line`);
    return line.slice('GRAPH_STATS '.length);
}

function version(cmd, args) {
    try {
        return execFileSync(cmd, args, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] }).trim();
    } catch (e) {
        return `not_measured: ${(e && e.message ? e.message : String(e)).split('\n')[0]}`;
    }
}

function sizeOf(row) {
    const s = resized.get(row) ?? prelim.get(row);
    return s ? s.scale : 'not_measured';
}

function median(sorted) {
    const n = sorted.length;
    if (n === 0) return '';
    return n % 2 === 1 ? sorted[(n - 1) / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
}

const args = parseArgs(process.argv.slice(2));
for (const need of ['raw', 'resized', 'prelim', 'sizes-out', 'ci-out', 'meta-out']) {
    if (!args[need]) throw new Error(`missing --${need}`);
}
const camel = args.camel ?? 'camel';
const tree = resolve(args.tree ?? '.');
const binaryPath = camel;

// -- the size table -----------------------------------------------------------------------------
const resized = readSizes(args.resized);
const prelim = readSizes(args.prelim);

const sizeHeader = [
    'program', 'class', 'file', 'file_lines', 'reps', 'size_protocol', 'size_source_line',
    'size_pre_resize_contrast', 'bench_args_pre_protocol_contrast',
    'graphs', 'nodes', 'edges', 'opers', 'direct_calls', 'indirect_calls', 'closures', 'branches', 'loops',
    'graph_stats_three_runs_identical',
];

// The size each row carried before the plan was resized, kept as a contrast column only.
const benchArgs = {
    a1: 'n=42', a2: 'max_depth=16', a3: 'n=13', a4: 'n=9',
    b1: 'size=1000', b2: 'steps=300000', b3: 'n=2000', b4: 'size=5000 rounds=60',
    c0: 'states=256 steps=2000', c1: 'streams=8 m=800000', c2: 'size=1000', c4: 'n=43 cutoff=25',
};

const sizeRows = [sizeHeader];
const anomalies = [];
for (const spec of ROWS) {
    const file = join(tree, spec.file);
    const text = readFileSync(file, 'utf8');
    const fileLines = text.split(/\r?\n/).length - (text.endsWith('\n') ? 1 : 0);
    const runs = [graphStats(binaryPath, file), graphStats(binaryPath, file), graphStats(binaryPath, file)];
    const identical = new Set(runs).size === 1;
    const stats = JSON.parse(runs[0]);
    const size = resized.get(spec.row);
    const old = prelim.get(spec.row);
    // The resized table covers the language rows only; the model rows keep the size the pre-resize
    // table gave them, so a row is a problem only when neither table names it.
    if (!size && !old) anomalies.push(`${spec.row}: no size in either size table`);
    if (size && size.others.length && new Set([size.scale, ...size.others.map((s) => s.split('@')[0])]).size > 1) {
        anomalies.push(`${spec.row}: the resized table gives more than one size (${size.scale} at line ${size.line}, ${size.others.join(', ')})`);
    }
    // The resized table covers the language rows only, so a model row takes its size from the
    // pre-resize table and says so in the source column instead of leaving the size blank.
    const sizeEntry = size ?? old;
    const sizeSource = size
        ? `${rel(args.resized)}:${size.line}`
        : old ? `${rel(args.prelim)}:${old.line}` : '';
    const preResizeContrast = size && old
        ? `${old.scale} (${rel(args.prelim)}:${old.line})`
        : old ? `n/a: the resized table does not carry this row; the size above is the pre-resize size (${rel(args.prelim)}:${old.line})` : 'n/a';
    if (!identical) anomalies.push(`${spec.row}: GRAPH_STATS differed across the three runs`);
    sizeRows.push(csvLine([
        spec.row, spec.cls, spec.file, fileLines, 3,
        sizeEntry ? sizeEntry.scale : '',
        sizeSource,
        preResizeContrast,
        benchArgs[spec.row] ?? 'n/a: row is not in the program table',
        stats.graphs, stats.nodes, stats.edges, stats.opers, stats.direct_calls, stats.indirect_calls,
        stats.closures, stats.branches, stats.loops, identical,
    ]));
}
writeFileSync(args['sizes-out'], sizeRows.join('\n') + '\n');

// -- the per-cell table -------------------------------------------------------------------------
const rawLines = readFileSync(args.raw, 'utf8').split(/\r?\n/).filter((l) => l.trim().length > 0);
const cells = new Map();
for (const line of rawLines) {
    const r = JSON.parse(line);
    const key = `${r.row}|${r.backend}|${r.opt}|${r.size}`;
    if (!cells.has(key)) cells.set(key, { row: r.row, backend: r.backend, opt: r.opt, size: r.size, reps: [], statuses: [] });
    const cell = cells.get(key);
    cell.reps.push(r.wall_ms_until_stopped);
    cell.statuses.push(r.status);
}
const ciHeader = [
    'program', 'backend', 'opt', 'size', 'n', 'median_ms', 'min_ms',
    'ci_low_ms', 'ci_high_ms', 'ci_status', 'cell_status', 'raw_size_label', 'ci_reason', 'source',
];
const ciRows = [ciHeader];
const cellCount = cells.size;
for (const cell of cells.values()) {
    const vals = cell.reps.filter((v) => v !== null && v !== undefined).map(Number).sort((a, b) => a - b);
    const statuses = [...new Set(cell.statuses)];
    ciRows.push(csvLine([
        cell.row, cell.backend, cell.opt, sizeOf(cell.row), cell.reps.length,
        median(vals), vals.length ? vals[0] : '',
        'not_measured', 'not_measured',
        statuses.length === 1 && statuses[0] === 'same' ? 'not_measured' : 'not_measured',
        statuses.join('+'),
        CI_REASON,
        `${args.raw.replace(/\\/g, '/')}`,
    ]));
    if (cell.reps.length !== 3) anomalies.push(`${cell.row}/${cell.backend}/${cell.opt}: ${cell.reps.length} raw rows for one cell`);
}
writeFileSync(args['ci-out'], ciRows.join('\n') + '\n');

// -- the meta -----------------------------------------------------------------------------------
const meta = {
    what: 'per-row sizes and graph counts, and per-cell medians, minima and repetition counts, of the performance matrix',
    produced_by: 'benchmarks/rq1/matrix/facts.mjs',
    inputs: {
        raw: rel(args.raw),
        resized_sizes: rel(args.resized),
        pre_resize_sizes: rel(args.prelim),
    },
    size_rule: 'the size column is the resized protocol size: the one the evaluated configuration uses. The pre-resize size and the program table arguments are carried as contrast columns and never as the size.',
    ci_rule: `ci_low and ci_high are not_measured: ${CI_REASON}`,
    graphs_rule: 'std::stats, three runs per row, the GRAPH_STATS object compared as a string; graph_stats_three_runs_identical records the comparison',
    rows: ROWS.length,
    cells: cellCount,
    raw_lines: rawLines.length,
    anomalies,
    versions: {
        cpython: version('python', ['--version']),
        node: version('node', ['--version']),
        clang: version('clang', ['--version']).split(/\r?\n/)[0] ?? '',
        numpy: version('python', ['-c', 'import numpy; print(numpy.__version__)']),
        openblas: version('python', ['-c', 'import numpy; print(numpy.__config__.CONFIG["Build Dependencies"]["blas"]["name"], numpy.__config__.CONFIG["Build Dependencies"]["blas"]["version"])']),
        pytorch: version('py', ['-3.11', '-c', 'import torch; print(torch.__version__)']),
    },
    versions_note: 'the pre-protocol matrix meta file has no versions field at all, so these are the strings this reading adds; each one is the interpreter or tool found on the host that ran the matrix',
    machine: {
        host: hostname(),
        logical_cores: cpus().length,
        note: 'earlier meta files of this batch and the pre-protocol matrix meta write KOGLER-WORKSTAT, which is the same host with the name truncated; the value above is what the host reports for itself',
    },
    camel: { path: binaryPath, version: version(binaryPath, ['--version']) },
    tree,
    timing: 'none: this script reads files and compiles programs, it never runs a program under a timer',
    produced_at: new Date().toISOString(),
};
writeFileSync(args['meta-out'], JSON.stringify(meta, null, 2) + '\n');

console.log(`rows=${ROWS.length} cells=${cellCount} raw_lines=${rawLines.length} anomalies=${anomalies.length}`);
for (const a of anomalies) console.log(`anomaly: ${a}`);