#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The manual entry point for performance measurement.
//
// The perf layer is deliberately outside `--changed` and outside `npm run test` (section 6,
// test/plan-selection.json): its plans are long, two of them hold gigabytes, four compare against
// PyTorch, and a threshold on a shared host reds for being busy. The consequence is that nothing
// notices a performance regression. This script is the older of the two measurement entries: it
// measures the plans whose cost allows a measurement to be repeated, and it prints what it measured.
// **It does not judge.** The one criterion is the ratio gate: `node scripts/perf-run.mjs` measures a
// round against the anchor, writes `test/selection/perf-ratios.json` and judges a case by its ratio.
//
//   node scripts/perf-gate.mjs                  measure the gateable plans and print the numbers
//   node scripts/perf-gate.mjs --list            every perf plan, and why each is in or out
//   node scripts/perf-gate.mjs --reps 9
//   node scripts/perf-gate.mjs --plans perf.startup --json
//
// What it measures is the exact commands the gateable plans time, not the plan runner around them.
// Every repetition is one fresh `camel` process; the repetitions are interleaved (round by round,
// with the order rotated each round) so that a change in the host's load hits every case alike, and
// the reading is the median of the repetitions, never a single run.
//
// Two numbers per repetition: the wall clock, and on Linux the child's own CPU time (user+system),
// read from the `cutime`/`cstime` fields of /proc/self/stat around the child. Wall clock is what a
// user waits; CPU time is what the work costs. A case whose child CPU is at least 250 ms is read on
// CPU, where the 10 ms tick of /proc is a few percent at most; a shorter one is read on the wall
// clock, where the spread is the protection. Both are printed with their p10..p90.
//
// Exit codes: 0 measured, 2 a usage error or a refused plan, 3 a measured command failed. There is
// no "regression" exit code here any more: a red is the ratio gate's to say, and this script prints
// the numbers that gate is about.
//
// The plans this script refuses are refused by name, with the policy that keeps them out of every
// gate. `--list` prints the whole classification, and docs/test-plans.md "Performance measurement"
// states the rule.

import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../test/tools/camel-arg.mjs'

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
// /proc/self/stat reports children in USER_HZ ticks, which is 100 on every Linux architecture.
const CLOCK_TICKS = 100
// Below this, one /proc tick is more than a percent of the number, so the wall clock is the read.
const CPU_METRIC_MIN_MS = 250
const DEFAULT_REPS = 5
const DEFAULT_WARMUP = 1
const CHILD_TIMEOUT_MS = 900000
// The cheap cases of perf.startup are milliseconds: their spread is the whole verdict, so they take
// at least this many samples even when --reps is small (test/tools/startup-cost.mjs reads the same
// four commands in CPU time and takes five samples of twelve runs each). Four commands x 21 runs cost
// about two seconds.
const MIN_REPS_WALL_CASE = 21

const REGISTRY_ALL = path.join(REPO_ROOT, 'test', 'cases', 'modules', 'stdlib', 'registry_all.cml')
const IMPORTS_NOTHING = path.join(REPO_ROOT, 'test', 'cases', 'perf', 'startup', 'imports_nothing.cml')
const FIB_RECURSIVE = path.join(REPO_ROOT, 'test', 'cases', 'perf', 'fib_recursive.cml')

// agents/test.md, "Test Execution": the sentence this script quotes when it refuses a plan.
const POLICY =
    'agents/test.md: "the GC poison sweep, the GC stress plans (`gc.collection_trees_*`, ' +
    '`gc_elder_*`), the progen random-program checks, the PyTorch comparisons and the perf/timeit ' +
    'plans are heavy: they saturate every core for minutes and are worth running only at a ' +
    'milestone, by the coordinator, on a quiet machine."'

