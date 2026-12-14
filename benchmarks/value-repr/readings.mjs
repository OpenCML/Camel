// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The readings the value-representation work is judged by, on the program set the specification names.
 *
 * One command reads the set and prints one page. Every program is run `--repeat` times (9 by default),
 * the median is reported with the spread of the runs around it, and the whole set can be read twice so
 * that the instrument's own stability is a number rather than a claim: the same commit read twice must
 * agree to within 3% per program, which is the criterion the plan sets for this step.
 *
 * What is read, and what is not:
 *
 *   wall        the wall clock of the process, from spawn to exit, as the median of the runs;
 *   peak-rss    the largest resident set the child reached, from `/usr/bin/time -f %M`;
 *   moves       value moves: not read today. `--gc-check moves` is accepted by the run-time and prints
 *               nothing on a release build, and nothing counts moves before the counters land, so this
 *               column says `not read` with that reason instead of a zero that would read as "none";
 *   instructions  instructions retired, from `perf stat -e instructions`: not read on this machine
 *               because `perf_event_paranoid` refuses CPU event access to unprivileged users. The
 *               column says `not read` and the reason is printed once above the table.
 *
 * Allocation counts and bytes are the fourth reading the specification names, and they are read the
 * same way the moves are: the counters do not exist yet, so the column says `not read`. Each of these
 * three columns is a place a later step fills in, and a blank that names why is not the same thing as
 * a number that says nothing happened.
 *
 * Usage:
 *   node benchmarks/value-repr/readings.mjs --bin out/latest/bin/camel [--repeat 9] [--gc kind=...]
 *        [--programs fib_recursive,queens] [--backends fvm] [--twice] [--json readings.json]
 *   --twice reads the whole set twice and reports the per-program difference between the two
 *   medians, which is the instrument's stability reading.
 *   --alloc reads the allocation counts instead of the wall clock: one run per program with
 *   `std::profile` in the pipeline, whose report at exit carries the allocation totals the run-time
 *   kept -- allocation calls, how many of them were data blocks, and the payload bytes those blocks
 *   asked for. Those counts are the same on any machine for the same build and the same program, so
 *   `--twice` here *asserts* the two readings are identical rather than reporting a difference: a
 *   count that moves between two runs of one build is a count that was not read.
 *   `--gc` reaches `--alloc` too, written before the program: the sizing switches are part of what a
 *   baseline is a baseline of.
 *   A binary no `--bin` names is `CAMEL_HOME/bin/camel` when that variable is set.
 */
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { execFileSync, spawnSync } from 'node:child_process';

const args = process.argv.slice(2);
const valueOf = (name, fallback) => {
    const at = args.indexOf(name);
    if (at < 0) return fallback;
    return args[at + 1] ?? fallback;
};
// The install a run reads: `--bin` names a binary, and a run that names none reads the install
// `CAMEL_HOME` points at -- how a plan-run case reaches the build it is measured against without
// the caller spelling a path that belongs to one machine.
const defaultBin = process.env.CAMEL_HOME
    ? path.join(process.env.CAMEL_HOME, 'bin', 'camel')
    : path.join('out', 'latest', 'bin', 'camel');
const bin = path.resolve(valueOf('--bin', defaultBin));
const repeat = Number(valueOf('--repeat', '9'));
const gc = valueOf('--gc', '');
const twice = args.includes('--twice');
const allocMode = args.includes('--alloc');
const jsonOut = valueOf('--json', '');
const only = valueOf('--programs', '')
    .split(',')
    .map((one) => one.trim())
    .filter(Boolean);
const backends = valueOf('--backends', 'fvm')
    .split(',')
    .map((one) => one.trim())
    .filter(Boolean);

