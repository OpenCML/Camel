// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the pass builds of the gradient, and what the optimizer makes of it.
 *
 * Two shapes of the same programme, both read from `std::jgir`'s JSON document (`canonical=false`),
 * which carries every graph with its nodes, so a graph's node count is a count of that graph's nodes
 * rather than a difference of two totals:
 *
 *   std::macro               the step the pass builds ahead of the run;
 *   std::macro std::opt      the same graph after the standard optimization pipeline.
 *
 * The graphs are grouped by the name the differentiation library gives them: the forward half of the
 * split ends in `_forward`, the backward half in `_backward`, and the node count of a group is the
 * sum over its graphs (the same name can appear twice -- once for the loss and once for the model --
 * and both are that half of the split).
 *
 * The per-pass counts come from the `<Opt>` lines of a verbose run of the optimizing shape:
 * `std::cxx::<pass>: N rewrite(s)` per round, summed over the rounds. They are the whole-program
 * `std::opt` counts and not per-graph counts of the step's graphs: the only per-graph number in the
 * table is `nodes`. What each column means is written down where the numbers are, in the meta
 * document:
 *
 *   cse      the rewrites of `std::cxx::cse`, over the whole graph;
 *   folded   the rewrites of `std::cxx::fold`;
 *   dce      the rewrites of `std::cxx::dce`;
 *   order    the rewrites of `std::cxx::order`;
 *   inline   not-measurable: the pipeline's log names no inline pass, so no line counts inlining,
 *            and the column says so rather than carrying a zero that would claim it was looked for;
 *   merged   the common subexpressions shared by the forward and the backward half have no count of
 *            their own: no line separates those from the rest, so the reading gives that number as
 *            not-counted instead of offering the cse column as a stand-in for it.
 *
 * Nothing here is a time. The reading refuses rather than guesses: if a shape does not run, if its
 * `jgir` document does not parse, or if the log has no `<Opt>` rewrite line, it exits 3 and writes
 * nothing.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/macro-gradient-graph.mjs [--camel BIN] [--program FILE]
 *        [--out macro-gradient-graph.csv] [--meta macro-gradient-graph.meta.json] [--log FILE]
 *
 * `--log FILE` reads an existing verbose log instead of running one; the counts depend on the build
 * the log was written by, not on when it was written.
 */

import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
    const i = args.indexOf(`--${name}`);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : fallback;
};