// The plans of test/plans/perf (classified them; classified the four the list had
// missed and made the check below a property of the directory): what each one measures, what it
// costs on the shared host, whether it already has a baseline or a ceiling of its own, and whether
// this gate can take it. `cases` exist only for the gateable plans: the argv is the plan's own
// command, so the number the gate reads is the number the plan reads. The costs are the plan
// comments' own measurements plus one run of each gateable plan, and the plan's own bounds
// for the plans this classification did not run; the report has the evidence.
const PLANS = [
    {
        id: 'perf.startup',
        file: 'test/plans/perf/startup.plan.toml',
        gateable: true,
        measures:
            'everything camel does before the program runs: the process (--version), a one-line ' +
            'program, inspect --ops over the whole standard library, and the same imports on the run path',
        cost: 'a few seconds per repetition: the whole plan is 2.1 s',
        own:
            'no absolute ceiling judges this plan: each of its four commands and both of the ' +
            'declaration numbers is a row of the ratio table (startup.cost, startup.inspect_ops, ' +
            'startup.imports_all, startup.per_declaration, startup.total), so the ceiling the tool ' +
            'prints is recorded and the table judges -- the constants in CPU milliseconds were the ' +
            'second judge D-1206-27 retired. The measurement stays CPU time, not the wall clock, and ' +
            'declaration.cost keeps the structural assertion that no (phase, module) repeats in a ' +
            'round; the compile-work share retired with the old rule.',        cases: [
            {
                name: 'startup.version',
                // The process itself: dynamic loading and argument parsing, with no Context.
                argv: (camel) => [camel, '--version'],
                minReps: MIN_REPS_WALL_CASE,
            },
            {
                name: 'startup.imports_nothing',
                // The smallest compile and run: Context, builtin modules, one parse, one std::nvm.
                argv: (camel) => [camel, IMPORTS_NOTHING, 'std::nvm'],
                minReps: MIN_REPS_WALL_CASE,
            },
            {
                name: 'startup.inspect_ops',
                // Where the declaration modules (stdlib/<module>.cml) are parsed and compiled.
                argv: (camel) => [camel, 'inspect', '--ops', REGISTRY_ALL],
                minReps: MIN_REPS_WALL_CASE,
            },
            {
                name: 'startup.imports_all',
                // The same imports on the run path instead of the operator listing.
                argv: (camel) => [camel, REGISTRY_ALL, 'std::nvm'],
                minReps: MIN_REPS_WALL_CASE,
            },
        ],
    },
    {
        id: 'perf.fib',
        file: 'test/plans/perf/fib.plan.toml',
        gateable: true,
        measures:
            'recursive Fibonacci timed with --timeit on nvm, fvm and jit, each also after ' +
            'std::cxx::inline (ten timed iterations per case)',
        cost: 'about 11 s per repetition for all six cases',
        own: 'no budget: the plan records the means and its header says why the old budgets were dropped',
        cases: [
            { name: 'fib.nvm_timeit', argv: (camel) => timeit(camel, 'std::nvm', false) },
            { name: 'fib.inline_nvm_timeit', argv: (camel) => timeit(camel, 'std::nvm', true) },
            { name: 'fib.fvm_timeit', argv: (camel) => timeit(camel, 'std::fvm', false) },
            { name: 'fib.inline_fvm_timeit', argv: (camel) => timeit(camel, 'std::fvm', true) },
            { name: 'fib.jit_timeit', argv: (camel) => timeit(camel, 'std::jit', false) },
            { name: 'fib.inline_jit_timeit', argv: (camel) => timeit(camel, 'std::jit', true) },
        ],
    },
    {
        id: 'perf.para',
        file: 'test/plans/perf/para.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            'an Asian option Monte Carlo, a 100M-element mergesort and a Monte Carlo pi estimator, ' +
            'one timed iteration each on std::nvm and std::prl',
        cost:
            '178.7 s for one repetition of all six cases; asian_option_mc.nvm alone is ' +
            '67.5 s, and merge_sort holds 3.8 GB (nvm) or 11.9 GB (prl) resident',
        own: 'no budget; the plan has timeouts only',
    },
    {
        id: 'perf.para_speedup',
        file: 'test/plans/perf/para_speedup.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            'the cheap half of the parallel benchmark, as a property: monte_carlo_pi timed once on ' +
            'std::nvm and once on std::prl in the same run, asserting the speed-up of the parallel ' +
            'side, that it really used more than one core and that the serial side did not (the ' +
            'rule, "perf-para-gate")',
        cost:
            '68.1-112.7 s for one run on the reference host on 2026-10-23, tracking the serial ' +
            "side's share of a loaded host: the serial side is 63.5-77.2 s of that and the parallel " +
            'side 4.4-4.8 s',
        own:
            'yes, and it is the only reader that must be: the assertion is the ratio of the two ' +
            'sides measured in the run, with each side\'s CPU time printed and not gated. A stored ' +
            'baseline is what the rule replaced, so this gate compares nothing here',
    },
    {
        id: 'perf.gemm_threads',
        file: 'test/plans/perf/gemm_threads.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            'the library GEMM\'s thread curve inside one process: six thread counts over the seven ' +
            'shapes of the naive-in-expert-out sweep and both implementations, every point printed ' +
            'and finite (the plan asserts no duration)',
        cost:
            'the plan\'s own bound is 300 s; one process allocates the operands once and visits every ' +
            'thread count once, and the same program recorded twelve interleaved rounds in ' +
            'examples/models/naive-in-expert-out/results/2026-10-23-gemm-thread-budget-linux.json',
        own:
            'yes, in the run: the curve is a same-run comparison (`set_num_threads(t)` inside one ' +
            'process, one copy of the operands, one round), and what it pins is that every point of ' +
            'the curve was measured -- a missing or zeroed point is a defect of the harness',
    },
    {
        id: 'perf.gemm_canonical_shapes',
        file: 'test/plans/perf/gemm_canonical_shapes.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            'the canonical (blocked) GEMM\'s rate at the d=256 step\'s shapes, one thread: six shapes ' +
            'over three rounds, plus the same 128x128x128 product written as ' +
            'broadcast-multiply-and-reduce as the reference',
        cost:
            'the plan\'s own bound is 300 s; one process, one thread, three rounds of seven products',
        own:
            'yes, in the run: the canonical kernel must stay 5x the unblocked reference formulation ' +
            'of the same round, and every shape must print a finite positive rate; the plan records ' +
            'the absolute GFLOP/s next to the sweep and says a wall-clock budget here would measure ' +
            'the neighbours',
    },
    {
        id: 'perf.step_budget',
        file: 'test/plans/perf/step_budget.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            'one d=256 training step: `count` (the operator calls one round issues), `elementwise` ' +
            '(one allocator block per call) and `budget` (the step\'s CPU time from two run lengths, ' +
            'its profiled phases and the residual)',
        cost:
            'the plan\'s own bounds are 300 s for the two count guards and 1800 s for `budget`; the ' +
            'step itself costs 62-64 ms of CPU time, and `budget` profiles it and its two phases',
        own:
            'yes: counts, one block per call, and the structural invariants of the budget (every ' +
            'phase\'s rows account for the round mean, the residual stays small); the absolute ' +
            'numbers are recorded, not asserted, because a shared host moved one step\'s wall ' +
            'between 65 and 159 ms',
    },
    {
        id: 'perf.reduce_layout',
        file: 'test/plans/perf/reduce_layout.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            'one reduction or layout operator at a time at the d=256 step\'s shapes: `count` pins the ' +
            'calls a round issues, `sum_to`\'s one block per call and the pinned checksum; `ops` ' +
            'profiles each shape SAMPLES times and reads every row against a reference kernel of the ' +
            'same shape in the same run, the whole procedure repeated at another round count as the ' +
            'null control',
        cost:
            'the plan\'s own bounds are 600 s for `count` and 1800 s for `ops`; `ops` is five samples ' +
            'of seven shapes at two round counts, each 2048/2049 rounds of one expression\'s forward ' +
            'and backward',
        own:
            'yes, and it is a ratio inside one run: a row is judged by its share of the round and ' +
            'read against a reference kernel of the same shape in the same run; the plan says the ' +
            'wall times themselves are not usable on this host (about twenty tasks per core)',
    },
    {
        id: 'perf.gc',
        file: 'test/plans/perf/gc.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures:
            'minute-long soaks and gigabyte-scale live sets of both collectors, with gc_stats ' +
            'assertions on promotion, elder space and pause bounds',
        cost: '81-105 s per soak case on the development machine; timeouts up to 900 s',
        own: 'assertions on what must not grow with the length of the run, not on time',
    },
    {
        id: 'perf.collections_fuzz',
        file: 'test/plans/perf/collections_fuzz.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures:
            'random and differential Map/Set programs against a Python reference, four back ends ' +
            'and four representations (3200 + 960 + 720 + 108 runs)',
        cost: 'minutes to tens of minutes; timeouts 30 and 60 min',
        own: 'exact agreement with the reference; no time assertion',
    },
    {
        id: 'perf.training_steps',
        file: 'test/plans/perf/training_steps.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures:
            'GPU training steps (a matmul dependency chain, the C2 MLP step, a small Transformer ' +
            'step) timed with --timeit, plus a profiler case',
        cost: 'six cases on the GPU, timeouts 180-300 s',
        own: 'one 100%-tolerance budget (mlp_step.fvm, 500 ms); the rest are recorded numbers',
    },
    {
        id: 'perf.showcase_c1',
        file: 'test/plans/perf/showcase_c1.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures: 'the C1 linear/logistic regression showcase against its PyTorch counterpart, small profile',
        cost: 'seconds to a minute; needs numpy, torch and psutil (skip_unless)',
        own: 'the comparison\'s numeric tolerances, not a time budget',
    },
    {
        id: 'perf.showcase_c2',
        file: 'test/plans/perf/showcase_c2.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures: 'the C2 MLP/MNIST showcase against its PyTorch counterpart, small profile',
        cost: 'seconds to a minute; needs numpy, torch and psutil (skip_unless)',
        own: "the comparison's numeric tolerances, not a time budget",
    },
    {
        id: 'perf.showcase_c6',
        file: 'test/plans/perf/showcase_c6.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures: 'the C6 VAE showcase against its PyTorch counterpart, small profile',
        cost: 'seconds to a minute; needs numpy, torch and psutil (skip_unless)',
        own: "the comparison's numeric tolerances, not a time budget",
    },
    {
        id: 'perf.showcase_d5',
        file: 'test/plans/perf/showcase_d5.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures: 'the D5 Tree-LSTM showcase against its PyTorch counterpart, small profile',
        cost: 'seconds to a minute; needs numpy, torch and psutil (skip_unless)',
        own: "the comparison's numeric tolerances, not a time budget",
    },
    {
        id: 'perf.docs_links',
        file: 'test/plans/perf/docs_links.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the documentation guards moved here from `test/plans/feat/docs_links.plan.toml`: every ' +
            ' Camel fence in a reader-facing page compiled, and every fence that carries a command run ' +
            ' and checked against the text beside it ',
        cost:
            ' one entry over the whole page set, its own `timeout_ms` 180 s and CPU-time budget 120 s; ' +
            ' a repetition is the doc set, not one program ',
        own:
            ' yes: the guard\'s own CPU-time budget and its "no stale snippet" assertion; the ' +
            ' functional plan keeps the same entry without the budget ',
    },
    {
        id: 'perf.gc_tools',
        file: 'test/plans/perf/gc_tools.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the two instruments: `gcbench.py` comparing both collectors over five workloads on the ' +
            ' four schedulers it knows, and `perfbaseline/baseline.py` reporting the compile, optimize ' +
            ' and execute time and the peak working set of three of them ',
        cost:
            ' `--rounds 1` on purpose; both entries carry `timeout_ms` 1800 s, and the five workloads ' +
            ' run minutes per round ',
        own:
            ' nothing is judged: the numbers are the machine\'s while it runs, so the entry exists to ' +
            ' keep the instruments and their workloads reachable; a baseline is taken by hand on a ' +
            ' quiet machine ',
    },
    {
        id: 'perf.gemm_library_status',
        file: 'test/plans/perf/gemm_library_status.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            ' the `GEMM gemm=` reading line of the matrix-multiplication path -- the implementation, ' +
            ' the version, the digest of the file the loader opened and both thread counts -- and ' +
            ' which of its two shapes the line has (a library opened, or `builtin` with the tried ' +
            ' paths) ',
        cost:
            ' one process printing one line; `timeout_ms` 120 s ',
        own:
            ' no timing at all: the plan says no part of the case\'s output is a duration, and whether ' +
            ' a library is installed is the machine\'s property, so the shape of the line is the whole ' +
            ' assertion ',
    },
    {
        id: 'perf.instruction_counts',
        file: 'test/plans/perf/instruction_counts.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            ' retired user-space instructions per step of the naive training step, as the slope over ' +
            ' 64/256/512-step runs, read by `/usr/bin/perf stat -e instructions:u`, with the d=256 ' +
            ' control beside the d=64 measurement ',
        cost:
            ' three repeats of three run lengths plus the control, `timeout_ms` 2400 s; the counter is ' +
            ' the currency, so the wall clock and the load average are recorded beside it ',
        own:
            ' structural only: every run produced a count, the program ran the cell it was generated ' +
            ' for, every slope is positive; the absolute counts are recorded, not asserted ',
    },
    {
        id: 'perf.instruction_counts_load',
        file: 'test/plans/perf/instruction_counts_load.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the same d=64 instruction count while 96 spinners hold the 32 hardware threads for ten ' +
            ' minutes, so instructions and task-clock can be read at two visibly different load ' +
            ' averages ',
        cost:
            ' `--load-seconds 600 --load-settle 75 --repeats 2` per repetition, `timeout_ms` 900 s ',
        own:
            ' the same structural assertions as `perf.instruction_counts`; the point of the pair is ' +
            ' what moves -- instructions stay, task-clock and wall time do not ',
    },
    {
        id: 'perf.merge_sort_pure',
        file: 'test/plans/perf/merge_sort_pure.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the pure-Camel merge sort at the case\'s own size (8,000,000 values, leaves of 16 by an ' +
            ' insertion sort written in the language) on the two linear back ends, with the sorted ' +
            ' prefix and the byte-for-byte agreement with `merge_sort.cml` ',
        cost:
            ' about five minutes on the node VM and six on the bytecode VM per repetition; ' +
            ' `timeout_ms` 1800 s ',
        own:
            ' no budget: the two printed lines are the whole assertion, and a checker that only asked ' +
            ' for exit 0 would call a wrong sort a pass ',
    },
    {
        id: 'perf.prl_single_path',
        file: 'test/plans/perf/prl_single_path.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the three prl timing numbers T_S, T_1 and T_P and their ratios, over five programs on ' +
            ' `std::fvm` and on `std::prl` at 1, 2, 4, 8 and 16 threads, five runs in one cluster ' +
            ' (`benchmarks/parallel/prl_timing.py --p0`) ',
        cost:
            ' five programs by six configurations by five runs, sized to the runner\'s 30-minute ' +
            ' cap ',
        own:
            ' no speed: the build host says right or wrong, not fast or slow, so the entry asserts ' +
            ' only that the instrument ran and printed its table; the timing table is taken on a ' +
            ' quiet workstation window ',
    },
    {
        id: 'perf.reduce_layout_counts',
        file: 'test/plans/perf/reduce_layout_counts.plan.toml',
        gateable: false,
        refusal: 'expensive',
        measures:
            ' the CPU cost of the `reduce_layout.count` guard over the d=256 step\'s shapes (sum_to ' +
            ' leading, trailing and identity, expand_axis, permute/permute_inverse, transpose, ' +
            ' sum_axis), one expression\'s forward and backward each ',
        cost:
            ' `timeout_ms` 600 s and a 15 s CPU-time budget; each shape is a generated program ',
        own:
            ' yes: the counts, the one block per call and the pinned checksum are the assertion the ' +
            ' functional plan keeps, and this plan adds the CPU-time bound the workstation measurement ' +
            ' line reads ',
    },
    {
        id: 'perf.rq2_c1_jit_invoke',
        file: 'test/plans/perf/rq2_c1.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            ' the four sections of `four_stage.cml` under the cumulative RQ2 configurations C0 ' +
            ' (`std::macro std::fvm`) and C1 (`jit::compile` over `section_scalar`), alternating in ' +
            ' one process so the two bars are read against each other and against nothing else ',
        cost:
            ' one entry, four rounds of C0/C1, `timeout_ms` 1800 s; needs numpy (skip_unless) ',
        own:
            ' yes, and only inside its own window: the script samples `/proc/loadavg` at the start, ' +
            ' around every section and at the end, and a window that moved is `verdict=void` with a ' +
            ' non-zero exit ',
    },
    {
        id: 'perf.showcase_c3_char_transformer',
        file: 'test/plans/perf/showcase_c3.plan.toml',
        gateable: false,
        refusal: 'policy',
        measures:
            ' the character-level Transformer (two layers, multi-head attention, softmax, layer_norm, ' +
            ' residuals, embedding lookup, causal mask) trained through `vjp`/`grad` written in Camel, ' +
            ' with the per-construct probes pinned as the walls that either answer a gradient or ' +
            ' refuse it ',
        cost:
            ' the training program plus the probes and a parity run; the entries carry 120-300 s ' +
            ' `timeout_ms`, and the training is the minutes-long part ',
        own:
            ' the probes\' verdicts (a probe that starts answering a gradient is a wall that fell) and ' +
            ' `WALLS.cn.md` as the list; no time budget ',
    },
    {
        id: 'perf.showcase_d4_mcts',
        file: 'test/plans/perf/showcase_d4.plan.toml',
        gateable: false,
        refusal: 'in-run',
        measures:
            ' the Camel Monte-Carlo tree search and its Python counterpart on seven cases -- four ' +
            ' positions and the three guards -- at 2000 playouts, 5000 on the empty board, compared ' +
            ' line for line, with the four back ends required to build the same tree ',
        cost:
            ' `timeout_ms` 120 s and a 6 s CPU-time bound per case; needs only the standard-library ' +
            ' Python (skip_unless) ',
        own:
            ' exact agreement with the counterpart line for line, the four back ends\' identical tree, ' +
            ' and the small configuration\'s own CPU-time bound; a single differing line fails it ',
    },
]

