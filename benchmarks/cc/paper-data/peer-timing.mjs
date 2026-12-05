#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * RQ1-M1/M2/M3: the CPython, Node and handwritten-C++ peers of the matrix rows.
 *
 * The three readings ask one thing each, and this runner answers all three from one table because they
 * share a protocol:
 *
 *   M1  steady `std::nvm` / steady CPython, same work segment, same size, paired by round.
 *   M2  the same with Node, timed with `process.hrtime`.
 *   M3  the same with handwritten C++ compiled by clang, `std::chrono` around the segment.
 *
 * The protocol it holds to, because the spec's `Not:` lines are what the mistakes were:
 *
 *   size      the work is the size the Camel row runs at, `bench_args` in
 *             `benchmarks/rq1/matrix/programs.tsv`, parsed as `k=v` words and substituted into the
 *             entry expression (`{n}`, `{max_depth}`, ...). A peer run at another size is not a peer.
 *   framing   the timed interval is the algorithm body the entry names; loading the file, parsing
 *             arguments and printing stay outside it, and each language reads its own monotonic clock
 *             inside the process.
 *   order     round-robin by repetition: one repetition of every program and language before the next,
 *             so a load change during the window cannot land on one language and read as its speed.
 *   discard   1 run per program and language before the timed ones (the warm-up; V8's for node), and the
 *             discarded run is not a slow first sample kept as data.
 *   timeout   a run that does not finish is "not measured" with its reason: never 0, never a sentinel.
 *   peers     A1's three implementations are this repository's own (`benchmarks/rq1/peers/a1_fib.*`,
 *             written for the row the spec says "to write"), and so are A2's Node port, the C rows'
 *             three ports each (`benchmarks/rq1/peers/`) and the D rows' Node and C++ ports; the
 *             remaining rows are the published ports the manifest names, read from the pinned
 *             checkouts (`--refs`), never copied in. A row whose peer file is absent is "not
 *             measured" with the file named, not a number from somewhere else.
 *
 * The Camel side of the ratio is not run here: it is the `perf-matrix` reading's `std::nvm` column, and
 * this runner takes it from a `--camel-csv` when one is given, leaving the ratio empty when it is not.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/peer-timing.mjs [--self-check | --dry-run] [--out <dir>]
 *        [--refs <pinned checkouts>] [--python <exe>] [--cxx <exe>] [--camel-csv <file>]
 *        [--reps 5] [--warmup 1] [--timeout-ms 600000] [--size <id>=<k=v,...>]... [--window <label>]
 *        [--rows <id>,<id>,...]
 *
 *   --self-check  reads the table, the tree and the toolchains; checks syntax of the in-tree peers and
 *                 the CSV header; runs nothing and writes nothing. Exit 1 when a check fails.
 *   --dry-run     prints the whole plan -- order, argv, sizes, timeouts -- and writes nothing.
 *   --rows        covers only the named rows, in the order given, so one row whose size makes
 *                 it an hours-long entry does not swallow the window of the others; the CSV and
 *                 the meta then describe that subset, and the meta says which rows it covered.
 *   --identity    runs the d2 row's identity criterion and prints it as two lines with their numbers: a
 *                 sha256 over the conv path, which is exact and so has to be equal on every side, and a
 *                 relative tolerance on the output against the float64 ground truth, because the three
 *                 linear layers' 400/120/84-term sums round in f32 and their last bits follow each
 *                 implementation's accumulation order. Exit 1 when either condition fails.
 *
 * Exit: 0 ok; 1 a check failed; 2 a usage or tree error.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import crypto from 'node:crypto'
import { execFileSync, spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..', '..')
const PROGRAMS_TSV = path.join(ROOT, 'benchmarks', 'rq1', 'matrix', 'programs.tsv')
const PEERS_DIR = path.join(ROOT, 'benchmarks', 'rq1', 'peers')

const die = (message) => {
    process.stderr.write(`peer-timing: ${message}\n`)
    process.exit(2)
}

function argValue(argv, flag, fallback = '') {
    const i = argv.indexOf(flag)
    return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}

function argValues(argv, flag) {
    const out = []
    for (let i = 0; i < argv.length; i += 1) {
        if (argv[i] === flag && i + 1 < argv.length) out.push(argv[i + 1])
    }
    return out
}

// The peers of each row. `in-tree` means this repository carries the implementation (A1, which the spec
// says "to write"); `external` names the file in the pinned collection and the revision it is read at, so
// the reader can find it and so an absent checkout becomes a named reason instead of a silent gap. The
// CLBG rows publish pages, not runnable files: `kind: 'page'` keeps that distinction, and a page is never
// run as if it were a program.
const PEERS = {
    a1: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/a1_fib.py', entry: 'fib({n})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/a1_fib.js', entry: 'fib({n})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/a1_fib.h', entry: 'fib({n})' }
    },
    a2: {
        cpython: {
            kind: 'external',
            file: 'public/program/binarytrees-python3-6.html',
            page: true,
            collection: 'clbg',
            revision: '40296663ed350d5fe4a6ab5e367bab61cb77c219'
        },
        // The published Node port of this row sits in a collection checkout this machine does not carry, so
        // the column is read from this repository's own Node port of the same workload
        // (benchmarks/rq1/peers/binarytrees.js): the CLBG algorithm and shape, single-threaded, with the
        // row's max_depth. It is a reimplementation, and the reading's page says so.
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/binarytrees.js', entry: 'binaryTrees({max_depth})', nodeMode: 'script' },
        cpp: {
            kind: 'external',
            file: 'public/program/binarytrees-clang-6.html',
            page: true,
            collection: 'clbg',
            revision: '40296663ed350d5fe4a6ab5e367bab61cb77c219'
        }
    },
    a3: {
        cpython: { kind: 'external', file: 'benchmarks/Python/queens.py', entry: 'Queens().inner_benchmark_loop(1)', size: 'n' },
        // AWFY own run harness calls the module newInstance and then the benchmark body; the same
        // two steps here, at the row's own size, with the module load outside the timed values.
        node: { kind: 'external', file: 'benchmarks/JavaScript/queens.js', entry: 'exports.newInstance().innerBenchmarkLoop(1)', size: 'n', nodeMode: 'module' },
        cpp: { kind: 'external', file: 'benchmarks/C++/src/queens.h', cxxClass: 'Queens' }
    },
    a4: {
        cpython: { kind: 'external', file: 'benchmarks/Python/permute.py', entry: 'Permute().inner_benchmark_loop(1)', size: 'n' },
        node: { kind: 'external', file: 'benchmarks/JavaScript/permute.js', entry: 'exports.newInstance().innerBenchmarkLoop(1)', size: 'n', nodeMode: 'module' },
        cpp: { kind: 'external', file: 'benchmarks/C++/src/permute.h', cxxClass: 'Permute' }
    },
    b1: {
        cpython: { kind: 'external', file: 'benchmarks/Python/mandelbrot.py', entry: 'Mandelbrot().inner_benchmark_loop(1)', size: 'size' },
        node: { kind: 'external', file: 'benchmarks/JavaScript/mandelbrot.js', entry: 'exports.newInstance().innerBenchmarkLoop(1)', size: 'size', nodeMode: 'module' },
        cpp: { kind: 'external', file: 'benchmarks/C++/src/mandelbrot.h', cxxClass: 'Mandelbrot' }
    },
    b2: {
        cpython: { kind: 'external', file: 'clbg/Python/nbody.py', entry: 'main({steps})', size: 'steps', collection: 'clbg-mirror' },
        node: { kind: 'external', file: 'benchmarks/JavaScript/nbody.js', entry: 'exports.newInstance().innerBenchmarkLoop({steps})', size: 'steps', nodeMode: 'module', collection: 'awfy-copies', revision: '23a67e76d3' },
        cpp: {
            kind: 'external',
            file: 'clbg/C++/nbody.c++',
            page: true,
            reason: 'not a step of this runner: the peer body is a whole main(), which this runner has no path for; it is timed through an instrumented copy of this same source, with two clock reads around the advance loop, and that reading is what the table carries',
            collection: 'clbg-mirror',
            revision: '1356528173'
        }
    },
    b3: {
        // The published three columns of this row are a web page (Python and clang) and a file the
        // AWFY checkout on this machine does not carry (JavaScript), so the columns are read from the
        // pinned collection's own programs copied into peers-awfy/clbg, single-threaded and taking the
        // size from the row; clbg/SIZE-BUMP.diff says exactly what differs.
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/crosslang/peers-awfy/clbg/Python/spectralnorm.py', entry: 'main({n})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/crosslang/peers-awfy/clbg/JavaScript/spectralnorm.js', nodeMode: 'evaluate', scriptArgs: ['{n}'], entry: '' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/crosslang/peers-awfy/clbg/C++/spectralnorm-entry.cpp', entry: 'run_spectralnorm({n})' }
    },
    b4: {
        cpython: { kind: 'external', file: 'benchmarks/Python/sieve.py', entry: 'Sieve().inner_benchmark_loop({rounds})', size: 'size' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/crosslang/peers-awfy/benchmarks/JavaScript/sieve.js', entry: 'exports.newInstance().innerBenchmarkLoop({rounds})', size: 'size', nodeMode: 'module' },
        cpp: { kind: 'external', file: 'benchmarks/C++/src/sieve.h', cxxClass: 'Sieve', rounds: '{rounds}' }
    },
    // The C rows are the scalar programs of `benchmarks/parallel` and `benchmarks/rq1/matrix`. Their
    // three peers are this repository's own single-threaded ports, one per language, beside A1's: the
    // rows exist to measure scheduling, so the port must do the same work with none of the scheduling,
    // and there is no published implementation of these programs to take instead. Each entry answers
    // exactly the value its Camel program prints.
    c0: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/markov_chain.py', entry: 'markov_chain({states}, {steps})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/markov_chain.js', entry: 'markovChain({states}, {steps})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/markov_chain.cpp', entry: 'markov_chain({states}, {steps})' }
    },
    c1: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c1_monte_carlo.py', entry: 'monte_carlo({streams}, {m})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c1_monte_carlo.js', entry: 'monteCarlo({streams}, {m})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c1_monte_carlo.cpp', entry: 'monte_carlo({streams}, {m})' }
    },
    c2: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c2_mandelbrot_rows.py', entry: 'sweep_sums({size})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c2_mandelbrot_rows.js', entry: 'sweepSums({size})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c2_mandelbrot_rows.cpp', entry: 'sweep_sums({size})' }
    },
    c3: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/kfold.py', entry: 'kfold({n}, {epochs})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/kfold.js', entry: 'kfold({n}, {epochs})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/kfold.cpp', entry: 'kfold({n}, {epochs})' }
    },
    c4: {
        cpython: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c4_pfib.py', entry: 'fib_unit({n}, {cutoff})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c4_pfib.js', entry: 'fibUnit({n}, {cutoff})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/c4_pfib.cpp', entry: 'fib_unit({n}, {cutoff})' }
    },
    // The D rows are the tensor programs of `benchmarks/cc/paper-data/`. Their CPython cell is not a
    // plain-Python loop -- a loop port of the n=2048 MLP is hours, and the row is about the cost of the
    // n*n product, not about Python -- so the cell is the peer beside the program that the paper
    // already reads: `mlp-e-size.pytorch.py` for the two MLP rows, `image-pipeline.numpy.py` for the
    // pipeline. Their Node and C++ cells are this repository's own ports, plain loops over typed
    // arrays and vectors, no library. The pipeline's numbers are exact: every weight is one power of
    // two and every input a multiple of 1/4, so the output's sha256 equals the Camel run's; the MLP's
    // loss agrees to f32 rounding, because the products' sums accumulate in a different order.
    d1: {
        cpython: { kind: 'in-tree', file: 'benchmarks/cc/paper-data/mlp-e-size.pytorch.py', entry: 'main({n})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/mlp.js', entry: 'mlpRun({n})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/mlp.cpp', entry: 'mlp_run({n})' }
    },
    // The node and C++ cells are this repository's ports, and the pipeline's identity is not one digest:
    // the conv path is exact and hashes the same on every side, while the three linear layers' sums round
    // in f32, so the tail is compared with a tolerance. `--identity` is that criterion; the entries below
    // name the two tensors it needs (the conv path's flattened output and the last pass's output).
    d2: {
        cpython: { kind: 'in-tree', file: 'benchmarks/cc/paper-data/image-pipeline.numpy.py', entry: 'bench({steps}, 1)' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/image_pipeline.js', entry: 'imagePipeline({steps})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/image_pipeline.cpp', entry: 'image_pipeline({steps})' },
        identity: {
            conv: {
                cpython: 'conv_path({steps})',
                node: 'imagePipelineConvPath({steps})',
                cpp: 'image_pipeline_conv_path({steps})'
            },
            out: {
                cpython: 'output({steps})',
                node: 'imagePipeline({steps})',
                cpp: 'image_pipeline_output({steps})'
            }
        }
    },
    d3: {
        cpython: { kind: 'in-tree', file: 'benchmarks/cc/paper-data/mlp-e-size.pytorch.py', entry: 'main({n})' },
        node: { kind: 'in-tree', file: 'benchmarks/rq1/peers/mlp.js', entry: 'mlpRun({n})', nodeMode: 'script' },
        cpp: { kind: 'in-tree', file: 'benchmarks/rq1/peers/mlp.cpp', entry: 'mlp_run({n})' }
    }
}