const here = dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const repo = resolve(here, '../../..');
const program = resolve(opt('program', join(here, 'training-residual-chain.cml')));
const camel = resolve(
    opt('camel', join(repo, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel'))
);
const outFile = resolve(opt('out', join(process.cwd(), 'macro-gradient-graph.csv')));
const metaFile = resolve(opt('meta', join(process.cwd(), 'macro-gradient-graph.meta.json')));
const logFile = opt('log', null);

if (!existsSync(program)) {
    console.error(`[macro-gradient-graph] programme not found: ${program}`);
    process.exit(2);
}
if (!existsSync(camel)) {
    console.error(`[macro-gradient-graph] camel binary not found: ${camel} (pass --camel, or build first)`);
    process.exit(2);
}

const SHAPES = {
    'std::macro': ['std::macro', 'std::jgir', 'std::nop'],
    'std::macro std::opt': ['std::macro', 'std::opt', 'std::jgir', 'std::nop'],
};

/** The path as it is written in the tree, so a recorded command line carries no root of a machine. */
function inTree(path) {
    if (!path.startsWith(repo)) return path;
    return path.slice(repo.length).replace(/^[\\/]/, '').replace(/\\/g, '/');
}

function run(passList) {
    const proc = spawnSync(camel, [program, ...passList], {
        cwd: repo,
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
        maxBuffer: 256 * 1024 * 1024,
    });
    return {
        rc: proc.status,
        stdout: proc.stdout ?? '',
        stderr: proc.stderr ?? '',
        command: `camel ${inTree(program)} ${passList.join(' ')}`,
    };
}

/** The graphs of one shape: name and node count for each, in the order the document lists them. */
function graphsOf(run, shape) {
    let doc;
    try {
        doc = JSON.parse(run.stdout);
    } catch {
        console.error(`[macro-gradient-graph] the ${shape} shape printed something that is not one jgir document`);
        process.exit(3);
    }
    if (!Array.isArray(doc.graphs)) {
        console.error(`[macro-gradient-graph] the ${shape} shape's jgir document holds no graphs array`);
        process.exit(3);
    }
    return doc.graphs.map((g) => ({ name: g.name, nodes: Array.isArray(g.nodes) ? g.nodes.length : null }));
}

const shapes = {};
for (const [shape, passList] of Object.entries(SHAPES)) {
    const r = run(passList);
    if (r.rc !== 0) {
        console.error(`[macro-gradient-graph] the ${shape} shape failed (rc=${r.rc}):\n${r.stderr.trim().split('\n').slice(-3).join('\n')}`);
        process.exit(3);
    }
    shapes[shape] = { ...r, graphs: graphsOf(r, shape) };
}

// The verbose log of the optimizing shape, or the one handed in. Only the `<Opt>` lines are read,
// so the rest of the log is never stored.
let logText;
let logCommand;
if (logFile) {
    logText = readFileSync(resolve(logFile), 'utf8');
    logCommand = `read an existing log of ${inTree(program)} std::macro std::opt std::stats std::nop`;
} else {
    const r = run(['-vv', 'std::macro', 'std::opt', 'std::stats', 'std::nop']);
    if (r.rc !== 0) {
        console.error(`[macro-gradient-graph] the verbose run failed (rc=${r.rc})`);
        process.exit(3);
    }
    logText = r.stderr;
    logCommand = r.command;
}

// The log is read as lines with either ending, and a line's own trailing carriage return never
// reaches a pattern: a `$` that has to match in front of it matches nothing.
const optLines = logText
    .split(/\r?\n/)
    .map((l) => /<Opt> (.*)$/.exec(l)?.[1] ?? null)
    .filter(Boolean);

const rewrites = new Map();
let optRounds = null;
for (const text of optLines) {
    const m = /^(std::cxx::[a-z_]+): (\d+) rewrite\(s\)$/.exec(text);
    if (m) {
        rewrites.set(m[1], (rewrites.get(m[1]) ?? 0) + Number(m[2]));
        continue;
    }
    const f = /^std::opt: fixpoint after (\d+) round\(s\)$/.exec(text);
    if (f) optRounds = (optRounds ?? 0) + Number(f[1]);
}

if (rewrites.size === 0) {
    console.error('[macro-gradient-graph] the log has no <Opt> rewrite line; the per-pass counts cannot be read from it');
    process.exit(3);
}

// The four requested counters, under the names the log gives the passes that count them.
const PASS_OF = { cse: 'std::cxx::cse', fold: 'std::cxx::fold', dce: 'std::cxx::dce', order: 'std::cxx::order' };
const NOT_MEASURABLE = 'not-measurable';
const NOT_RUN = 'not-run';

function group(graphs, suffix) {
    const picked = graphs.filter((g) => g.name.endsWith(suffix));
    return {
        count: picked.length,
        nodes: picked.reduce((sum, g) => sum + (g.nodes ?? 0), 0),
        graphs: picked,
    };
}

const rows = [];
for (const [shape, data] of Object.entries(shapes)) {
    const optimized = shape.includes('std::opt');
    for (const suffix of ['_forward', '_backward']) {
        const g = group(data.graphs, suffix);
        if (g.count === 0) {
            console.error(`[macro-gradient-graph] the ${shape} shape has no graph named *${suffix}`);
            process.exit(3);
        }
        rows.push({
            program: 'training-residual-chain',
            pipeline: shape,
            graph: suffix.slice(1),
            nodes: String(g.nodes),
            cse: optimized ? String(rewrites.get(PASS_OF.cse) ?? 0) : NOT_RUN,
            fold: optimized ? String(rewrites.get(PASS_OF.fold) ?? 0) : NOT_RUN,
            dce: optimized ? String(rewrites.get(PASS_OF.dce) ?? 0) : NOT_RUN,
            inline: NOT_MEASURABLE,
            order: optimized ? String(rewrites.get(PASS_OF.order) ?? 0) : NOT_RUN,
            opt_rounds: optimized ? String(optRounds ?? NOT_MEASURABLE) : NOT_RUN,
        });
    }
}

const CSV_HEADER = ['program', 'pipeline', 'graph', 'nodes', 'cse', 'fold', 'dce', 'inline', 'order', 'opt_rounds'];
const csv = [CSV_HEADER.join(','), ...rows.map((r) => CSV_HEADER.map((k) => r[k]).join(','))].join('\n');

function fingerprint(file) {
    return createHash('sha256').update(readFileSync(file)).digest('hex');
}

let build = null;
const buildInfo = join(repo, 'out', 'latest', 'build-info.json');
if (existsSync(buildInfo)) {
    const stamp = JSON.parse(readFileSync(buildInfo, 'utf8'));
    build = { install_tree_sha: stamp.revision, dirty: stamp.dirty, built_at: stamp.builtAt, config: stamp.config };
}

const meta = {
    programme: { path: 'benchmarks/cc/paper-data/training-residual-chain.cml', sha256: fingerprint(program) },
    binary: { path: 'out/latest/bin/camel.exe', sha256: fingerprint(camel) },
    build,
    commands: {
        'std::macro': shapes['std::macro'].command,
        'std::macro std::opt': shapes['std::macro std::opt'].command,
        log: logCommand,
    },
    exit_codes: {
        'std::macro': shapes['std::macro'].rc,
        'std::macro std::opt': shapes['std::macro std::opt'].rc,
    },
    // Each column with the line it is read from -- this is what makes a row mean something without
    // the reader having to know the log by heart.
    counters: {
        cse: { read_from: 'std::cxx::cse rewrites', value: rewrites.get(PASS_OF.cse) ?? 0, why: 'rewrites of the pass over the whole graph' },
        folded: { read_from: 'std::cxx::fold rewrites', value: rewrites.get(PASS_OF.fold) ?? 0, why: '' },
        dce: { read_from: 'std::cxx::dce rewrites', value: rewrites.get(PASS_OF.dce) ?? 0, why: '' },
        order: { read_from: 'std::cxx::order rewrites', value: rewrites.get(PASS_OF.order) ?? 0, why: '' },
        inline: { read_from: null, value: NOT_MEASURABLE, why: 'the per-pass log names no inline pass, so no line counts inlining; the column says not-measurable rather than a zero that would claim it was looked for' },
        opt_rounds: { read_from: 'std::opt: fixpoint after N round(s)', value: optRounds, why: '' },
        merged_cross_half: { read_from: null, value: 'not-counted', why: 'the common subexpressions shared by the forward and the backward half have no count of their own: no line separates them from the rest, and the cse column counts that pass\'s rewrites over the whole graph -- a different quantity, not offered as a stand-in' },
    },
    // Every graph behind the two group rows, so the sums are checkable against the document.
    graphs: Object.fromEntries(
        Object.entries(shapes).map(([shape, data]) => [
            shape,
            {
                total: data.graphs.length,
                forward: group(data.graphs, '_forward').graphs,
                backward: group(data.graphs, '_backward').graphs,
            },
        ])
    ),
    note: 'Counts only: nodes are the node counts of the named graphs in the jgir document, and the per-pass numbers are the rewrite counts the pipeline printed. Nothing here is a time.',
    counters_scope: 'The cse, fold, dce and order columns are the whole-program `std::opt` rewrite counts -- one pass\'s `N rewrite(s)` lines summed over the rounds of one `-vv` run -- and not per-graph counts of the step\'s graphs. The only per-graph number in the table is `nodes`; the four counters are what the whole pipeline did to the graph it was handed.',
};

writeFileSync(outFile, `${csv}\n`, 'utf8');
writeFileSync(metaFile, `${JSON.stringify(meta, null, 2)}\n`, 'utf8');
console.log(`[macro-gradient-graph] ${rows.length} rows -> ${outFile}`);
console.log(`[macro-gradient-graph] meta -> ${metaFile}`);
console.log(`[macro-gradient-graph] tree ${build?.install_tree_sha ?? 'unknown'}${build?.dirty ? ' (dirty)' : ''}`);