const GATEABLE = PLANS.filter((plan) => plan.gateable).map((plan) => plan.id)

// The plan's own command for one Fibonacci case: `--timeit std::<backend>/10`, the program, then
// the passes the plan names (std::cxx::inline before the backend when the case inlines).
function timeit(camel, backend, inline) {
    const argv = [camel, '--timeit', `${backend}/10`, '--diag-format', 'json', FIB_RECURSIVE]
    if (inline) {
        argv.push('std::cxx::inline')
    }
    argv.push(backend)
    return argv
}

// The install this run measures: `--camel <path>` names it (main parses the argument), else this
// tree's `out/latest/bin/camel`. One rule, in one place: test/tools/camel-arg.mjs.
let CAMEL = null

function camelExe() {
    return CAMEL
}

function usage(message) {
    if (message) {
        console.error(`perf-gate: ${message}`)
    }
    console.error(
        'usage: node scripts/perf-gate.mjs [--list] [--plans perf.startup,perf.fib] [--reps N]\n' +
            '       [--warmup N] [--camel PATH] [--json]'
    )
    process.exit(2)
}

function parseArgs(argv) {
    const options = {
        list: false,
        json: false,
        plans: null,
        reps: DEFAULT_REPS,
        warmup: DEFAULT_WARMUP,
    }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        const value = () => {
            if (i + 1 >= argv.length) {
                usage(`${arg} needs a value`)
            }
            return argv[++i]
        }
        if (arg === '--list') {
            options.list = true
        } else if (arg === '--json') {
            options.json = true
        } else if (arg === '--plans') {
            options.plans = value()
                .split(',')
                .map((id) => id.trim())
                .filter(Boolean)
        } else if (arg === '--reps') {
            options.reps = Number(value())
        } else if (arg === '--warmup') {
            options.warmup = Number(value())
        } else if (arg === '--help' || arg === '-h') {
            usage()
        } else {
            usage(`unknown argument "${arg}"`)
        }
    }
    if (!Number.isInteger(options.reps) || options.reps < 3) {
        usage('--reps needs an integer of at least 3 (5 or more is better: the verdict reads the spread)')
    }
    if (!Number.isInteger(options.warmup) || options.warmup < 0) {
        usage('--warmup needs an integer of at least 0')
    }
    return options
}