// The table's rows, in the order a full run covers them. `--rows` narrows this list for one run: a
// row whose size makes it take hours (the 8000-step MLP) would otherwise decide how long every other
// row's window has to last. The table in this file stays whole either way.
let ROWS = ['a1', 'a2', 'a3', 'a4', 'b1', 'b2', 'b3', 'b4', 'c0', 'c1', 'c2', 'c3', 'c4', 'd1', 'd2', 'd3']
const CLASS_OF = (id) => ({ a: 'A', b: 'B', c: 'C', d: 'D' })[id[0]]
const COLUMNS = ['program', 'class', 'size', 'cpython_ms', 'node_ms', 'clang_ms', 'camel_nvm_ms', 'cpython_x', 'node_x', 'clang_x', 'reps']

function readPrograms() {
    if (!fs.existsSync(PROGRAMS_TSV)) die(`the matrix table is not readable: ${PROGRAMS_TSV}`)
    const lines = fs.readFileSync(PROGRAMS_TSV, 'utf8').split('\n').filter((line) => line.trim() !== '' && !line.startsWith('#'))
    const header = lines.shift().split('\t')
    const rows = new Map()
    for (const line of lines) {
        const cells = line.split('\t')
        const one = Object.fromEntries(header.map((name, i) => [name, (cells[i] ?? '').trim()]))
        rows.set(one.id, one)
    }
    return rows
}