// The program set, as the plan names it: the category is the reason the program is here, and the path
// is the one the readings section of the specification points at. A program that is missing from the
// tree is reported as missing rather than skipped silently -- a set that quietly shrank would read
// like a set that passed. The arguments are the sizes the tree already measures these programs at:
// `test/tools/gcbench/gcbench.py` for the small-object set and `test/plans/perf/` for the array and
// parallel ones, so a reading here is a reading of the same run as everywhere else. The exception is
// `merge_sort_pure`, which the perf plan runs at 8,000,000 values: on a build that still has the
// moving heap one pass of that size, and of a tenth of it, outlives the per-run cap (measured: both
// were killed at thirty minutes), and a baseline table whose one row could not be read is not a
// table to compare against -- so it is read at 50,000, and the row says so.
const PROGRAMS = [
    { name: 'fib_recursive', category: 'logic', file: 'test/cases/linear/fib_recursive.cml' },
    { name: 'queens', category: 'logic', file: 'benchmarks/cc/hot/a3_queens_timed.cml', args: ['--arg', 'n=8'] },
    { name: 'permute', category: 'logic', file: 'benchmarks/cc/hot/a4_permute_timed.cml', args: ['--arg', 'n=8'] },
    { name: 'collatz', category: 'logic', file: 'benchmarks/cc/hot/a5_collatz_timed.cml', args: ['--arg', 'lim=1000000'] },
    { name: 'alloc_small', category: 'small-objects', file: 'test/cases/mm/gc/alloc_small.cml', args: ['--arg', 'reps=1000000'] },
    { name: 'build_tree', category: 'small-objects', file: 'test/cases/mm/gc/build_tree.cml', args: ['--arg', 'depth=13', '--arg', 'reps=40'] },
    { name: 'map_chain', category: 'small-objects', file: 'test/cases/mm/gc/map_chain.cml', args: ['--arg', 'n=2000', '--arg', 'reps=300'] },
    { name: 'jit_const', category: 'jit-const', file: 'test/cases/mm/gc/jit_const.cml', args: ['--arg', 'n=36'] },
    { name: 'binary_trees', category: 'small-objects', file: 'benchmarks/classic/binary_trees/main.cml' },
    { name: 'dependency_chain', category: 'arrays', file: 'test/cases/modules/autodiff/dependency_chain.cml', args: ['--arg', 'rounds=500'] },
    { name: 'mlp_step', category: 'arrays', file: 'test/cases/modules/autodiff/mlp_step.cml', args: ['--arg', 'steps=50', '--arg', 'batch=32', '--arg', 'lr=0.001'] },
    { name: 'transformer_step', category: 'arrays', file: 'test/cases/modules/autodiff/transformer_step.cml', args: ['--arg', 'steps=50', '--arg', 'lr=0.01'] },
    { name: 'nbody', category: 'arrays', file: 'benchmarks/classic/nbody/main.cml' },
    { name: 'merge_sort_pure', category: 'arrays', file: 'benchmarks/parallel/cases/merge_sort_pure.cml', args: ['--arg', 'n=50000', '--arg', 'block=16'] },
    { name: 'monte_carlo_pi', category: 'parallel', file: 'test/cases/para/core/monte_carlo_pi.cml' },
    { name: 'map_heavy', category: 'parallel', file: 'benchmarks/parallel/cases/map_heavy.cml' },
];

const selected = only.length ? PROGRAMS.filter((one) => only.includes(one.name)) : PROGRAMS;
if (!selected.length) {
    console.log(`value-repr readings: no program of the set matches '${only.join(',')}'.`);
    process.exit(2);
}
if (!fs.existsSync(bin)) {
    console.log(`value-repr readings: no binary at ${bin}. Build one first; the readings are a property of a build.`);
    process.exit(2);
}

// The allocation reading: the counters the run-time keeps, read from the report `std::profile` writes
// when the run ends. The report's `allocations` object counts what the Camel allocators served -- an
// object from the collected heap, an object from the permanent space, and the payload of a data block
// (`src/kernel/include/camel/profile/allocation.h`) -- and those counts are properties of the program
// and the build, not of the machine, which is why they are the criterion a value-representation change
// is judged by. `json=` puts the report in a file, which is the form read here: the text report prints
// per-operator rows, and a total summed from rows would be a second reading of the same thing.
function allocationRun(program, backend) {
    const report = path.join(os.tmpdir(), `value-repr-${process.pid}-${program.name}-${backend}.json`);
    fs.rmSync(report, { force: true });
    // `std::profile` is a pass written before the scheduler, like `std::stats`: after a scheduling
    // pass it never runs and the run leaves no report at all, which is a reading of the pipeline and
    // not of the program.
    const words = [
        ...(gc ? ['--gc', gc] : []),
        program.file,
        ...(program.args ?? []),
        `std::profile json="${report}"`,
        `std::${backend}`,
    ];
    const done = spawnSync(bin, words, { encoding: 'utf8', timeout: 30 * 60 * 1000 });
    const tail = (done.stderr ?? '').trim().split('\n').slice(-1)[0] ?? '';
    if (done.status !== 0 || !fs.existsSync(report)) {
        return { failed: `no report (exit ${done.status})${tail ? `; ${tail}` : ''}` };
    }
    let allocations;
    try {
        allocations = JSON.parse(fs.readFileSync(report, 'utf8')).allocations;
    } catch (error) {
        fs.rmSync(report, { force: true });
        return { failed: `the report is not JSON: ${error.message}` };
    }
    fs.rmSync(report, { force: true });
    if (!allocations) return { failed: 'the report carries no allocations section' };
    const { calls, blocks, bytes } = allocations;
    return { calls, blocks, bytes };
}