// The gateable subset asked for by --plans, or the whole gateable set. A plan that is not gateable
// is refused here, before anything runs, so that "refuse by name" costs nothing.
function selectPlans(options) {
    const wanted = options.plans || GATEABLE
    const selected = []
    for (const id of wanted) {
        const plan = PLANS.find((entry) => entry.id === id)
        if (!plan) {
            usage(`no plan "${id}"; --list prints the plans of test/plans/perf`)
        }
        if (!plan.gateable) {
            refuse(plan)
        }
        if (!selected.includes(plan)) {
            selected.push(plan)
        }
    }
    return selected
}

function refuse(plan) {
    if (plan.refusal === 'in-run') {
        console.error(
            `perf-gate: refusing to run "${plan.id}": it carries its own measurement.\n\n` +
                `  ${plan.id} ${plan.measures}.\n` +
                `  ${plan.cost}.\n` +
                `  its own baseline or ceiling: ${plan.own}.\n` +
                '  What the plan reads is asserted inside one run -- its own measurement, or a relation\n' +
                '  between two sides of that run -- not a stored baseline, and this script only prints what\n' +
                '  it measured: the ratio line (scripts/perf-run.mjs) is where a case is judged. Run that\n' +
                '  plan itself; the property is asserted by the run that measured it.\n'
        )
    } else if (plan.refusal === 'expensive') {
        console.error(
            `perf-gate: refusing to run "${plan.id}": it is measurable but not gateable.\n\n` +
                `  ${plan.id} ${plan.measures}.\n` +
                `  ${plan.cost}.\n` +
                '  A repetition costs minutes, so the median cannot be repeated often enough to be a\n' +
                '  gate. The bounds above are this plan\'s own. If a milestone\n' +
                '  needs it, run that plan itself (docs/test-plans.md, "Layers: fast, slow And debug").\n'
        )
    } else {
        console.error(
            `perf-gate: refusing to run "${plan.id}": the project forbids the heavy plans on a\n` +
                'shared host.\n\n' +
                `  ${plan.id} ${plan.measures}.\n` +
                `  ${plan.cost}.\n` +
                `  policy -- ${POLICY}\n` +
                '  The policy above is why test/plan-selection.json keeps this plan out of --changed.\n' +
                '  A milestone run names the plan file to the test runner itself; this gate never\n' +
                '  measures it.\n'
        )
    }
    process.exit(2)
}