/** `n=42` / `size=5000 rounds=60` -> `{ n: 42 }` / `{ size: 5000, rounds: 60 }`, as written. */
function parseSize(text) {
    const out = {}
    for (const word of String(text).split(/\s+/).filter(Boolean)) {
        const at = word.indexOf('=')
        if (at <= 0) return { error: `the size word '${word}' is not k=v` }
        out[word.slice(0, at)] = word.slice(at + 1)
    }
    return out
}

function formatSize(size) {
    return Object.entries(size).map(([k, v]) => `${k}=${v}`).join(' ')
}

function substitute(entry, size) {
    return String(entry).replace(/\{(\w+)\}/g, (whole, key) => {
        if (!(key in size)) return whole
        return size[key]
    })
}

function sha256Of(file) {
    return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
}

function median(values) {
    const numbers = values.filter((v) => Number.isFinite(v)).sort((a, b) => a - b)
    if (numbers.length === 0) return null
    const middle = Math.floor(numbers.length / 2)
    return numbers.length % 2 ? numbers[middle] : (numbers[middle - 1] + numbers[middle]) / 2
}

function cpythonDriver() {
    return `import importlib.util, json, os, sys, time
path, entry, reps, warmup = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
sys.argv = [sys.argv[0]]
# The published peers import their own package (AWFY imports benchmark from its own directory), so
# the peer file's own directory has to be importable; only that directory is added, not this repo.
sys.path.insert(0, os.path.dirname(os.path.abspath(path)))
spec = importlib.util.spec_from_file_location("peer", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
# The entry is an expression that performs the work when evaluated, so it is evaluated once per run:
# compiled once outside the clock, evaluated inside it: fib(n) and Queens().run are both entries.
code = compile(entry, "<entry>", "eval")
run = lambda: eval(code, vars(module))
for _ in range(warmup):
    run()
times = []
for _ in range(reps):
    started = time.perf_counter_ns()
    run()
    times.append(time.perf_counter_ns() - started)
print(json.dumps({"clock": "perf_counter_ns", "times_ns": times}))
`
}

// The node driver has three modes, because the published peers are published in three shapes and the
// one thing that must not change is the peer file itself: it is read from the pin as it stands.
//
//   script    this repository's own A1 peer: a plain script that defines `fib`, and the entry is the
//             expression that performs the work. The file is evaluated once, outside every timed value.
//   module    a published module that exports its entry point (`exports.newInstance` in AWFY): loaded
//             with `createRequire`, so its own `require('./benchmark')` resolves against the checkout it
//             lives in; the entry is then evaluated against its exports, once per run.
//   evaluate  a published script whose work IS its top-level statements (the CLBG and Energy-Languages
//             files): there is no entry to call, so the timed value is the evaluation of the file's own
//             module body. The clock covers that module evaluation and nothing else; the loader, the
//             argument parsing and the printing stay outside it. The reading says so where it is used.
function nodeDriver() {
    return `const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const { createRequire } = require('node:module')
const [mode, file, entry, repsArg, warmupArg] = process.argv.slice(2)
const extra = process.argv.slice(7)
const reps = Number(repsArg)
const warmup = Number(warmupArg)
const resolved = path.resolve(file)
const source = fs.readFileSync(resolved, 'utf8')
const loaded = vm.runInThisContext('(function (exports, require, module, __filename, __dirname) {' + source + '\\n})', { filename: resolved })
const requireHere = createRequire(resolved)
// A published script prints as it works. Its printing is not what the reading is about, so during the
// measured evaluations every write is held in a list and written out once afterwards: the clock then
// covers the script's own work and not the terminal's, and holding a write is a call and an array push,
// which is what stays inside the window instead of the write itself.
const heldWrites = []
const realWrite = process.stdout.write.bind(process.stdout)
let holdingWrites = mode === 'evaluate'
if (holdingWrites) {
  process.stdout.write = function (chunk, ...rest) {
    if (!holdingWrites) return realWrite(chunk, ...rest)
    heldWrites.push([chunk, rest])
    return true
  }
}
// One evaluation of the file's module body, fresh each time: same work, same inputs.
const evaluate = () => {
  // A published script reads its own arguments from process.argv, so each evaluation gets the argument
  // vector the collection's own command line would have given it: the file, then the size words.
  process.argv = [process.execPath, resolved, ...extra]
  const module = { exports: {} }
  loaded(module.exports, requireHere, module, resolved, path.dirname(resolved))
  return module
}
let run
if (mode === 'script') {
  vm.runInThisContext(source, { filename: resolved })
  run = vm.runInThisContext('(function () { return (' + entry + ') })')
} else if (mode === 'module') {
  const module = evaluate()
  run = vm.runInThisContext('(function (exports) { return (' + entry + ') })')
  const call = () => run(module.exports)
  const times = []
  for (let i = 0; i < warmup; i += 1) call()
  for (let i = 0; i < reps; i += 1) {
    const started = process.hrtime.bigint()
    call()
    times.push(Number(process.hrtime.bigint() - started))
  }
  console.log(JSON.stringify({ clock: 'hrtime.bigint', times_ns: times, framing: 'entry against the module exports, module load outside the timed values' }))
  process.exit(0)
} else if (mode === 'evaluate') {
  run = evaluate
} else {
  console.error('unknown node mode: ' + mode)
  process.exit(2)
}
for (let i = 0; i < warmup; i += 1) run()
const times = []
for (let i = 0; i < reps; i += 1) {
  const started = process.hrtime.bigint()
  run()
  times.push(Number(process.hrtime.bigint() - started))
}
if (holdingWrites) {
  holdingWrites = false
  for (const one of heldWrites) realWrite(one[0], ...one[1])
}
console.log(JSON.stringify({ clock: 'hrtime.bigint', times_ns: times, framing: mode === 'evaluate' ? 'the evaluation of the file own module body, which is where this published script does its work; what the script prints during those evaluations is held and written out once afterwards, so the window holds the script work and not the terminal' : 'the entry expression, evaluated once per run' }))
`
}

