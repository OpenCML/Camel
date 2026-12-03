// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The chain the run builds against the whole program's optimizer: how long building
 * `loss->opt::cse->with_grad` costs, and how long `std::opt` over the built graph costs.
 *
 * One programme, three pipelines, one loop of repetitions. The programme is
 * `benchmarks/cc/paper-data/training-residual-chain-timed.cml`, whose own `time::timed` spans are
 * the in-program numbers; the file in the tree is run, no copy is instrumented.
 *
 * Two sides, two different amounts of work, and the same account of what the clock is paying for:
 *
 *   chain       building the chain: the programme's own span, in the shape where the build happens
 *               while the program runs (`std::run`). It is the whole of the build and nothing is
 *               subtracted from it. Under `std::macro` the pass builds the chain before the run, so
 *               that same span is a constant of a few microseconds; what that shape pays for the
 *               build is the ahead-of-run evaluation phase, which the meta document records beside
 *               the two modes (`macro_eval_ms`) because every other graph the pass builds is inside
 *               it too -- it is not offered as the chain's own number. The span under macro is the
 *               residue of a constant evaluation: the build moved out of the run, it did not get
 *               cheaper, and the two readings are not a decomposition of one cost.
 *   whole_opt   the standard optimizer over the graph the pass built, read as
 *               `wall(std::macro std::opt std::run) - wall(std::macro std::run)`: the two runs are
 *               the same programme with the same graph and the same body, so everything but the
 *               optimizer cancels. The optimizer's own load (its module and registration, measured
 *               as `wall(std::nop std::opt) - wall(std::nop)`) is subtracted from that difference,
 *               so the number is the rewriting and not the loading.
 *
 * Which is why the CSV carries `load1` beside every row: it is the load-only wall of that
 * repetition (`std::nop`: parse and load the stdlib, nothing built and nothing run), the same
 * number for both modes of a repetition. The optimizer side is a difference taken against it; the
 * chain side is a span and needs no baseline, so its `load1` is there to show what the process cost
 * before any work of the programme happened.
 *
 * The same repetitions also read the step-time side: the programme prints one steady step timed
 * alone (`TRAIN-STEP-STEADY`, warm-up first), and its median over the repetitions with a 95%
 * bootstrap interval is what a step-time table wants. The three pipelines alternate round by round,
 * so the ratios between them are paired: `std::run`, `std::macro std::run`, and
 * `std::macro std::opt std::run`. The two absolute medians a reading must carry are the first and
 * the last.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/chain-vs-whole-opt.mjs [--camel BIN] [--reps N] [--tag NAME]
 *        [--out chain-vs-whole-opt.csv] [--steps step-time.csv] [--meta chain-vs-whole-opt.meta.json]
 *
 * Output: the chain/whole_opt CSV, the step-time CSV, and a meta document with every run behind
 * them, the commands as they were run, the machine, the tree and the binary.
 */

import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { cpus, hostname, totalmem } from 'node:os';
import { dirname, join, resolve } from 'node:path';

import { pairedRatio, summarise } from './timing-shared.mjs';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
    const i = args.indexOf(`--${name}`);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : fallback;
};