function readLoad() {
    // /proc/loadavg is the 1, 5 and 15 minute averages. Other platforms report no load average
    // (os.loadavg() is [0, 0, 0] on Windows), and a comparison without it is inconclusive below.
    if (process.platform !== 'linux') {
        return null
    }
    try {
        const parts = fs.readFileSync('/proc/loadavg', 'utf8').trim().split(/\s+/)
        return { load1: Number(parts[0]), load5: Number(parts[1]), load15: Number(parts[2]) }
    } catch {
        return null
    }
}

// The CPU time of every child reaped so far, in seconds, as RUSAGE_CHILDREN reports it: /proc
// self/stat fields 16 and 17. spawnSync has already waited for the child when it returns, and the
// kernel folds a reaped child's CPU into these fields at that point, so the delta around one spawn
// is exactly that child. Node cannot ask for RUSAGE_CHILDREN, and this is the load-invariant half
// of the measurement (: the wall clock at load 215 is 2-3 times the quiet one, the CPU time is
// within a few percent).
function childrenCpuSeconds() {
    if (process.platform !== 'linux') {
        return null
    }
    try {
        const stat = fs.readFileSync('/proc/self/stat', 'utf8')
        // The command name (field 2) is in parentheses and may contain spaces, so the fields are
        // counted from the last ')'. The first one is field 3 (state), which makes cutime field 16
        // index 13 and cstime field 17 index 14.
        const fields = stat.slice(stat.lastIndexOf(')') + 2).trim().split(/\s+/)
        const cutime = Number(fields[13])
        const cstime = Number(fields[14])
        if (!Number.isFinite(cutime) || !Number.isFinite(cstime)) {
            return null
        }
        return (cutime + cstime) / CLOCK_TICKS
    } catch {
        return null
    }
}