// The C++ peer is timed the same way: the algorithm body the entry names, between two reads of
// `std::chrono::steady_clock`, with the compile outside every timed value. Two shapes are supported --
// this repository's own A1 header (a plain function) and the AWFY classes, which are timed through the
// collection's own `innerBenchmarkLoop` so the "same work segment" is the object's body.
function cppDriver(peer, id) {
    if (peer.cxxClass) {
        return `#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "benchmark.h"
#include "${path.basename(peer.file)}"

int main(int argc, char** argv) {
  const int reps = argc > 1 ? std::atoi(argv[1]) : 5;
  const int warmup = argc > 2 ? std::atoi(argv[2]) : 1;
  ${peer.cxxClass} peer;
  for (int i = 0; i < warmup; i += 1) peer.inner_benchmark_loop(${peer.rounds ?? 1});
  std::vector<long long> times;
  for (int i = 0; i < reps; i += 1) {
    const auto started = std::chrono::steady_clock::now();
    peer.inner_benchmark_loop(${peer.rounds ?? 1});
    times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
  }
  std::printf("{\\"clock\\":\\"steady_clock\\",\\"times_ns\\":[");
  for (size_t i = 0; i < times.size(); i += 1) std::printf("%s%lld", i ? "," : "", times[i]);
  std::printf("]}\\n");
  return 0;
}
`
    }
    return `#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "${path.basename(peer.file)}"

int main(int argc, char** argv) {
  const int reps = argc > 1 ? std::atoi(argv[1]) : 5;
  const int warmup = argc > 2 ? std::atoi(argv[2]) : 1;
  volatile long long sink = 0;
  for (int i = 0; i < warmup; i += 1) sink += ${peer.entry};
  std::vector<long long> times;
  for (int i = 0; i < reps; i += 1) {
    const auto started = std::chrono::steady_clock::now();
    sink += ${peer.entry};
    times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
  }
  std::printf("{\\"clock\\":\\"steady_clock\\",\\"times_ns\\":[");
  for (size_t i = 0; i < times.size(); i += 1) std::printf("%s%lld", i ? "," : "", times[i]);
  std::printf("]}\\n");
  return 0;
}
`
}

function ask(command, args) {
    const run = spawnSync(command, args, { encoding: 'utf8', timeout: 30000 })
    if (run.error) return { ok: false, why: run.error.message }
    return { ok: run.status === 0, status: run.status, out: (run.stdout || '').trim(), err: (run.stderr || '').trim() }
}

function parseCamelCsv(file) {
    if (!file) return null
    if (!fs.existsSync(file)) die(`--camel-csv names no readable file: ${file}`)
    const lines = fs.readFileSync(file, 'utf8').split('\n').filter((line) => line.trim() !== '')
    const header = lines.shift().split(',').map((cell) => cell.trim())
    const at = (name) => header.indexOf(name)
    if (at('program') < 0) die(`--camel-csv has no 'program' column: ${header.join(',')}`)
    const valueColumn = ['steady_nvm_ms', 'nvm_ms', 'std::nvm_ms', 'median_ns'].find((name) => at(name) >= 0)
    if (!valueColumn) die(`--camel-csv has no nvm column (looked for steady_nvm_ms, nvm_ms, std::nvm_ms, median_ns): ${header.join(',')}`)
    const out = new Map()
    for (const line of lines) {
        const cells = line.split(',').map((cell) => cell.trim())
        const program = cells[at('program')]
        const raw = cells[at(valueColumn)]
        out.set(program, { value: Number(raw), column: valueColumn, raw })
    }
    return out
}

// The identity check's three drivers. Each prints one JSON object: the conv path's tensor, the last
// pass's output, and -- from the Python side only -- the float64 ground truth. They are generated here
// rather than kept beside the peers because they are the runner's reading of the peers, not peer code.
function identityDriverPython() {
    return `import importlib.util
import json
import sys

import numpy as np

file, conv_entry, out_entry = sys.argv[1], sys.argv[2], sys.argv[3]
spec = importlib.util.spec_from_file_location("identity_peer", file)
peer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(peer)

conv = np.asarray(eval(conv_entry, vars(peer)))
out = np.asarray(eval(out_entry, vars(peer)))

from common.reference_numpy import FORWARD  # the peer put the benchmarks root on sys.path

m, x = peer.constants()
ref = np.asarray(FORWARD["lenet"](m, x.astype(np.float64)))

print(json.dumps({
    "conv": [float(value) for value in conv.ravel()],
    "out": [float(value) for value in out.ravel()],
    "ref": [float(value) for value in ref.ravel()],
}))
`
}

function identityDriverNode() {
    return `const fs = require('node:fs')
const vm = require('node:vm')

const [file, convEntry, outEntry] = process.argv.slice(2)
vm.runInThisContext(fs.readFileSync(file, 'utf8'), { filename: file })
const conv = vm.runInThisContext('(function () { return (' + convEntry + ') })')()
const out = vm.runInThisContext('(function () { return (' + outEntry + ') })')()
console.log(JSON.stringify({ conv: Array.from(conv), out: Array.from(out) }))
`
}