function readAllocations() {
    const rows = [];
    for (const program of selected) {
        const missing = !fs.existsSync(program.file);
        for (const backend of backends) {
            if (missing) {
                rows.push({ name: program.name, category: program.category, backend, missing: true });
                continue;
            }
            rows.push({ name: program.name, category: program.category, backend, entry: allocationRun(program, backend) });
        }
    }
    return rows;
}

if (allocMode) {
    const firstAlloc = readAllocations();
    const secondAlloc = twice ? readAllocations() : null;
    const describe = (row) =>
        row.missing
            ? 'missing'
            : row.entry.failed
              ? `failed: ${row.entry.failed}`
              : `${row.entry.calls}/${row.entry.blocks}/${row.entry.bytes}`;
    console.log(
        `value-repr allocation readings: ${selected.length} program(s) x ${backends.length} backend(s), ` +
            `binary ${path.relative(process.cwd(), bin) || bin}${gc ? `, --gc ${gc}` : ''}${twice ? ', read twice' : ''}`,
    );
    console.log(
        'value-repr readings: the counts are the run-time\'s own -- same build and same program give the same numbers on any machine.',
    );
    console.log('');
    console.log('| program | category | backend | allocation calls | data blocks | block bytes |');
    console.log('|---|---|---|---|---|---|');
    for (const row of firstAlloc) {
        if (row.missing) {
            console.log(`| ${row.name} | ${row.category} | ${row.backend} | missing | -- | -- |`);
            continue;
        }
        if (row.entry.failed) {
            console.log(`| ${row.name} | ${row.category} | ${row.backend} | failed: ${row.entry.failed} | -- | -- |`);
            continue;
        }
        console.log(
            `| ${row.name} | ${row.category} | ${row.backend} | ${row.entry.calls} | ${row.entry.blocks} | ${row.entry.bytes} |`,
        );
    }
    if (secondAlloc) {
        // A count that differs between two runs of one build is not a reading of the program; it is a
        // reading of something else (a table that was not reset, a counter written from two threads).
        const drifting = [];
        for (const row of firstAlloc) {
            const twin = secondAlloc.find((one) => one.name === row.name && one.backend === row.backend);
            if (!twin || row.missing || row.entry.failed || twin.missing || twin.entry.failed) continue;
            if (describe(row) !== describe(twin)) drifting.push(row);
        }
        console.log('');
        console.log(
            drifting.length === 0
                ? 'value-repr readings: the two passes agree, allocation count for allocation count (every program, every backend).'
                : `value-repr readings: ${drifting.length} program(s) changed their allocation count between two passes of one build -- ` +
                  drifting.map((row) => `${row.name}/${row.backend}`).join(', '),
        );
    }
    if (jsonOut) {
        fs.writeFileSync(jsonOut, `${JSON.stringify({ mode: 'alloc', bin, twice, rows: firstAlloc, second: secondAlloc }, null, 2)}\n`);
        console.log(`value-repr readings: wrote ${jsonOut}`);
    }
    process.exit(secondAlloc && secondAlloc.some((row, index) => describe(row) !== describe(firstAlloc[index])) ? 1 : 0);
}

// `perf stat` is the honest way to read instructions, and a machine that refuses it must not be read
// as a machine where a program executed no instructions.
function perfAllowed() {
    try {
        execFileSync('perf', ['stat', '-e', 'instructions', 'true'], { stdio: ['ignore', 'pipe', 'pipe'] });
        return true;
    } catch {
        return false;
    }
}
const canCountInstructions = perfAllowed();

// `/usr/bin/time` writes its own reading to a file of its choosing, because a child's stderr and its
// peak resident set would otherwise share one pipe and the number would be parsed out of the program's
// own output.
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'value-repr-readings-'));
let scratchIndex = 0;

function once(program, backend, gcSpec) {
    // The pass comes first and a pass argument after it, as the command line reads; a program whose
    // interface is a size keeps that size in the table so a reading says what it measured.
    const words = [program.file, `std::${backend}`, ...(program.args ?? [])];
    if (gcSpec) words.push('--gc', gcSpec);
    const at = path.join(scratch, `peak-${(scratchIndex += 1)}.txt`);
    const argv = ['-f', '%M', '-o', at, bin, ...words];
    const started = process.hrtime.bigint();
    execFileSync('/usr/bin/time', argv, { stdio: ['ignore', 'ignore', 'pipe'], timeout: 30 * 60 * 1000 });
    const wall = Number(process.hrtime.bigint() - started) / 1e9;
    let rssKb = NaN;
    try {
        const text = fs.readFileSync(at, 'utf8').trim();
        if (/^\d+$/.test(text)) rssKb = Number(text);
    } catch {
        rssKb = NaN;
    }
    fs.rmSync(at, { force: true });
    return { wall, rssKb };
}