function timeOne(argv, env) {
    const before = childrenCpuSeconds()
    const started = process.hrtime.bigint()
    const run = spawnSync(argv[0], argv.slice(1), {
        cwd: REPO_ROOT,
        env,
        stdio: 'ignore',
        maxBuffer: 1 << 26,
        timeout: CHILD_TIMEOUT_MS,
    })
    const wallMs = Number(process.hrtime.bigint() - started) / 1e6
    const after = childrenCpuSeconds()
    if (run.error) {
        throw new Error(`could not start ${argv[0]}: ${run.error.message}`)
    }
    if (run.signal) {
        throw new Error(`${displayArgv(argv)} was killed by ${run.signal} after ${wallMs.toFixed(0)} ms`)
    }
    if (run.status !== 0) {
        throw new Error(`${displayArgv(argv)} exited ${run.status}`)
    }
    const cpuMs = before === null || after === null ? null : (after - before) * 1000
    return { wallMs, cpuMs }
}

// Median, p10 and p90 in milliseconds. The host is shared, so the median is the number the verdict
// reads and the percentiles say how wide the spread was; one slow sample is not a regression.
function summarize(samples) {
    const sorted = [...samples].sort((a, b) => a - b)
    const at = (fraction) => sorted[Math.min(sorted.length - 1, Math.floor(fraction * sorted.length))]
    return {
        n: sorted.length,
        median: at(0.5),
        p10: at(0.1),
        p90: at(0.9),
        min: sorted[0],
        max: sorted[sorted.length - 1],
    }
}

function naturalMetric(entry) {
    if (entry.cpu && entry.cpu.median >= CPU_METRIC_MIN_MS) {
        return 'cpu'
    }
    return 'wall'
}

// One round measures every case once, in an order rotated by the round number, so that no case
// always runs first (a warm cache or a neighbour's burst would otherwise land on the same case).
function roundOrder(cases, round) {
    const offset = round % cases.length
    return [...cases.slice(offset), ...cases.slice(0, offset)]
}

function measure(cases, options, env, onRound) {
    const reps = new Map(cases.map((entry) => [entry.name, Math.max(options.reps, entry.minReps || 0)]))
    const samples = new Map(cases.map((entry) => [entry.name, { wall: [], cpu: [] }]))
    for (let round = 0; round < options.warmup; round++) {
        for (const entry of roundOrder(cases, round)) {
            timeOne(entry.argv(), env) // warm-up: page cache and the loader, not a sample
        }
        onRound()
    }
    const rounds = Math.max(...reps.values())
    for (let round = 0; round < rounds; round++) {
        for (const entry of roundOrder(cases, round)) {
            if (round >= reps.get(entry.name)) {
                continue
            }
            const sample = timeOne(entry.argv(), env)
            samples.get(entry.name).wall.push(sample.wallMs)
            if (sample.cpuMs !== null) {
                samples.get(entry.name).cpu.push(sample.cpuMs)
            }
        }
        onRound()
    }
    const measured = {}
    for (const entry of cases) {
        const taken = samples.get(entry.name)
        measured[entry.name] = {
            plan: entry.plan,
            command: displayArgv(entry.argv()),
            wall: summarize(taken.wall),
            cpu: taken.cpu.length > 0 ? summarize(taken.cpu) : null,
        }
        measured[entry.name].metric = naturalMetric(measured[entry.name])
    }
    return measured
}

function displayArgv(argv) {
    const prefix = REPO_ROOT + path.sep
    // Repository-relative and with '/' on every platform: the baseline and the listing are read on
    // the Linux host and on the Windows workstations alike.
    return argv
        .map((arg) => (arg.startsWith(prefix) ? arg.slice(prefix.length) : arg).replace(/\\/g, '/'))
        .join(' ')
}

function displayPath(target) {
    // Same rule as displayArgv: repo-relative, and with '/' whichever platform is reading.
    const prefix = REPO_ROOT + path.sep
    const shown = target.startsWith(prefix) ? target.slice(prefix.length) : target
    return shown.replace(/\\/g, '/')
}

function formatMs(value) {
    if (!Number.isFinite(value)) {
        return 'n/a'
    }
    return value >= 1000 ? `${(value / 1000).toFixed(2)} s` : `${value.toFixed(1)} ms`
}

function formatSpread(summary) {
    return `${formatMs(summary.median)} [${formatMs(summary.p10)}, ${formatMs(summary.p90)}]`
}

function git(args) {
    const run = spawnSync('git', args, { cwd: REPO_ROOT, encoding: 'utf8' })
    if (run.error || run.status !== 0) {
        return null
    }
    return run.stdout.trim()
}