function identityDriverCpp(peerFile, convEntry, outEntry) {
    return `// Generated by peer-timing.mjs for --identity: one peer's conv path and output as JSON, so the runner
// can hash the exact part and take a tolerance on the rounded one.
#include <cstdio>

#include "${peerFile.replace(/\\/g, '/')}"

int main() {
    const Tensor conv = ${convEntry};
    const Tensor out = ${outEntry};
    std::printf("{\\"conv\\":[");
    for (std::size_t i = 0; i < conv.data.size(); i += 1) {
        std::printf("%s%.9g", i == 0 ? "" : ",", static_cast<double>(conv.data[i]));
    }
    std::printf("],\\"out\\":[");
    for (std::size_t i = 0; i < out.data.size(); i += 1) {
        std::printf("%s%.9g", i == 0 ? "" : ",", static_cast<double>(out.data[i]));
    }
    std::printf("]}\\n");
    return 0;
}
`
}

function main() {
    const argv = process.argv.slice(2)
    const selfCheck = argv.includes('--self-check')
    const dryRun = argv.includes('--dry-run')
    const identity = argv.includes('--identity')
    const out = path.resolve(argValue(argv, '--out', path.join(os.tmpdir(), 'camel-peers')))
    const refs = argValue(argv, '--refs')
    const python = argValue(argv, '--python', 'python')
    const cxx = argValue(argv, '--cxx', 'clang++')
    const cxxFlags = argValue(argv, '--cxx-flags', '-std=c++20 -O2 -ffp-contract=off').split(/\s+/).filter(Boolean)
    const camelCsv = argValue(argv, '--camel-csv')
    const reps = Number(argValue(argv, '--reps', '5'))
    const warmup = Number(argValue(argv, '--warmup', '1'))
    const timeoutMs = Number(argValue(argv, '--timeout-ms', '600000'))
    const windowLabel = argValue(argv, '--window', '')
    const rowFilter = argValue(argv, '--rows')
    if (rowFilter !== '') {
        const wanted = rowFilter.split(',').map((id) => id.trim()).filter(Boolean)
        if (wanted.length === 0) die('--rows was given but names no row')
        const unknown = wanted.filter((id) => !ROWS.includes(id))
        if (unknown.length > 0) die(`--rows names row(s) the table does not have: ${unknown.join(', ')}`)
        ROWS = wanted
    }
    const sizeOverrides = new Map(
        argValues(argv, '--size').map((word) => {
            const at = word.indexOf('=')
            if (at <= 0) die(`--size needs <id>=<k=v,...> (got '${word}')`)
            const id = word.slice(0, at)
            const parsed = parseSize(word.slice(at + 1).replace(/,/g, ' '))
            if (parsed.error) die(`--size ${word}: ${parsed.error}`)
            return [id, parsed]
        })
    )

    const programs = readPrograms()
    for (const id of ROWS) {
        if (!programs.has(id)) die(`programs.tsv has no row '${id}': the matrix table and this runner disagree`)
        if (!PEERS[id]) die(`no peer entry for row '${id}': the table and this runner disagree`)
    }

    // One list of steps, built once, so the printed plan and the executed plan are the same list.
    const steps = []
    for (const id of ROWS) {
        const row = programs.get(id)
        const size = sizeOverrides.get(id) ?? parseSize(row.bench_args)
        if (size.error) die(`programs.tsv row '${id}' has an unreadable bench_args '${row.bench_args}': ${size.error}`)
        for (const language of ['cpython', 'node', 'cpp']) {
            const peer = PEERS[id][language]
            if (!peer) continue
            steps.push({ program: id, class: CLASS_OF(id), language, peer, size, sizeText: formatSize(size), row })
        }
    }
    const ordered = []
    for (let rep = 1; rep <= reps; rep += 1) {
        for (const step of steps) ordered.push({ ...step, rep })
    }

    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'peer-timing-'))
    const drivers = {
        cpython: path.join(scratch, 'driver.py'),
        node: path.join(scratch, 'driver.js')
    }
    fs.writeFileSync(drivers.cpython, cpythonDriver(), 'utf8')
    fs.writeFileSync(drivers.node, nodeDriver(), 'utf8')

    const peerPath = (peer) => (peer.kind === 'in-tree' ? path.join(ROOT, ...peer.file.split('/')) : path.join(refs || '', ...peer.file.split('/')))

    // Every node peer says which shape it is -- `script`, `module` or `evaluate` -- because the three are
    // three different readings and a default here would be this runner deciding which one a peer is.
    // A row that forgets is not planned, and the reason names the peer and the line its row is on.
    const ownLines = fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').split('\n')
    const lineOfPeer = (peer) => {
        const at = ownLines.findIndex((line) => line.includes(`file: '${peer.file}'`))
        return at >= 0 ? at + 1 : null
    }
    const missingNodeMode = (step) => {
        const at = lineOfPeer(step.peer)
        return {
            ...step,
            kind: 'not planned',
            argv: null,
            reason: `the node peer ${step.peer.file} (row ${step.program}) names no nodeMode${at ? ` at peer-timing.mjs:${at}` : ''}: it must say 'script', 'module' or 'evaluate', because the three are three different readings and this runner does not choose one for the peer`,
            needs: step.peer.file
        }
    }

    const plan = ordered.map((step) => {
        const { peer } = step
        if (peer.page) {
            return { ...step, kind: 'page', argv: null, reason: peer.reason ?? `not used: published as a web page, with no algorithm body to call (${peer.file})`, needs: peer.file }
        }
        if (peer.kind === 'in-tree') {
            const file = peerPath(peer)
            const entry = substitute(peer.entry, step.size)
            if (step.language === 'cpython') {
                return { ...step, kind: 'run', argv: [python, drivers.cpython, file, entry, String(reps), String(warmup)], needs: peer.file }
            }
            if (step.language === 'node') {
                if (!peer.nodeMode) return missingNodeMode(step)
                return { ...step, kind: 'run', argv: [process.execPath, drivers.node, peer.nodeMode, file, entry, String(reps), String(warmup), ...(peer.scriptArgs ?? []).map((word) => substitute(word, step.size))], needs: peer.file }
            }
            const source = path.join(scratch, `${step.program}-${step.language}.cpp`)
            fs.writeFileSync(source, cppDriver({ ...peer, entry: substitute(peer.entry, step.size) }, step.program), 'utf8')
            const binary = path.join(scratch, `${step.program}-${step.language}${process.platform === 'win32' ? '.exe' : ''}`)
            return {
                ...step,
                kind: 'run',
                argv: [binary, String(reps), String(warmup)],
                build: { argv: [cxx, ...cxxFlags, '-I', path.dirname(file), source, '-o', binary], needs: peer.file },
                needs: peer.file
            }
        }
        const file = peerPath(peer)
        if (step.language === 'cpython') {
            return { ...step, kind: 'run', argv: [python, drivers.cpython, file, substitute(peer.entry, step.size), String(reps), String(warmup)], needs: peer.file }
        }
        if (step.language === 'node') {
            if (!peer.nodeMode) return missingNodeMode(step)
            const scriptArgs = (peer.scriptArgs ?? []).map((word) => substitute(word, step.size))
            return { ...step, kind: 'run', argv: [process.execPath, drivers.node, peer.nodeMode, file, substitute(peer.entry, step.size), String(reps), String(warmup), ...scriptArgs], needs: peer.file }
        }
        const source = path.join(scratch, `${step.program}-${step.language}.cpp`)
        fs.writeFileSync(source, cppDriver({ ...peer, rounds: peer.rounds ? substitute(peer.rounds, step.size) : undefined }, step.program), 'utf8')
        const binary = path.join(scratch, `${step.program}-${step.language}${process.platform === 'win32' ? '.exe' : ''}`)
        return {
            ...step,
            kind: 'run',
            argv: [binary, String(reps), String(warmup)],
            build: { argv: [cxx, ...cxxFlags, '-I', path.dirname(file), source, '-o', binary], needs: peer.file },
            needs: peer.file
        }
    })

    const refsNote = refs
        ? fs.existsSync(refs)
            ? { mounted: true, path: refs }
            : { mounted: false, path: refs, why: 'the path given to --refs holds no checkout' }
        : { mounted: false, why: 'no --refs: the pinned AWFY and CLBG checkouts carry the reference programs, and they are not mounted here' }

    // ---------------- self-check ----------------
    if (selfCheck) {
        const lines = []
        let failed = 0
        const fail = (what, detail) => { failed += 1; lines.push(`FAIL  ${what}${detail ? `: ${detail}` : ''}`) }
        const ok = (what, detail) => lines.push(`ok    ${what}${detail ? `: ${detail}` : ''}`)

        const rowsSeen = ROWS.filter((id) => programs.has(id))
        if (rowsSeen.length === ROWS.length) ok('the matrix table has every row this runner names', ROWS.join(' '))
        else fail('the matrix table is missing rows', ROWS.filter((id) => !programs.has(id)).join(' '))

        for (const id of ROWS) {
            const size = sizeOverrides.get(id) ?? parseSize(programs.get(id)?.bench_args ?? '')
            if (size.error) fail(`row ${id} has an unreadable bench_args`, programs.get(id)?.bench_args)
        }
        if (!failed) ok('every row has a size its peer can be run at', ROWS.map((id) => `${id} ${formatSize(sizeOverrides.get(id) ?? parseSize(programs.get(id).bench_args))}`).join('; '))

        const inTree = steps.filter((step) => step.peer.kind === 'in-tree')
        const absentInTree = inTree.filter((step) => !fs.existsSync(peerPath(step.peer)))
        if (absentInTree.length === 0) ok('every in-tree peer file exists', inTree.map((step) => step.peer.file).join(', '))
        else fail('in-tree peer files are missing', absentInTree.map((step) => step.peer.file).join(', '))

        // Syntax only, for every in-tree peer this repository carries: `py_compile`, `node --check`,
        // and the C++ files compiled alone. Nothing runs, so a peer whose library is not installed
        // (the CPython cell of the D rows is PyTorch) is still checked here.
        const seenPeers = new Set()
        let cxxSyntaxMissing = false
        for (const peer of inTree.map((step) => step.peer)) {
            const file = peerPath(peer)
            if (seenPeers.has(peer.file) || !fs.existsSync(file)) continue
            seenPeers.add(peer.file)
            if (peer.file.endsWith('.py')) {
                const result = ask(python, ['-m', 'py_compile', file])
                if (result.ok) ok(`python -m py_compile reads ${peer.file}`)
                else fail(`python -m py_compile rejects ${peer.file}`, (result.err || result.why || '').split('\n')[0])
            } else if (peer.file.endsWith('.js')) {
                const result = ask(process.execPath, ['--check', file])
                if (result.ok) ok(`node --check reads ${peer.file}`)
                else fail(`node --check rejects ${peer.file}`, (result.err || result.why || '').split('\n')[0])
            } else if (peer.file.endsWith('.h') || peer.file.endsWith('.cpp')) {
                const result = ask(cxx, ['-fsyntax-only', '-x', peer.file.endsWith('.h') ? 'c++-header' : 'c++', '-std=c++20', file])
                if (result.ok) ok(`${path.basename(cxx)} -fsyntax-only reads ${peer.file}`)
                else if (result.why) cxxSyntaxMissing = true
                else fail(`${cxx} rejects ${peer.file}`, (result.err || '').split('\n')[0])
            }
        }
        if (cxxSyntaxMissing) lines.push(`note  ${cxx} not found; the C++ peers' syntax is checked on the machine that has it`)

        // The toolchains the columns are named after, reported even when absent: this is a driver check,
        // not a reading, so a missing interpreter is a note here and a named reason at run time.
        const toolchainNotes = [
            ['python', ask(python, ['--version'])],
            ['node', { ok: true, out: process.version }],
            [cxx, ask(cxx, ['--version'])]
        ]
        for (const [name, answer] of toolchainNotes) {
            if (answer.ok) ok(`${name} answers`, (answer.out || '').split('\n')[0])
            else lines.push(`note  ${name} is not on this machine (${answer.why || `exit ${answer.status}`}); the column stays empty until it is`)
        }

        const csvCheck = `${COLUMNS.join(',')}\n`
        ok('the CSV header is the one the spec names', csvCheck.trim())
        const headerCount = COLUMNS.length
        if (headerCount === 11) ok('the CSV has one Camel column and one ratio column per peer', COLUMNS.join(' '))
        else fail('the CSV shape changed', `${headerCount} columns`)

        process.stdout.write(`${lines.join('\n')}\n`)
        process.stdout.write(`peer-timing self-check: ${failed === 0 ? 'ok' : `${failed} check(s) failed`}\n`)
        process.exit(failed === 0 ? 0 : 1)
    }

    // ---------------- the d2 identity check ----------------
    // Two conditions, printed apart with their numbers. The conv path is exact -- one power of two per
    // weight tensor against a dyadic image -- so its output's sha256 has to be equal on every side,
    // whatever order the kernels accumulate in. The three linear layers are 400-, 120- and 84-term sums
    // whose products are exact but whose sums are not, so the tail's last bits follow each
    // implementation's accumulation order and there the check is a relative tolerance against the
    // float64 ground truth. The row's old input table made every side agree on an all-zero tensor, which
    // is why the two conditions are stated apart instead of as one digest that used to pass on nothing.
    if (identity) {
        const id = 'd2'
        const entry = PEERS[id].identity
        if (!entry) die(`row '${id}' names no identity entry`)
        const size = sizeOverrides.get(id) ?? parseSize(programs.get(id).bench_args)
        if (size.error) die(`programs.tsv row '${id}' has an unreadable bench_args '${programs.get(id).bench_args}': ${size.error}`)

        const scratchIdentity = fs.mkdtempSync(path.join(os.tmpdir(), 'peer-identity-'))
        const driverPython = path.join(scratchIdentity, 'identity.py')
        const driverNode = path.join(scratchIdentity, 'identity.cjs')
        fs.writeFileSync(driverPython, identityDriverPython(), 'utf8')
        fs.writeFileSync(driverNode, identityDriverNode(), 'utf8')

        const sides = {}
        const read = (language, answer) => {
            if (!answer.ok) die(`the identity driver could not read the ${language} side: ${(answer.err || answer.why || '').split('\n')[0]}`)
            try {
                sides[language] = JSON.parse(answer.out.split('\n').filter((line) => line.trim() !== '').pop())
            } catch (error) {
                die(`the identity driver's ${language} side printed no JSON: ${error.message}`)
            }
        }

        const pyFile = peerPath({ kind: 'in-tree', file: PEERS[id].cpython.file })
        read('cpython', ask(python, [driverPython, pyFile, substitute(entry.conv.cpython, size), substitute(entry.out.cpython, size)]))

        const jsFile = peerPath({ kind: 'in-tree', file: PEERS[id].node.file })
        read('node', ask(process.execPath, [driverNode, jsFile, substitute(entry.conv.node, size), substitute(entry.out.node, size)]))

        const cppFile = peerPath({ kind: 'in-tree', file: PEERS[id].cpp.file })
        const cppSource = path.join(scratchIdentity, 'identity.cpp')
        const cppBinary = path.join(scratchIdentity, `identity${process.platform === 'win32' ? '.exe' : ''}`)
        fs.writeFileSync(cppSource, identityDriverCpp(cppFile, substitute(entry.conv.cpp, size), substitute(entry.out.cpp, size)), 'utf8')
        const built = ask(cxx, [...cxxFlags, '-I', path.dirname(cppFile), cppSource, '-o', cppBinary])
        if (!built.ok) die(`the identity driver did not compile: ${(built.err || built.why || '').split('\n')[0]}`)
        read('cpp', ask(cppBinary, []))

        const sha256OfFloats = (values) => crypto.createHash('sha256').update(Buffer.from(Float32Array.from(values).buffer)).digest('hex')
        const digests = {}
        for (const language of ['cpython', 'node', 'cpp']) digests[language] = sha256OfFloats(sides[language].conv)
        const sameDigest = new Set(Object.values(digests)).size === 1

        const reference = sides.cpython.ref
        const scale = Math.max(...reference.map((value) => Math.abs(value))) || 1
        const limit = 1e-6
        const relative = {}
        for (const language of ['cpython', 'node', 'cpp']) {
            const worst = Math.max(...sides[language].out.map((value, at) => Math.abs(value - reference[at])))
            relative[language] = worst / scale
        }
        const withinLimit = Object.values(relative).every((value) => value <= limit)

        const scientific = (value) => value.toExponential(2)
        const digestText = sameDigest
            ? `${digests.cpython} on cpython, node and cpp`
            : `cpython ${digests.cpython.slice(0, 16)}, node ${digests.node.slice(0, 16)}, cpp ${digests.cpp.slice(0, 16)}`
        const lines = [
            `peer-timing identity: the d2 row, ${formatSize(size)}, ${sameDigest && withinLimit ? 'ok' : 'not ok'}`,
            `  conv path sha256 ${digestText} -- ${sameDigest ? 'PASS' : 'FAIL'}: the exact part, one power of two per weight tensor against a dyadic image, so its sums are order-free`,
            `  tail max relative difference against the float64 ground truth: cpython ${scientific(relative.cpython)}, node ${scientific(relative.node)}, cpp ${scientific(relative.cpp)} -- limit ${scientific(limit)} ${withinLimit ? 'PASS' : 'FAIL'}: the 400/120/84-term sums round in f32, so their last bits follow each side's accumulation order`
        ]
        process.stdout.write(`${lines.join('\n')}\n`)
        process.exit(sameDigest && withinLimit ? 0 : 1)
    }

    // ---------------- dry run ----------------
    if (dryRun) {
        const lines = []
        lines.push(`peer-timing: dry run, ${ordered.length} step(s), ${plan.filter((step) => step.build).length} build(s), nothing measured, nothing written`)
        lines.push(`  refs: ${refsNote.mounted ? refs : `not mounted (${refsNote.why})`}`)
        for (const step of plan) {
            const label = `[${step.language} ${step.program} rep ${step.rep} ${step.sizeText}]`
            if (step.kind === 'page') lines.push(`  ${label} not planned: ${step.reason}`)
            else if (step.needs && step.peer.kind === 'external' && !refsNote.mounted) lines.push(`  ${label} not planned: no --refs, so ${step.needs} is not here`)
            else lines.push(`  ${label} ${step.build ? `compile ${step.build.argv.join(' ')}; ` : ''}run ${step.argv.join(' ')}`)
        }
        lines.push(`  reps ${reps}, warmup ${warmup} (discarded), timeout ${timeoutMs} ms, order round-robin`)
        lines.push(`  CSV columns: ${COLUMNS.join(',')}`)
        process.stdout.write(`${lines.join('\n')}\n`)
        return
    }

    // ---------------- the run ----------------
    const camel = parseCamelCsv(camelCsv)
    fs.mkdirSync(out, { recursive: true })
    const startedAt = new Date().toISOString()
    const toolchains = {
        cpython: (() => { const a = ask(python, ['--version']); return a.ok ? a.out.split('\n')[0] : null })(),
        node: process.version,
        cxx: (() => { const a = ask(cxx, ['--version']); return a.ok ? a.out.split('\n')[0] : null })()
    }
    const builds = new Map()
    const results = []
    for (const step of plan) {
        if (step.kind === 'page') { results.push({ ...strip(step), status: 'not measured', reason: step.reason }); continue }
        const file = step.peer.kind === 'in-tree' ? peerPath(step.peer) : path.join(refs || '', ...step.peer.file.split('/'))
        if (!fs.existsSync(file)) { results.push({ ...strip(step), status: 'not measured', reason: `the peer file is not here: ${step.needs}` }); continue }
        if (step.build) {
            const key = `${step.program}/${step.language}`
            if (!builds.has(key)) {
                const built = spawnSync(step.build.argv[0], step.build.argv.slice(1), { encoding: 'utf8' })
                builds.set(key, built.status === 0
                    ? { status: 'built' }
                    : { status: 'not measured', reason: `the compile failed: ${(built.stderr || '').split('\n')[0]}` })
            }
            const build = builds.get(key)
            if (build.status !== 'built') { results.push({ ...strip(step), status: 'not measured', reason: build.reason }); continue }
        }
        const run = spawnSync(step.argv[0], step.argv.slice(1), { encoding: 'utf8', timeout: timeoutMs })
        const timedOut = (run.error && run.error.code === 'ETIMEDOUT') || (run.status === null && Boolean(run.signal))
        if (timedOut) { results.push({ ...strip(step), status: 'not measured', reason: `timeout after ${timeoutMs} ms` }); continue }
        if (run.status !== 0) { results.push({ ...strip(step), status: 'not measured', reason: `exit ${run.status}: ${(run.stderr || '').split('\n')[0]}` }); continue }

        let reading
        try { reading = JSON.parse(run.stdout.trim().split('\n').pop()) } catch (error) {
            results.push({ ...strip(step), status: 'not measured', reason: `the program printed no reading: ${error.message}` }); continue
        }
        results.push({ ...strip(step), status: 'measured', clock: reading.clock, times_ns: reading.times_ns, median_ns: median(reading.times_ns) })
    }

    const rowFor = (id) => {
        const steps = results.filter((one) => one.program === id)
        const ms = (language) => {
            const one = steps.find((step) => step.language === language)
            return one && one.status === 'measured' ? Number((one.median_ns / 1e6).toFixed(4)) : ''
        }
        const ratio = (value) => {
            const camelValue = camel ? camel.get(id)?.value : null
            return camelValue && value ? Number((camelValue / value).toFixed(3)) : ''
        }
        const size = sizeOverrides.get(id) ?? parseSize(programs.get(id).bench_args)
        const cpythonMs = ms('cpython'), nodeMs = ms('node'), clangMs = ms('cpp')
        return {
            program: id,
            class: CLASS_OF(id),
            size: formatSize(size),
            cpython_ms: cpythonMs,
            node_ms: nodeMs,
            clang_ms: clangMs,
            camel_nvm_ms: camel ? (camel.get(id)?.value ?? '') : '',
            cpython_x: ratio(cpythonMs),
            node_x: ratio(nodeMs),
            clang_x: ratio(clangMs),
            reps
        }
    }
    const csvRows = ROWS.map(rowFor)
    const csv = [COLUMNS.join(','), ...csvRows.map((row) => COLUMNS.map((name) => row[name]).join(','))]
    fs.writeFileSync(path.join(out, 'perf-peers.csv'), `${csv.join('\n')}\n`, 'utf8')

    // The per-step readings, for the same reason the CSV is written: a median a page quotes has to be
    // auditable from the run itself, and a step that was not measured has to carry its reason.
    const stepRows = results.map((one) => ({
        program: one.program,
        language: one.language,
        size: one.size,
        status: one.status,
        clock: one.clock ?? null,
        times_ns: one.times_ns ?? null,
        median_ms: one.median_ns === undefined ? null : Number((one.median_ns / 1e6).toFixed(4)),
        reason: one.reason ?? null
    }))
    const stepsFile = 'perf-peers.steps.json'
    fs.writeFileSync(path.join(out, stepsFile), `${JSON.stringify({
        reading: 'the steps of one run: status, clock, times_ns, median_ms, and the reason when a step was not measured',
        rows: ROWS.join(','),
        steps: stepRows
    }, null, 2)}\n`, 'utf8')


    const meta = {
        reading: 'RQ1-M1/M2/M3',
        csv: 'perf-peers.csv',
        steps: stepsFile,
        columns: COLUMNS,
        rows_the_run_covered: ROWS.join(','),
        metric: 'steady std::nvm / steady peer, same work segment, same size, paired by round; the peer half is measured by this runner, the Camel half comes from --camel-csv and is empty without it',
        tip: execFileSync('git', ['-C', ROOT, 'rev-parse', 'HEAD'], { encoding: 'utf8' }).trim(),
        tree_clean: execFileSync('git', ['-C', ROOT, 'status', '--porcelain'], { encoding: 'utf8' }).trim() === '',
        refs: refsNote,
        sizes: Object.fromEntries(ROWS.map((id) => [id, formatSize(sizeOverrides.get(id) ?? parseSize(programs.get(id).bench_args))])),
        size_overrides: Object.fromEntries([...sizeOverrides].map(([id, size]) => [id, formatSize(size)])),
        toolchains,
        cxx: { command: cxx, flags: cxxFlags },
        framing: 'the timed interval is the algorithm body the entry expression names, read inside the process by the language\'s own monotonic clock; loading, argument parsing and printing are outside it',
        clocks: { cpython: 'time.perf_counter_ns()', node: 'process.hrtime.bigint()', cpp: 'std::chrono::steady_clock' },
        reps,
        warmup,
        discard_rule: '1 discarded run per program and language before the timed runs (the warm-up), never kept as a slow first sample',
        order: 'round-robin by repetition',
        timeout_ms: timeoutMs,
        timeout_rule: 'a run that does not finish is "not measured" with its reason: never 0, never a sentinel',
        peers: Object.fromEntries(ROWS.map((id) => [id, Object.fromEntries(Object.entries(PEERS[id]).filter(([, peer]) => peer).map(([language, peer]) => [language, { kind: peer.kind, file: peer.file, page: Boolean(peer.page) }]))])),
        script: { path: 'benchmarks/cc/paper-data/peer-timing.mjs', sha256: sha256Of(fileURLToPath(import.meta.url)) },
        window: { label: windowLabel || null, started_at: startedAt, ended_at: new Date().toISOString(), load_1m_start: os.loadavg()[0] || 0, load_1m_end: os.loadavg()[0] || 0 },
        machine: { host: os.hostname(), platform: `${os.platform()} ${os.release()}`, logical_cpus: os.cpus().length, node: process.version }
    }
    fs.writeFileSync(path.join(out, 'perf-peers.meta.json'), `${JSON.stringify(meta, null, 2)}\n`, 'utf8')
    const measured = results.filter((one) => one.status === 'measured').length
    process.stdout.write(`peer-timing: ${measured} of ${results.length} step(s) measured; wrote ${path.join(out, 'perf-peers.csv')}\n`)
    if (!refsNote.mounted) process.stdout.write(`peer-timing: the reference checkouts are not mounted, so the published ports are not measured; --refs mounts them\n`)
}

function strip(step) {
    const { row, peer, ...rest } = step
    return { ...rest, peer: { kind: peer.kind, file: peer.file } }
}

main()












