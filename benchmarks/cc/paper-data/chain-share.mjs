// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The chain share of the runtime-cost table: how much building `loss->opt::cse->with_grad` costs
 * against one training step and against the run that follows it.
 *
 * Both numbers come from the same programme's own timers, printed by
 * `benchmarks/cc/paper-data/training-residual-chain-timed.cml`: that file is the training programme
 * with `time::timed` around the chain build, around every step call, and around the `train` call,
 * and the prints are outside the spans (`benchmarks/cc/paper-data/train-timed.cml` is the same
 * arrangement, and `docs/design-principles.cn.md` 3.4 says why a span is not a difference of two
 * clock readings). Nothing here instruments a copy: the reading is taken on the file in the tree,
 * so it is reproducible from the repository alone.
 *
 * Two shapes are run, because the chain's cost is in a different place in each and the table reads
 * both:
 *
 *   run                 the chain is built while the program runs, so its span is the chain's cost
 *                       and the ratios are the ones the table asks for;
 *   macro               `std::macro` builds the chain before the run, so the same span is a
 *                       constant and reads as nothing: the share of the run the build no longer
 *                       takes. This row is the contrast, not a second reading of the same thing.
 *
 * The untimed programme is run beside them and its `TRAIN` line must match the timed one's: if it
 * does not, the two files are not the same programme and the run stops instead of measuring
 * something else.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/chain-share.mjs [--camel BIN] [--repeats N]
 *        [--out runtime-cost.csv] [--meta chain-share.meta.json]
 *
 * Output: rows "chain/step" and "chain/main" for the run shape, a "chain/share-under-macro" row for
 * the contrast, and a meta document with every run behind them.
 */

import { spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
    const i = args.indexOf(`--${name}`);
    return i >= 0 && i + 1 < args.length ? args[i + 1] : fallback;
};