function revisionInfo() {
    const revision = git(['rev-parse', 'HEAD'])
    if (!revision) {
        return { available: false }
    }
    const status = git(['status', '--porcelain'])
    const dirtyFiles = status ? status.split('\n').filter(Boolean).length : 0
    return {
        available: true,
        revision,
        subject: git(['log', '-1', '--format=%s']),
        dirty: dirtyFiles > 0,
        dirtyFiles,
    }
}

function installDir(camel) {
    return path.dirname(path.dirname(camel))
}

// The build's own stamp: which sources produced this install, and whether they were dirty.
// It is the strongest condition a baseline can record, because it names the binary, not the tree.
function buildStamp(camel) {
    const file = path.join(installDir(camel), 'build-info.json')
    try {
        const stamp = JSON.parse(fs.readFileSync(file, 'utf8'))
        return {
            install: path.relative(REPO_ROOT, installDir(camel)) || '.',
            revision: stamp.revision || null,
            dirty: stamp.dirty === undefined ? null : stamp.dirty,
            fingerprint: stamp.fingerprint && stamp.fingerprint.hash ? stamp.fingerprint.hash : null,
            built_at: stamp.builtAt || null,
        }
    } catch {
        return null
    }
}

function hostInfo() {
    return {
        name: os.hostname(),
        platform: process.platform,
        arch: process.arch,
        cores: os.cpus().length,
        cpu: os.cpus()[0] ? os.cpus()[0].model : 'unknown',
        kernel: os.release(),
    }
}

function loadSummary(samples) {
    const present = samples.filter(Boolean)
    if (present.length === 0) {
        return null
    }
    return {
        start: present[0],
        end: present[present.length - 1],
        max: present.reduce((worst, load) => (load.load1 > worst.load1 ? load : worst), present[0]),
        samples: present.length,
    }
}

function printMeasurement(measured, options) {
    console.log(
        'case'.padEnd(24) + 'plan'.padEnd(14) + 'metric'.padEnd(7) + 'n'.padStart(4) + '  ' + 'median [p10, p90]'.padEnd(30)
    )
    for (const [name, entry] of Object.entries(measured)) {
        const reading = entry[entry.metric]
        console.log(
            name.padEnd(24) +
                (entry.plan || '').padEnd(14) +
                entry.metric.padEnd(7) +
                String(reading.n).padStart(4) +
                '  ' +
                formatSpread(reading).padEnd(30)
        )
    }
    console.log(
        `\n${Object.keys(measured).length} case(s) measured, ${options.reps} repetitions, ` +
            `${options.warmup} warm-up round(s). Nothing above is a verdict: node scripts/perf-run.mjs ` +
            'is the ratio gate, and it judges a case by its ratio to the anchor.'
    )
}

function printConditions(caseCount, options, revision, build, host, load) {
    const shown = path.relative(REPO_ROOT, options.camel) || options.camel
    log(`perf-gate: camel ${shown.replace(/\\/g, '/')} (${path.relative(REPO_ROOT, installDir(options.camel)).replace(/\\/g, '/') || '.'})`)
    if (build) {
        log(
            `perf-gate: build ${build.revision ? build.revision.slice(0, 10) : 'unknown'}` +
                `${build.dirty === null ? '' : build.dirty ? ' (dirty)' : ' (clean)'}` +
                `${build.fingerprint ? `, fingerprint ${build.fingerprint.slice(0, 12)}` : ''}` +
                `${build.built_at ? `, built ${build.built_at}` : ''}`
        )
    }
    if (load) {
        log(
            `perf-gate: host ${host.name}, ${host.cores} cores, load ${load.load1.toFixed(1)} / ` +
                `${load.load5.toFixed(1)} / ${load.load15.toFixed(1)} (1/5/15 min)`
        )
    } else {
        log(`perf-gate: host ${host.name}, ${host.cores} cores, load not reported on this platform`)
    }
    log(
        `perf-gate: ${caseCount} cases from ${options.selected.map((plan) => plan.id).join(', ')}: ` +
            `${options.reps} repetitions, ${options.warmup} warm-up rounds, the millisecond cases at least ` +
            `${MIN_REPS_WALL_CASE}`
    )
    if (revision.available) {
        log(
            `perf-gate: commit ${revision.revision.slice(0, 10)}` +
                `${revision.dirty ? ` (dirty: ${revision.dirtyFiles} file${revision.dirtyFiles === 1 ? '' : 's'})` : ' (clean)'}`
        )
    }
}

// The plan files the tree holds, and how that set differs from PLANS. The list is a classification,
// not a count: a new perf plan has to say whether this gate takes it (and why not, if not), the
// same way stdlib-declarations.mjs makes a new operator module name itself. `--list` names
// every plan of the directory exactly once, and the two sets are compared as sets, never by count.
function perfPlanFiles() {
    const directory = path.join(REPO_ROOT, 'test', 'plans', 'perf')
    let names
    try {
        names = fs.readdirSync(directory)
    } catch (error) {
        return { directory, onDisk: [], unreadable: error.message }
    }
    return {
        directory,
        onDisk: names
            .filter((name) => name.endsWith('.plan.toml'))
            .map((name) => `test/plans/perf/${name}`)
            .sort(),
        unreadable: null,
    }
}

function planInventory() {
    const { directory, onDisk, unreadable } = perfPlanFiles()
    const listed = PLANS.map((plan) => plan.file).sort()
    const ids = PLANS.map((plan) => plan.id)
    return {
        directory,
        unreadable,
        onDisk,
        missing: onDisk.filter((file) => !listed.includes(file)),
        stale: listed.filter((file) => !onDisk.includes(file)),
        // "Exactly once": a file or an id classified twice would still pass the two set
        // comparisons above, and `--list` would name that plan twice.
        duplicates: [
            ...new Set([
                ...listed.filter((file, index) => listed.indexOf(file) !== index),
                ...ids.filter((id, index) => ids.indexOf(id) !== index),
            ]),
        ],
    }
}