const here = dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const repo = resolve(here, '../../..');
const program = resolve(opt('program', join(here, 'training-residual-chain-timed.cml')));
const camel = resolve(opt('camel', join(repo, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')));
const reps = Number(opt('reps', '7'));
const tag = opt('tag', 'prelim');
const outFile = resolve(opt('out', join(process.cwd(), 'chain-vs-whole-opt.csv')));
const stepsFile = resolve(opt('steps', join(process.cwd(), 'step-time.csv')));
const metaFile = resolve(opt('meta', join(process.cwd(), 'chain-vs-whole-opt.meta.json')));

if (!existsSync(program)) {
    console.error(`[chain-vs-whole-opt] the timed programme is not in this tree: ${program}`);
    process.exit(2);
}
if (!existsSync(camel)) {
    console.error(`[chain-vs-whole-opt] camel binary not found: ${camel} (pass --camel, or build first)`);
    process.exit(2);
}

/** The path as it is written in the tree, so a recorded command line carries no root of a machine. */
function inTree(path) {
    if (!path.startsWith(repo)) return path;
    return path.slice(repo.length).replace(/^[\\/]/, '').replace(/\\/g, '/');
}

const PIPELINES = {
    run: ['std::run'],
    macro: ['std::macro', 'std::run'],
    'macro+opt': ['std::macro', 'std::opt', 'std::run'],
};

function run(passList) {
    const started = process.hrtime.bigint();
    const proc = spawnSync(camel, [program, ...passList], {
        cwd: repo,
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
        maxBuffer: 64 * 1024 * 1024,
    });
    const wallMs = Number(process.hrtime.bigint() - started) / 1e6;
    const lines = (proc.stdout ?? '').split(/\r?\n/);
    const field = (prefix) => lines.find((l) => l.startsWith(prefix)) ?? null;
    const number = (prefix, name) => {
        const line = field(prefix);
        if (!line) return null;
        const m = new RegExp(`${name}=(-?\\d+)`).exec(line);
        return m ? Number(m[1]) : null;
    };
    return {
        rc: proc.status,
        wallMs,
        pid: proc.pid ?? null,
        command: `camel ${inTree(program)} ${passList.join(' ')}`,
        train: field('TRAIN '),
        chainNs: number('TRAIN-CHAIN ', 'ns'),
        stepNs: number('TRAIN-STEP ', 'ns'),
        stepCount: number('TRAIN-STEP ', 'count'),
        steadyNs: number('TRAIN-STEP-STEADY ', 'ns'),
        mainNs: number('TRAIN-MAIN ', 'ns'),
        stderr_tail: (proc.stderr ?? '').trim().split(/\r?\n/).slice(-3).join('\n'),
    };
}

const stderrOf = (r) => (r.rc === 0 ? '' : ` (exit ${r.rc}) ${r.stderr_tail}`);

// One repetition: the load-only baseline, the optimizer's load, the macro run, the macro+opt run,
// and the in-program chain as the cross-check. The order flips every repetition so drift in the
// machine touches the two sides alike.
const rounds = [];
for (let rep = 0; rep < reps; rep++) {
    const steps = [
        () => run(['std::nop']),
        () => run(['std::nop', 'std::opt']),
        () => run([...PIPELINES.macro]),
        () => run([...PIPELINES['macro+opt']]),
        () => run([...PIPELINES.run]),
    ];
    if (rep % 2 === 1) steps.reverse();
    const done = {};
    for (const step of steps) {
        const r = step();
        if (r.rc !== 0) {
            console.error(`[chain-vs-whole-opt] a run did not finish${stderrOf(r)}: ${r.command}`);
            process.exit(3);
        }
        done[r.command] = r;
    }
    const nop = done[`camel ${inTree(program)} std::nop`];
    const nopOpt = done[`camel ${inTree(program)} std::nop std::opt`];
    const macro = done[`camel ${inTree(program)} ${PIPELINES.macro.join(' ')}`];
    const macroOpt = done[`camel ${inTree(program)} ${PIPELINES['macro+opt'].join(' ')}`];
    const plain = done[`camel ${inTree(program)} ${PIPELINES.run.join(' ')}`];
    if (macro.mainNs === null || macroOpt.mainNs === null || macro.chainNs === null) {
        console.error('[chain-vs-whole-opt] a run did not print the timed spans its command names');
        process.exit(3);
    }
    const loadOptMs = nopOpt.wallMs - nop.wallMs;
    // The chain, as the the run pays for it: the programme's own span around the build, taken in
    // the shape where the build happens while the program runs (`std::run`). Under `std::macro` the
    // pass builds it before the run, so that span is a constant of a few microseconds -- the
    // reading of the hoisted build is the ahead-of-run evaluation phase below, which is a different
    // quantity and is recorded as one.
    const chainMs = plain.chainNs / 1e6;
    // The optimizer, as the difference of the two macro shapes, minus the optimizer's own load.
    const wholeOptMs = macroOpt.wallMs - macro.wallMs - loadOptMs;
    // What the pass's ahead-of-run evaluation costs in the macro shape: everything the run cost,
    // minus the load-only baseline, minus the body the programme timed itself. The chain's build is
    // inside it, and so is every other graph the pass builds ahead of the run.
    const macroEvalMs = macro.wallMs - nop.wallMs - macro.mainNs / 1e6;
    rounds.push({
        rep,
        load1: nop.wallMs,
        load_opt: loadOptMs,
        chain_ms: chainMs,
        macro_eval_ms: macroEvalMs,
        whole_opt_ms: wholeOptMs,
        wall_nop: nop.wallMs,
        wall_nop_opt: nopOpt.wallMs,
        wall_macro_run: macro.wallMs,
        wall_macro_opt_run: macroOpt.wallMs,
        wall_std_run: plain.wallMs,
        pid_macro_run: macro.pid,
        pid_chain: plain.pid,
        pid_macro_opt_run: macroOpt.pid,
        pid_std_run: plain.pid,
        spans: {
            macro: { chain: macro.chainNs, step: macro.stepNs, count: macro.stepCount, steady: macro.steadyNs, main: macro.mainNs },
            'macro+opt': { chain: macroOpt.chainNs, step: macroOpt.stepNs, count: macroOpt.stepCount, steady: macroOpt.steadyNs, main: macroOpt.mainNs },
            run: { chain: plain.chainNs, step: plain.stepNs, count: plain.stepCount, steady: plain.steadyNs, main: plain.mainNs },
        },
        train: { macro: macro.train, 'macro+opt': macroOpt.train, run: plain.train },
    });
}

// The programme must be the same programme in all three pipelines: the training result is what
// says so, and it is also what the untimed file prints.
const trains = new Set(rounds.flatMap((r) => [r.train.macro, r.train['macro+opt'], r.train.run]));
if (trains.size !== 1 || [...trains][0] === null) {
    console.error(`[chain-vs-whole-opt] the three pipelines did not print the same TRAIN line: ${[...trains].join(' | ')}`);
    process.exit(3);
}

const chainValues = rounds.map((r) => r.chain_ms);
const wholeValues = rounds.map((r) => r.whole_opt_ms);
const macroEvalStat = summarise(rounds.map((r) => r.macro_eval_ms), { discard: 1 });
const chainStat = summarise(chainValues, { discard: 1 });
const wholeStat = summarise(wholeValues, { discard: 1 });
const ratio = pairedRatio(chainValues.slice(1), wholeValues.slice(1));

const steadyOf = (name) => rounds.map((r) => r.spans[name].steady);
const steady = { run: summarise(steadyOf('run'), { discard: 1 }) };
for (const name of ['macro', 'macro+opt']) steady[name] = summarise(steadyOf(name), { discard: 1 });
const stepRatio = {
    'macro+opt/run': pairedRatio(steadyOf('macro+opt').slice(1), steadyOf('run').slice(1)),
    'macro/run': pairedRatio(steadyOf('macro').slice(1), steadyOf('run').slice(1)),
    'macro+opt/macro': pairedRatio(steadyOf('macro+opt').slice(1), steadyOf('macro').slice(1)),
};

const rows = ['program,mode,rep,ms,load1,pid'];
for (const r of rounds) {
    rows.push(`${inTree(program)},chain,${r.rep},${r.chain_ms.toFixed(3)},${r.load1.toFixed(3)},${r.pid_chain}`);
    rows.push(`${inTree(program)},whole_opt,${r.rep},${r.whole_opt_ms.toFixed(3)},${r.load1.toFixed(3)},${r.pid_macro_opt_run}`);
}
const stepRows = ['program,pipeline,rep,steady_ns'];
for (const r of rounds) {
    for (const name of ['run', 'macro', 'macro+opt']) stepRows.push(`${inTree(program)},${name},${r.rep},${r.spans[name].steady}`);
}

const git = (a) => spawnSync('git', a, { cwd: repo, encoding: 'utf8' }).stdout?.trim() ?? '';
const meta = {
    reading: 'chain-vs-whole-opt',
    tag,
    program: inTree(program),
    program_sha256: createHash('sha256').update(readFileSync(program)).digest('hex'),
    camel: inTree(camel),
    camel_sha256: createHash('sha256').update(readFileSync(camel)).digest('hex'),
    tree: { head: git(['rev-parse', 'HEAD']), dirty: git(['status', '--porcelain']) !== '' },
    machine: {
        host: hostname(),
        cpu: cpus()[0]?.model ?? 'unknown',
        cores: cpus().length,
        memory_gib: Math.round((totalmem() / 1024 ** 3) * 10) / 10,
        platform: `${process.platform}-${process.arch}`,
    },
    repetitions: reps,
    discarded: 'the first repetition of each mode (cold: caches, page faults, the first process)',
    method: {
        chain: 'the programme\'s own `TRAIN-CHAIN` span (ns, printed by the file), taken in the shape where the chain is built while the program runs: `std::run`. It is the chain the run starts with, and the span is the whole of that build -- nothing is subtracted from it',
        chain_formula: 'chain = TRAIN-CHAIN of the `std::run` shape (ns / 1e6), as the file prints it. `macro_eval_ms` is a separate quantity and is never added to it, and the two are not a decomposition of one cost',
        whole_opt: 'process wall of `std::macro std::opt std::run` minus the process wall of `std::macro std::run`, minus the optimizer\'s own load (`std::nop std::opt` minus `std::nop`)',
        whole_opt_formula: 'whole_opt = wall(std::macro std::opt std::run) - wall(std::macro std::run) - (wall(std::nop std::opt) - wall(std::nop))',
        span_under_macro: 'the span under macro is the residue of a constant evaluation: the pass built the chain before the run, so what that span sees is the constant that is left (a few microseconds), not a cheaper build of the chain -- nothing about the build got cheaper, it moved',
        macro_eval_phase: 'the pass builds the chain before the run, so in the `std::macro std::run` shape its own span is a constant of a few microseconds (recorded as chain_span_under_macro_ns); what that shape pays for the build is the ahead-of-run evaluation phase, recorded beside the two modes as macro_eval_ms and not offered as the chain\'s own number, because every other graph the pass builds ahead of the run is inside it too',
        why_the_chain_is_read_in_the_run_shape: 'under `std::macro` the build has already happened when the program starts, so the file\'s own span cannot see it; the `std::run` shape measures the same build where it happens, and the two shapes print the same `TRAIN` line, so they are the same programme computed two ways',
        load1: 'the load-only wall of the same repetition (`std::nop`): parse and load the stdlib, nothing built and nothing run; recorded beside every row because it is the baseline both differences are taken against',
        order: 'the runs of a repetition are made in one order and the reverse of it alternately, so drift in the machine touches the two sides alike',
        statistics: 'median over the repetitions after the first is discarded, 95% percentile bootstrap interval (10000 resamples), ratios paired by repetition; the two absolute medians a table must carry are std::run and std::macro std::opt std::run',
        window: 'timings are only comparable inside one machine and one window; the tag says whether this reading is preliminary or taken in the frozen window',
    },
    result: {
        chain_ms: { median: chainStat.median, lo95: chainStat.lo95, hi95: chainStat.hi95, n: chainStat.n, values: chainStat.values, discarded: chainStat.discarded_values },
        whole_opt_ms: { median: wholeStat.median, lo95: wholeStat.lo95, hi95: wholeStat.hi95, n: wholeStat.n, values: wholeStat.values, discarded: wholeStat.discarded_values },
        ratio_chain_over_whole_opt: ratio,
        macro_eval_ms: { median: macroEvalStat.median, lo95: macroEvalStat.lo95, hi95: macroEvalStat.hi95, n: macroEvalStat.n, values: macroEvalStat.values, discarded: macroEvalStat.discarded_values },
        step_ms: {
            std_run: steady.run,
            std_macro: steady.macro,
            std_macro_opt: steady['macro+opt'],
            ratios: stepRatio,
        },
        chain_span_under_std_run_ns: rounds.map((r) => r.spans.run.chain),
        chain_span_under_macro_ns: rounds.map((r) => r.spans.macro.chain),
    },
    rounds,
};

for (const file of [outFile, stepsFile, metaFile]) mkdirSync(dirname(file), { recursive: true });
writeFileSync(outFile, rows.join('\n') + '\n');
writeFileSync(stepsFile, stepRows.join('\n') + '\n');
writeFileSync(metaFile, JSON.stringify(meta, null, 2) + '\n');

const ms = (v) => (v === null ? 'n/a' : v.toFixed(3));
console.log(`[chain-vs-whole-opt] ${rounds.length} repetitions, tag ${tag}`);
console.log(`[chain-vs-whole-opt] chain      ${ms(chainStat.median)} ms  [${ms(chainStat.lo95)}, ${ms(chainStat.hi95)}]  n=${chainStat.n}`);
console.log(`[chain-vs-whole-opt] whole_opt  ${ms(wholeStat.median)} ms  [${ms(wholeStat.lo95)}, ${ms(wholeStat.hi95)}]  n=${wholeStat.n}`);
console.log(`[chain-vs-whole-opt] chain/whole_opt ${ratio.ratio === null ? 'n/a' : ratio.ratio.toFixed(3)}  [${ratio.lo === null ? 'n/a' : ratio.lo.toFixed(3)}, ${ratio.hi === null ? 'n/a' : ratio.hi.toFixed(3)}]`);
console.log(`[chain-vs-whole-opt] macro eval ${ms(macroEvalStat.median)} ms  [${ms(macroEvalStat.lo95)}, ${ms(macroEvalStat.hi95)}]  (the ahead-of-run evaluation, the chain's build inside it -- not the chain's own number)`);
for (const name of ['run', 'macro', 'macro+opt']) {
    const s = steady[name];
    console.log(`[chain-vs-whole-opt] step ${name.padEnd(9)} ${ms((s.median ?? 0) / 1e6)} ms  [${ms((s.lo95 ?? 0) / 1e6)}, ${ms((s.hi95 ?? 0) / 1e6)}]  n=${s.n}`);
}
for (const [name, r] of Object.entries(stepRatio)) {
    console.log(`[chain-vs-whole-opt] step ratio ${name} ${r.ratio === null ? 'n/a' : r.ratio.toFixed(3)}  [${r.lo === null ? 'n/a' : r.lo.toFixed(3)}, ${r.hi === null ? 'n/a' : r.hi.toFixed(3)}]`);
}
console.log(`[chain-vs-whole-opt] ${outFile}`);
console.log(`[chain-vs-whole-opt] ${stepsFile}`);
console.log(`[chain-vs-whole-opt] ${metaFile}`);