const here = dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const repo = resolve(here, '../../..');
const timedFile = resolve(opt('timed', join(here, 'training-residual-chain-timed.cml')));
const plainFile = resolve(opt('program', join(here, 'training-residual-chain.cml')));
const camel = resolve(opt('camel', join(repo, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')));
const repeats = Number(opt('repeats', '5'));
const outFile = resolve(opt('out', join(process.cwd(), 'runtime-cost.csv')));
const metaFile = resolve(opt('meta', join(process.cwd(), 'chain-share.meta.json')));

if (!existsSync(timedFile)) {
    console.error(`[chain-share] timed variant not found: ${timedFile}`);
    process.exit(2);
}
// The untimed programme is the file this directory's timed variant was made from. It is optional:
// the timed variant prints the same TRAIN line, and when the untimed file is not in this tree the
// check below is skipped rather than the run refused.
const havePlain = existsSync(plainFile);
if (!existsSync(camel)) {
    console.error(`[chain-share] camel binary not found: ${camel} (pass --camel, or build first)`);
    process.exit(2);
}

const SHAPES = {
    run: ['std::opt', 'std::run'],
    macro: ['std::macro', 'std::opt', 'std::run'],
};

function run(file, passList) {
    const proc = spawnSync(camel, [file, ...passList], { cwd: repo, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] });
    const lines = (proc.stdout ?? '').split('\n');
    const field = (prefix) => lines.find((l) => l.startsWith(prefix)) ?? null;
    return {
        rc: proc.status,
        train: field('TRAIN '),
        chain: field('TRAIN-CHAIN '),
        step: field('TRAIN-STEP '),
        main: field('TRAIN-MAIN '),
        stderr_tail: (proc.stderr ?? '').trim().split('\n').slice(-3).join('\n'),
    };
}

/** The numbers one timed run printed: nanoseconds for the spans, a count for the steps. */
function numbers(r) {
    const one = (line, key) => Number(new RegExp(`${key}=(-?[0-9.]+)`).exec(line ?? '')?.[1] ?? NaN);
    return {
        chain_ms: one(r.chain, 'ns') / 1e6,
        step_ms: one(r.step, 'ns') / 1e6,
        step_count: one(r.step, 'count'),
        main_ms: one(r.main, 'ns') / 1e6,
    };
}

const median = (xs) => {
    const s = [...xs].sort((a, b) => a - b);
    const m = s.length >> 1;
    return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2;
};
const spread = (xs) => ({ min: Math.min(...xs), max: Math.max(...xs), median: median(xs) });

// One untimed run of each file first: the two files must be the same programme, and the run shapes
// must print the same training result, or nothing below means what it says.
const plainRun = havePlain ? run(plainFile, SHAPES.run) : null;
const timedUntimed = run(timedFile, SHAPES.run);
if ((plainRun && plainRun.rc !== 0) || timedUntimed.rc !== 0) {
    console.error(`[chain-share] a run failed (plain rc=${plainRun?.rc}, timed rc=${timedUntimed.rc}):\n${plainRun?.stderr_tail || timedUntimed.stderr_tail}`);
    process.exit(1);
}
if (plainRun && plainRun.train !== timedUntimed.train) {
    console.error('[chain-share] the two files are not the same programme: their TRAIN lines differ');
    console.error(`  plain: ${plainRun.train}`);
    console.error(`  timed: ${timedUntimed.train}`);
    process.exit(3);
}

const measured = { run: [], macro: [] };
for (let i = 0; i < repeats; ++i) {
    for (const shape of ['run', 'macro']) {
        const r = run(timedFile, SHAPES[shape]);
        if (r.rc !== 0 || !r.chain || !r.step || !r.main) {
            console.error(`[chain-share] the ${shape} shape failed (rc=${r.rc}):\n${r.stderr_tail}`);
            process.exit(1);
        }
        measured[shape].push({ ...r, ...numbers(r) });
    }
}

const pick = (shape, key) => measured[shape].map((m) => m[key]);
const runChain = spread(pick('run', 'chain_ms'));
const runStep = spread(pick('run', 'step_ms').map((total, i) => total / measured.run[i].step_count));
const runMain = spread(pick('run', 'main_ms'));
const macroChain = spread(pick('macro', 'chain_ms'));
const macroMain = spread(pick('macro', 'main_ms'));

const perStep = runChain.median / runStep.median;
const perMain = runChain.median / runMain.median;
const perMainUnderMacro = macroChain.median / macroMain.median;

// The chain, the steps and the interval are three spans of the same run: the first two are parts of
// the third, and a run where they do not add up is one where the timers measure something else.
const coherence = measured.run.map((m) => (m.chain_ms + m.step_ms) / m.main_ms);
const coherent = coherence.every((c) => c > 0.9 && c < 1.1);

const rows = [
    {
        metric: 'chain/step',
        value: perStep.toFixed(6),
        numerator: runChain.median,
        denominator: runStep.median,
        spread: runChain,
        note: 'chain = TRAIN-CHAIN, step = TRAIN-STEP over its count, both printed by the timed variant under std::opt std::run',
    },
    {
        metric: 'chain/main',
        value: perMain.toFixed(6),
        numerator: runChain.median,
        denominator: runMain.median,
        spread: runChain,
        note: 'chain = TRAIN-CHAIN, main = TRAIN-MAIN, both printed by the timed variant under std::opt std::run',
    },
    {
        metric: 'chain/share-under-macro',
        value: perMainUnderMacro.toFixed(6),
        numerator: macroChain.median,
        denominator: macroMain.median,
        spread: macroChain,
        note: 'the same programme under std::macro: the pass builds the chain before the run, so TRAIN-CHAIN is what the run no longer spends on it',
    },
];

const csv = [
    'metric,value,unit,numerator_ms,denominator_ms,repeats,median_ms,min_ms,max_ms,note',
    ...rows.map((r) =>
        [
            r.metric,
            r.value,
            'ratio',
            r.numerator.toFixed(3),
            r.denominator.toFixed(3),
            repeats,
            r.spread.median.toFixed(3),
            r.spread.min.toFixed(3),
            r.spread.max.toFixed(3),
            r.note,
        ].join(','),
    ),
].join('\n');

mkdirSync(dirname(outFile), { recursive: true });
writeFileSync(outFile, csv + '\n');

const meta = {
    reading: 'chain share of the training run (runtime-cost table)',
    timed_variant: timedFile,
    timed_variant_sha256: createHash('sha256').update(readFileSync(timedFile)).digest('hex'),
    program: plainFile,
    program_sha256: havePlain ? createHash('sha256').update(readFileSync(plainFile)).digest('hex') : null,
    camel,
    shapes: SHAPES,
    metric: {
        chain: 'TRAIN-CHAIN, nanoseconds, time::timed around the chain build',
        step: 'TRAIN-STEP, nanoseconds summed over the loop, divided by its own count',
        main: 'TRAIN-MAIN, nanoseconds, time::timed around the train call',
        note: 'every number is printed by the timed variant; no copy is instrumented and no clock difference is taken',
    },
    train_line: timedUntimed.train,
    programme_checked: havePlain ? plainRun.train === timedUntimed.train : null,
    repeats,
    runs: measured,
    spreads_ms: {
        chain: runChain,
        step: runStep,
        main: runMain,
        chain_under_macro: macroChain,
        main_under_macro: macroMain,
    },
    ratios: { per_step: perStep, per_main: perMain, per_main_under_macro: perMainUnderMacro },
    coherence: { chain_plus_steps_over_main: coherence, within_ten_percent: coherent },
    caveats: [
        coherent ? null : 'the chain and the steps do not add up to the timed interval within ten percent: read the parts, not the ratios',
        'the share under std::macro is a contrast: the chain is built at compile time there, so the span is the constant that is left',
    ].filter(Boolean),
    note: 'the reading is reproducible from the repository',
};
writeFileSync(metaFile, JSON.stringify(meta, null, 2) + '\n');

console.log(`run:   chain ${runChain.median.toFixed(3)} ms  step ${runStep.median.toFixed(3)} ms  main ${runMain.median.toFixed(3)} ms`);
console.log(`macro: chain ${macroChain.median.toFixed(3)} ms  main ${macroMain.median.toFixed(3)} ms`);
for (const r of rows) console.log(`${r.metric.padEnd(22)} ${r.value}`);
if (!coherent) console.log('[chain-share] the parts do not add up to the interval: see the caveats');
console.log(`wrote ${outFile}`);
console.log(`wrote ${metaFile}`);