// Every way the classification can fail to describe the directory, printed by name. A directory
// that yields no plan at all fails too: a guard that examined nothing is not a pass, and a
// rename or a moved tree would otherwise turn the whole check into a silent success.
function reportInventoryProblems(inventory) {
    const shown = displayPath(inventory.directory)
    if (inventory.unreadable) {
        console.error(`perf-gate: cannot read ${shown}: ${inventory.unreadable}`)
        return true
    }
    if (inventory.onDisk.length === 0) {
        console.error(
            `perf-gate: ${shown} holds no *.plan.toml: the classification examined nothing, which is ` +
                'not a pass (--list names every plan of that directory)'
        )
        return true
    }
    let failed = false
    for (const file of inventory.missing) {
        console.error(
            `perf-gate: ${file} is a perf plan but PLANS does not classify it: add it as gateable ` +
                'or name the reason it is refused',
        )
        failed = true
    }
    for (const file of inventory.stale) {
        console.error(`perf-gate: PLANS lists ${file}, which is not in test/plans/perf`)
        failed = true
    }
    for (const name of inventory.duplicates) {
        console.error(
            `perf-gate: PLANS classifies ${name} more than once: every plan of test/plans/perf must be ` +
                'named exactly once (--list would print it twice)'
        )
        failed = true
    }
    return failed
}

function printList(options, inventory) {
    const gateable = PLANS.filter((plan) => plan.gateable)
    console.log(
        `perf-gate: ${inventory.onDisk.length} plans in test/plans/perf; ${gateable.length} are gateable here ` +
            `(${gateable.map((plan) => plan.id).join(', ')}).`
    )
    console.log('This gate is manual: it is never selected by --changed and never runs under npm run test.')
    for (const plan of PLANS) {
        const verdict = plan.gateable
            ? 'gateable'
            : plan.refusal === 'expensive'
              ? 'not gateable: minutes per repetition'
              : plan.refusal === 'in-run'
                ? 'not gateable: it measures itself in one run'
                : 'refused by policy'
        console.log(`\n${plan.id}  (${plan.file})`)
        console.log(`  ${verdict}`)
        console.log(`  measures: ${plan.measures}`)
        console.log(`  cost on the shared host: ${plan.cost}`)
        console.log(`  its own baseline or ceiling: ${plan.own}`)
        if (plan.gateable) {
            for (const one of plan.cases) {
                console.log(`  command: ${displayArgv(one.argv(camelExe()))}`)
            }
        }
    }
    console.log('\nthe default --plans is the gateable set; docs/test-plans.md, "Performance measurement"')
}

// Progress and conditions go to stdout, except in --json mode, where stdout is the JSON alone.
function log(message) {
    if (!globalThis.PERF_GATE_QUIET) {
        console.log(message)
    }
}

function main() {
    const named = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
    CAMEL = named.camel
    const options = parseArgs(named.rest)
    const inventory = planInventory()
    if (reportInventoryProblems(inventory)) {
        return 2
    }
    if (options.list) {
        printList(options, inventory)
        return 0
    }
    options.selected = selectPlans(options)
    options.camel = camelExe()
    if (!fs.existsSync(options.camel)) {
        console.error(`perf-gate: no camel binary at ${options.camel}; build the tree first (npm run build, or camel-remote.ps1)`)
        return 2
    }
    globalThis.PERF_GATE_QUIET = options.json

    const cases = []
    for (const plan of options.selected) {
        for (const one of plan.cases) {
            cases.push({ ...one, plan: plan.id, argv: () => one.argv(options.camel) })
        }
    }
    // The child finds its stdlib from its own directory, so `CAMEL_HOME` is set to the install this
    // run measured -- `--camel <path>`, else this tree's `out/latest`. An exported `CAMEL_HOME` does
    // not decide which install is measured, and it does not travel into the children either: the
    // install of a run is a property of the run, not of the shell it was started from.
    const env = { ...process.env }
    env.CAMEL_HOME = installDir(options.camel)
    const revision = revisionInfo()
    const build = buildStamp(options.camel)
    const host = hostInfo()
    const startLoad = readLoad()
    printConditions(cases.length, options, revision, build, host, startLoad)
    log('perf-gate: measuring; every repetition is a fresh camel process, the slowest case is seconds')

    const loads = [startLoad]
    let measured
    try {
        measured = measure(cases, options, env, () => loads.push(readLoad()))
    } catch (error) {
        console.error(`perf-gate: ${error.message}`)
        return 3
    }
    const load = loadSummary(loads)
    options.currentLoad = load ? load.max : null
    if (load) {
        log(
            `perf-gate: load during the run: ${load.start.load1.toFixed(1)} -> ${load.end.load1.toFixed(1)}, ` +
                `worst 1-minute ${load.max.load1.toFixed(1)}`
        )
    }

    printMeasurement(measured, options)
    if (options.json) {
        const payload = {
            measured_at: new Date().toISOString(),
            camel: options.camel,
            host,
            load,
            reps: options.reps,
            warmup: options.warmup,
            plans: options.selected.map((plan) => plan.id),
            commit: revision,
            build,
            cases: measured,
        }
        console.log(JSON.stringify(payload, null, 2))
    }
    return 0
}

process.exitCode = main()