function median(values) {
    const sorted = [...values].sort((a, b) => a - b);
    const mid = Math.floor(sorted.length / 2);
    return sorted.length % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
}

function readSet() {
    const rows = [];
    for (const program of selected) {
        const missing = !fs.existsSync(program.file);
        for (const backend of backends) {
            if (missing) {
                rows.push({ ...program, backend, missing: true, wall: NaN, rssKb: NaN, runs: [] });
                continue;
            }
            const runs = [];
            for (let index = 0; index < repeat; index += 1) {
                try {
                    runs.push(once(program, backend, gc));
                } catch (error) {
                    rows.push({ ...program, backend, failed: `${error.message ?? error}`.split('\n')[0], wall: NaN, rssKb: NaN, runs });
                    rssFailed = true;
                    break;
                }
            }
            if (runs.length === repeat) {
                const walls = runs.map((one) => one.wall);
                rows.push({
                    ...program,
                    backend,
                    wall: median(walls),
                    min: Math.min(...walls),
                    max: Math.max(...walls),
                    rssKb: median(runs.map((one) => one.rssKb).filter((one) => !Number.isNaN(one))),
                    runs: walls,
                });
            }
        }
    }
    return rows;
}

let rssFailed = false;
const first = readSet();
const second = twice ? readSet() : null;

const fmt = (value, digits = 3) => (Number.isNaN(value) ? 'not read' : value.toFixed(digits));
const spread = (row) => (Number.isNaN(row.wall) || !row.min ? 'n/a' : `${(((row.max - row.min) / row.wall) * 100).toFixed(1)}%`);

console.log(
    `value-repr readings: ${selected.length} program(s) x ${backends.length} backend(s), ${repeat} run(s) each, ` +
        `binary ${path.relative(process.cwd(), bin) || bin}${gc ? `, --gc ${gc}` : ''}${twice ? ', read twice' : ''}`,
);
if (!canCountInstructions) {
    console.log('value-repr readings: instructions not read -- perf refuses CPU event access on this machine (perf_event_paranoid).');
}
console.log('value-repr readings: moves and allocation counts not read -- nothing counts them on this build yet.');
console.log('');
console.log('| program | category | backend | wall s (median) | spread | peak rss MB | moves | instructions | allocations |');
console.log('|---|---|---|---|---|---|---|---|---|');
for (const row of first) {
    if (row.missing) {
        console.log(`| ${row.name} | ${row.category} | ${row.backend} | missing | -- | -- | not read | not read | not read |`);
        continue;
    }
    if (row.failed) {
        console.log(`| ${row.name} | ${row.category} | ${row.backend} | failed: ${row.failed} | -- | -- | not read | not read | not read |`);
        continue;
    }
    const rssMb = Number.isNaN(row.rssKb) ? 'not read' : (row.rssKb / 1024).toFixed(1);
    console.log(
        `| ${row.name} | ${row.category} | ${row.backend} | ${fmt(row.wall)} | ${spread(row)} | ${rssMb} | not read | not read | not read |`,
    );
}

if (second) {
    // The instrument's own stability: the same commit, read twice, per program. The plan asks for 3%,
    // and a program that moves more than that between two readings of one build was not measured.
    let worst = 0;
    console.log('');
    console.log('| program | backend | first median s | second median s | difference | within 3% |');
    console.log('|---|---|---|---|---|---|');
    for (const row of first) {
        const twin = second.find((one) => one.name === row.name && one.backend === row.backend);
        if (!twin || Number.isNaN(row.wall) || Number.isNaN(twin.wall)) {
            console.log(`| ${row.name} | ${row.backend} | not read | not read | -- | -- |`);
            continue;
        }
        const difference = Math.abs(twin.wall - row.wall) / row.wall;
        worst = Math.max(worst, difference);
        console.log(
            `| ${row.name} | ${row.backend} | ${fmt(row.wall)} | ${fmt(twin.wall)} | ${(difference * 100).toFixed(1)}% | ${difference <= 0.03 ? 'yes' : 'NO'} |`,
        );
    }
    console.log('');
    console.log(`value-repr readings: worst difference between two readings of one build: ${(worst * 100).toFixed(1)}% (the plan asks for 3%).`);
}

if (jsonOut) {
    fs.writeFileSync(jsonOut, `${JSON.stringify({ bin, repeat, gc, twice, rows: first, second }, null, 2)}\n`, 'utf8');
    console.log(`value-repr readings: written to ${jsonOut}`);
}

if (rssFailed) {
    console.log('value-repr readings: at least one program failed to run; its row says so rather than showing a zero.');
    process.exit(1);
}