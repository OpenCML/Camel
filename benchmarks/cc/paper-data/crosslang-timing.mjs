#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The second batch's cross-language timing runner: `cpython`, `node` and `gxx` for the RQ1 reference
 * columns. It measures nothing on its own -- it drives each reference program inside its own
 * language's high-resolution clock and reports what that program printed, so the number belongs to
 * the program and not to this runner.
 *
 * What it fixes, because the paper's caption states it:
 *
 *   framing    the timed interval is the algorithm body the entry expression names; import, argument
 *              parsing and printing are outside it. Not a stopwatch outside the process, not the whole
 *              process -- the start-up that `perf-startup` reads is a different quantity and is read
 *              elsewhere.
 *   clock      `time.perf_counter_ns()` (cpython), `process.hrtime.bigint()` (node),
 *              `std::chrono::steady_clock` (gxx). Each is the language's own monotonic high-resolution
 *              clock, read inside the process, and the driver prints the nanoseconds it saw.
 *   warm-up    1 discarded run, then 5 timed runs, per program and language; the column takes the
 *              median of the timed runs. `node`'s discard is also V8's warm-up, and it is discarded
 *              for that reason rather than kept as a slow first sample.
 *   order      round-robin: repetition 1 of every program in every language, then repetition 2, and so
 *              on. Never one language to completion: a load change during the window would otherwise
 *              land on one language and read as a property of that language.
 *   timeout    a run that does not finish inside `--timeout-ms` is recorded as **not measured** with
 *              its reason, never as 0 and never as a large number: a timeout is the absence of a
 *              reading, and a sentinel would be averaged.
 *   compile    `gxx` compiles before the timed segment and the compile is recorded as its own
 *              millisecond count, outside every timed value.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/crosslang-timing.mjs [cpython|node|gxx|all] [--dry-run]
 *        [--refs <pinned checkout>] [--out <dir>] [--reps 5] [--warmup 1] [--timeout-ms 120000]
 *        [--write-meta <file>] [--window <label>] [--camel <path>]
 *
 * `--dry-run` prints the whole plan -- order, argv, timeouts, the meta skeleton -- and writes nothing;
 * it runs no program. Exit 0 when the plan was printed (or the run finished), 1 when a step failed,
 * 2 when an argument or the tree cannot be read.
 */

import { execFileSync, spawnSync } from 'node:child_process'
import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..', '..')

const exit2 = (message) => {
  process.stderr.write(`crosslang-timing: ${message}\n`)
  process.exit(2)
}

function argValue(argv, flag, fallback = '') {
  const i = argv.indexOf(flag)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}

const die = (message) => {
  process.stderr.write(`crosslang-timing: ${message}\n`)
  process.exit(2)
}

// The set is `benchmarks/rq1/crosslang/manifest.toml`'s, in its order, and every path below is the one
// the manifest writes. `kind` matters: the AWFY entries are runnable sources, while the CLBG entries are
// the published *pages* (`public/program/*.html`) -- the manifest names a page because that is what the
// collection publishes, so the source has to be extracted from it before anything can run, and this
// runner never pretends a page is a program.
//
// `entry`/`nodeEntry`/`cppClass` are the framing expressions, and `entryCheck` is what has to be read
// against the pinned checkout before the window: a wrong expression records "not measured", never a
// number, which is why the check is cheap enough to do on the day.
const PROGRAMS = [
  {
    id: 'awfy-queens',
    kind: 'source',
    file: 'benchmarks/Python/queens.py',
    node: 'benchmarks/JavaScript/queens.js',
    cpp: 'benchmarks/C++/src/queens.h',
    entry: 'Queens().run',
    nodeEntry: 'exports.newInstance().innerBenchmarkLoop(1)',
    nodeMode: 'module',
    cppClass: 'Queens',
    entryCheck: 'class Queens with run() in the .py; class Queens and its run() in the .js; class Queens : public Benchmark with innerBenchmarkLoop(int) in the .h, built against the collection\'s harness.h'
  },
  {
    id: 'awfy-permute',
    kind: 'source',
    file: 'benchmarks/Python/permute.py',
    node: 'benchmarks/JavaScript/permute.js',
    cpp: 'benchmarks/C++/src/permute.h',
    entry: 'Permute().run',
    nodeEntry: 'exports.newInstance().innerBenchmarkLoop(1)',
    nodeMode: 'module',
    cppClass: 'Permute',
    entryCheck: 'class Permute with run(); the .js defines Permute and run(); class Permute : public Benchmark in the .h'
  },
  {
    id: 'awfy-sieve',
    kind: 'source',
    file: 'benchmarks/Python/sieve.py',
    node: 'benchmarks/JavaScript/sieve.js',
    cpp: 'benchmarks/C++/src/sieve.h',
    entry: 'Sieve().run',
    nodeEntry: 'exports.newInstance().innerBenchmarkLoop(1)',
    nodeMode: 'module',
    cppClass: 'Sieve',
    entryCheck: 'class Sieve with run(); class Sieve : public Benchmark in the .h'
  },
  {
    id: 'awfy-mandelbrot',
    kind: 'source',
    file: 'benchmarks/Python/mandelbrot.py',
    node: 'benchmarks/JavaScript/mandelbrot.js',
    cpp: 'benchmarks/C++/src/mandelbrot.h',
    entry: 'Mandelbrot().run',
    nodeEntry: 'exports.newInstance().innerBenchmarkLoop(1)',
    nodeMode: 'module',
    cppClass: 'Mandelbrot',
    entryCheck: 'class Mandelbrot with run(); class Mandelbrot : public Benchmark in the .h'
  },
  {
    id: 'clbg-nbody',
    kind: 'page',
    file: 'public/program/nbody-python3-2.html',
    node: null,
    cpp: 'public/program/nbody-clang-2.html',
    entry: null,
    nodeEntry: null,
    nodeMode: null,
    cppClass: null,
    unusedReason: 'not used: published as a web page, with no algorithm body to call',
    entryCheck: 'the manifest names published pages, not runnable files: `nbody-python3-2.html` and `nbody-clang-2.html` carry the source in the page body, so the source has to be extracted (and its check value -0.169075164 confirmed) before any run; the page has no run()/class entry to frame'
  },
  {
    id: 'clbg-spectralnorm',
    kind: 'page',
    file: 'public/program/spectralnorm-python3-4.html',
    node: null,
    cpp: 'public/program/spectralnorm-clang-1.html',
    entry: null,
    nodeEntry: null,
    nodeMode: null,
    cppClass: null,
    unusedReason: 'not used: published as a web page, with no algorithm body to call',
    entryCheck: 'the manifest names published pages, not runnable files: `spectralnorm-python3-4.html` and `spectralnorm-clang-1.html` carry the source in the page body, so the source has to be extracted (and its check value 1.274224153 confirmed) before any run'
  }
]

// One driver per language. Each takes its program, its entry expression and the counts on the command
// line, runs the warm-up outside the clock, and prints the nanoseconds of the timed runs -- a JSON
// line, so the value is the program's own reading and this runner only copies it.
function cpythonDriver() {
  return `import importlib.util, json, sys, time
path, entry, reps, warmup = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
sys.argv = [sys.argv[0]]
spec = importlib.util.spec_from_file_location("ref", path)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
run = eval(entry, vars(module))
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

// The published JavaScript peers are modules, not scripts: they `require` their collection's benchmark
// class, and a class declared at the top of a module is not a global. So the file is loaded the way its
// collection loads it -- through `createRequire`, against the checkout it lives in -- and the timed value
// is the entry expression evaluated against that module's exports; the load stays outside every timed
// value. A file whose work is its own top-level statements is timed as that module evaluation and says so.
function nodeDriver() {
  return `const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const { createRequire } = require('node:module')
const [mode, file, entry, repsArg, warmupArg] = process.argv.slice(2)
const reps = Number(repsArg)
const warmup = Number(warmupArg)
const resolved = path.resolve(file)
const source = fs.readFileSync(resolved, 'utf8')
const loaded = vm.runInThisContext('(function (exports, require, module, __filename, __dirname) {' + source + '\\n})', { filename: resolved })
const requireHere = createRequire(resolved)
const load = () => {
  const module = { exports: {} }
  loaded(module.exports, requireHere, module, resolved, path.dirname(resolved))
  return module.exports
}
let run
let framing
if (mode === 'evaluate') {
  run = () => { load() }
  framing = 'the evaluation of the file own module body, which is where this published script does its work'
} else {
  const exportsOf = load()
  const call = vm.runInThisContext('(function (exports) { return (' + entry + ') })')
  run = () => { call(exportsOf) }
  framing = 'the entry expression against the module exports, the module load outside the timed values'
}
for (let i = 0; i < warmup; i += 1) run()
const times = []
for (let i = 0; i < reps; i += 1) {
  const started = process.hrtime.bigint()
  run()
  times.push(Number(process.hrtime.bigint() - started))
}
console.log(JSON.stringify({ clock: 'hrtime.bigint', times_ns: times, framing }))
`
}

// The C++ driver includes the collection's own header and its harness, and times the benchmark object's
// body with `steady_clock`. The compile is a separate step (the runner records its milliseconds) and is
// outside every timed value.
function cppDriver(program) {
  return `#include <chrono>
#include <cstdio>
#include <vector>
#include "harness.h"
#include "${path.basename(program.cpp)}"

class Timed : public Benchmark {
public:
  bool innerBenchmarkLoop(int innerIterations) override {
    return ${program.cppClass}().innerBenchmarkLoop(innerIterations);
  }
  const char* name() override { return "${program.id}"; }
};

int main(int argc, char** argv) {
  const int reps = argc > 1 ? atoi(argv[1]) : 5;
  const int warmup = argc > 2 ? atoi(argv[2]) : 1;
  Timed benchmark;
  for (int i = 0; i < warmup; i += 1) benchmark.innerBenchmarkLoop(1);
  std::vector<long long> times;
  for (int i = 0; i < reps; i += 1) {
    const auto started = std::chrono::steady_clock::now();
    benchmark.innerBenchmarkLoop(1);
    times.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - started)
                        .count());
  }
  std::printf("{");
  std::printf("\\"clock\\":\\"steady_clock\\",\\"times_ns\\":[");
  for (size_t i = 0; i < times.size(); i += 1) std::printf("%s%lld", i ? "," : "", times[i]);
  std::printf("]}\\n");
  return 0;
}
`
}

function median(values) {
  const numbers = values.filter((v) => Number.isFinite(v)).sort((a, b) => a - b)
  if (numbers.length === 0) return ''
  const middle = Math.floor(numbers.length / 2)
  return numbers.length % 2 ? numbers[middle] : (numbers[middle - 1] + numbers[middle]) / 2
}

// The relation between the tree the reading is taken on and the pin it is compared to, in both
// directions, plus the two probes that say the tree is the one quoted. No number is a reading here.
function pinRelation(pin) {
  const git = (args) => execFileSync('git', args, { cwd: ROOT, encoding: 'utf8' }).trim()
  const ahead = Number(git(['rev-list', '--count', `${pin}..HEAD`]))
  const behind = Number(git(['rev-list', '--count', `HEAD..${pin}`]))
  const hasDm = fs.existsSync(path.join(ROOT, 'src', 'dm'))
  const coreDirs = fs.existsSync(path.join(ROOT, 'src'))
    ? fs.readdirSync(path.join(ROOT, 'src')).filter((name) => name.startsWith('core'))
    : []
  return { pin, ahead, behind, markers: { 'src/dm': hasDm, 'src/core-*': coreDirs.length > 0 } }
}

function sha256Of(file) {
  return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
}

// The toolchains a cross-language reading was taken with, asked of the programs themselves rather than
// assumed from the platform: a version string, the executable that answered, and that executable's
// sha256. A piece that cannot be read is `null` with the reason beside it, never a guess.
function ask(command, args) {
  const run = spawnSync(command, args, { encoding: 'utf8', timeout: 20000 })
  if (run.error) return { ok: false, why: run.error.message }
  if (run.status !== 0) return { ok: false, why: `exit ${run.status}` }
  return { ok: true, out: (run.stdout || '').trim() }
}

function toolchainEntry(version, exePath) {
  if (!version) return { version: null, path: exePath, sha256: null, unread: 'the version could not be read' }
  if (!exePath) return { version, path: null, sha256: null, unread: 'the executable path could not be read' }
  const sha = fs.existsSync(exePath) ? sha256Of(exePath) : null
  return { version, path: exePath, sha256: sha, unread: sha ? null : 'the executable named is not a readable file' }
}

// The column is labelled with the compiler that measured it, not with the family it belongs to: a
// reading taken with clang++ says so, and `gxx` stays the machine key the contract names. The version
// is the one in that compiler's own --version line, not a number typed here.
function cxxLabel(cxx, versionLine) {
  if (!versionLine) return null
  const version = (versionLine.match(/\d+\.\d+(?:\.\d+)?(?:[-\w.]*)?/) || [])[0] || null
  const name = path.basename(String(cxx)).replace(/\.exe$/i, '')
  return version ? `C++ (${name} ${version})` : `C++ (${name})`
}

function readToolchains(python, cxx) {
  const cpython = (() => {
    const version = ask(python, ['--version'])
    const pathAnswer = ask(python, ['-c', 'import sys; print(sys.executable)'])
    const exe = pathAnswer.ok ? pathAnswer.out.split('\n').pop().trim() : null
    const entry = toolchainEntry(version.ok ? version.out.split('\n')[0] : null, exe)
    if (!version.ok && !entry.unread) entry.unread = `python could not be asked for its version: ${version.why}`
    return entry
  })()
  const nodeToolchain = toolchainEntry(process.version, process.execPath)
  const gxx = (() => {
    const version = ask(cxx, ['--version'])
    const found = ask(process.platform === 'win32' ? 'where' : 'which', [cxx])
    const exe = found.ok ? found.out.split('\n')[0].trim() : null
    const entry = toolchainEntry(version.ok ? version.out.split('\n')[0] : null, exe)
    if (!version.ok) entry.unread = `${cxx} could not be asked for its version: ${version.why}`
    return entry
  })()
  const numpy = (() => {
    const version = ask(python, ['-c', 'import numpy; print(numpy.__version__)'])
    return version.ok
      ? { version: version.out.split('\n').pop().trim() }
      : { version: null, unread: 'numpy is not importable by this interpreter' }
  })()
  return { cpython, node: nodeToolchain, gxx, numpy }
}

function main() {
  const argv = process.argv.slice(2)
  const wanted = argv[0] && !argv[0].startsWith('--') ? argv[0] : 'all'
  if (!['cpython', 'node', 'gxx', 'all'].includes(wanted)) exit2(`name one of cpython, node, gxx, all (got ${wanted})`)

  const dryRun = argv.includes('--dry-run')
  const refs = argValue(argv, '--refs')
  const out = path.resolve(argValue(argv, '--out', path.join(os.tmpdir(), 'camel-crosslang')))
  const reps = Number(argValue(argv, '--reps', '5'))
  const warmup = Number(argValue(argv, '--warmup', '1'))
  const timeoutMs = Number(argValue(argv, '--timeout-ms', '120000'))
  const windowLabel = argValue(argv, '--window', '')
  const camel = argValue(argv, '--camel')
  // The driver is a script, not a program: a script path handed to spawn is EFTYPE on Windows, so
  // the interpreter is named here and the plan prints it.
  const python = argValue(argv, '--python', 'python')
  // The C++ column is named by the caller: the machine that runs the window may have no g++, and a
  // compiler it does have (clang++, cl) is stated here with its own flags rather than guessed at.
  const cxx = argValue(argv, '--cxx', 'g++')
  const cxxFlags = argValue(argv, '--cxx-flags', '-O2 -std=c++17').split(/\s+/).filter(Boolean)
  const node = process.execPath
  const metaFile = argValue(argv, '--write-meta')
  const pin = argValue(argv, '--pin', '')

  const languages = wanted === 'all' ? ['cpython', 'node', 'gxx'] : [wanted]

  // Two read-only modes, both of them the mount list the window needs: `--list-entries` prints what has
  // to be read against the checkout, `--check-refs <dir>` says which of the named files are there.
  if (argv.includes('--list-entries')) {
    for (const program of PROGRAMS) {
      process.stdout.write(`${program.id} [${program.kind}]\n`)
      if (program.file) process.stdout.write(`  cpython: ${program.file}  entry ${program.entry ?? '(a page: source must be extracted first)'}\n`)
      if (program.node) process.stdout.write(`  node:    ${program.node}  entry ${program.nodeEntry}\n`)
      if (program.cpp) process.stdout.write(`  gxx:     ${program.cpp}  class ${program.cppClass ?? '(a page: source must be extracted first)'}\n`)
      process.stdout.write(`  check:   ${program.entryCheck}\n`)
    }
    return
  }

  const checkRefs = argValue(argv, '--check-refs')
  if (checkRefs) {
    let present = 0
    let missing = 0
    for (const program of PROGRAMS) {
      for (const [language, rel] of [
        ['cpython', program.file],
        ['node', program.node],
        ['gxx', program.cpp]
      ]) {
        if (!rel) continue
        if (!languages.includes(language)) continue
        const full = path.join(checkRefs, rel)
        const there = fs.existsSync(full)
        if (there) present += 1
        else missing += 1
        const note = program.kind === 'page' ? ' (published page: the source has to be extracted)' : ''
        process.stdout.write(`  ${there ? 'present' : 'missing'}  ${language.padEnd(7)} ${rel}${note}\n`)
      }
    }
    process.stdout.write(`check-refs: ${present} present, ${missing} missing under ${checkRefs}\n`)
    if (missing) process.exitCode = 1
    return
  }

  const steps = []
  // Round-robin, built once so the printed plan and the executed plan are the same list.
  for (let rep = 0; rep < reps; rep += 1) {
    for (const program of PROGRAMS) {
      for (const language of languages) {
        if (language === 'node' && !program.node) continue
        steps.push({ rep: rep + 1, program: program.id, language, programSpec: program })
      }
    }
  }

  const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'crosslang-driver-'))
  const drivers = {
    cpython: path.join(scratch, 'driver.py'),
    node: path.join(scratch, 'driver.js'),
    gxx: null
  }
  fs.writeFileSync(drivers.cpython, cpythonDriver(), 'utf8')
  fs.writeFileSync(drivers.node, nodeDriver(), 'utf8')

  const refsNote = refs
    ? fs.existsSync(refs)
      ? { mounted: true, path: refs }
      : { mounted: false, path: refs, why: 'the path given to --refs holds no checkout' }
    : { mounted: false, why: 'no --refs: the pinned collection checkout is what carries the reference programs, and it is not mounted' }

  const plan = steps.map((step) => {
    const program = step.programSpec
    if (program.kind === 'page') {
      const named = step.language === 'cpython' ? program.file : program.cpp
      return {
        ...step,
        kind: 'page',
        argv: null,
        timeout_ms: timeoutMs,
        needs: named,
        reason: program.unusedReason
      }
    }
    if (step.language === 'cpython') {
      return {
        ...step,
        argv: [python, drivers.cpython, path.join(refs, program.file), program.entry, String(reps), String(warmup)],
        timeout_ms: timeoutMs,
        needs: program.file
      }
    }
    if (step.language === 'node') {
      return {
        ...step,
        argv: [node, drivers.node, program.nodeMode, path.join(refs, program.node), program.nodeEntry ?? '', String(reps), String(warmup)],
        timeout_ms: timeoutMs,
        needs: program.node
      }
    }
    return {
      ...step,
      argv: [path.join(scratch, program.id), String(reps), String(warmup)],
      timeout_ms: timeoutMs,
      needs: program.cpp
    }
  })

  // One build per program, before the first run: the compile is the same for every repetition, and
  // compiling per repetition would put 30 compiles inside one window for no reading.
  const builds = languages.includes('gxx')
    ? PROGRAMS.filter((program) => program.kind !== 'page').map((program) => {
        const source = path.join(scratch, `${program.id}.cpp`)
        fs.writeFileSync(source, cppDriver(program), 'utf8')
        return {
          program: program.id,
          argv: [cxx, ...cxxFlags, '-I', path.dirname(path.join(refs, program.cpp)), source, '-o', path.join(scratch, program.id)],
          needs: program.cpp,
          binary: path.join(scratch, program.id)
        }
      })
    : []

  const startedAt = new Date().toISOString()
  const toolchains = dryRun
    ? { unread: 'not read in a dry run: the toolchains are asked of the programs when the window runs' }
    : readToolchains(python, cxx)
  const gxxLabel = dryRun ? null : cxxLabel(cxx, toolchains.gxx && toolchains.gxx.version)
  const meta = {
    csv: 'perf-matrix.csv and perf-startup.csv (the cpython, node and gxx columns)',
    reading: `${wanted === 'all' ? 'cpython, node and gxx' : wanted} for the six cross-language programs`,
    tree: (() => {
      const git = (args) => execFileSync('git', args, { cwd: ROOT, encoding: 'utf8' }).trim()
      const dirty = git(['status', '--porcelain', '-u', 'normal']).split('\n').filter(Boolean).length
      return { sha: git(['rev-parse', 'HEAD']), dirty_files: dirty }
    })(),
    pin_relation: pin ? pinRelation(pin) : { pin: null, why: 'no --pin was named, so no relation is claimed' },
    binary: camel && fs.existsSync(camel)
      ? { path: camel, sha256: sha256Of(camel) }
      : { read: false, why: 'no --camel was named: these readings are the reference programs\' own and claim no Camel build' },
    refs: refsNote,
    // The toolchains belong to this reading and are not the Camel binary: a cross-language column is
    // taken with its interpreters, and `perf-startup`'s `binary.sha256` stays that reading's own.
    cxx: { command: cxx, flags: cxxFlags, column: 'gxx', label: gxxLabel },
    // The paper's table says which compiler measured the C++ column instead of naming the column after
    // a compiler that may not be the one that ran. `gxx` stays the machine key the contract names, so a
    // reader who needs the identity reads it here and a script that matches rows still matches `gxx`.
    column_labels: { gxx: gxxLabel },
    toolchains,
    framing:
      'the timed interval is the algorithm body the entry expression names, measured inside the process by the language\'s own monotonic clock; import, argument parsing and printing are outside it',
    clocks: { cpython: 'time.perf_counter_ns()', node: 'process.hrtime.bigint()', gxx: 'std::chrono::steady_clock, read around the benchmark object\'s body' },
    programs: PROGRAMS.map((program) => program.id),
    reps,
    warmup,
    discard_rule: '1 discarded run per program and language before the timed runs: it is the warm-up (V8\'s for node), not a slow first sample to be kept',
    order: 'round-robin: one repetition of every program and language before the next repetition, so a load change cannot land on one language alone',
    median_rule: 'each program\'s timed nanoseconds are reduced to the median; the column is the median over the programs (perf-matrix) or over programs and repetitions (perf-startup)',
    timeout_ms: timeoutMs,
    timeout_rule: 'a run that does not finish in time is recorded as not measured with its reason and an empty cell: never 0, never a large sentinel, because a sentinel would be averaged',
    unreadable: {
      // Per cell, the reason that cell is empty. The four CLBG cells say one thing and say it the same
      // way, because it is one decision about the collection and not four accidents.
      cells: Object.fromEntries(
        PROGRAMS.filter((program) => program.kind === 'page').flatMap((program) => {
          const cells = [['cpython', program.file]]
          if (program.cpp) cells.push(['gxx', program.cpp])
          return cells.map(([language, named]) => [`${program.id}/${language}`, `${program.unusedReason}（${named}）`])
        })
      ),
      tensor:
        'no PyTorch or NumPy reference implementation of these six algorithms exists in this tree; the baselines under benchmarks/baselines/ are training and inference runners, not these algorithms',
      node: 'the CLBG programs have no published Node implementation (`benchmarks/rq1/crosslang/README.md:34-39`), so the node column covers the AWFY four only',
      references: refsNote.mounted
        ? 'the reference checkout is mounted, so this reason does not apply to this reading'
        : 'not run: waiting for the permission to mount the external reference checkouts, which are read outside this tree and only with the owner\'s approval. Nothing was downloaded, no reference file was read, and these cells stay empty rather than carry a number from another source'
    },
    window: {
      label: windowLabel || null,
      started_at: startedAt,
      ended_at: null,
      load_1m_start: os.loadavg()[0] || 0,
      load_1m_end: null
    },
    machine: {
      host: os.hostname(),
      platform: `${os.platform()} ${os.release()}`,
      logical_cpus: os.cpus().length
    }
  }

  if (dryRun) {
    const lines = []
    const pageSteps = plan.filter((step) => step.kind === 'page').length
    lines.push(
      `crosslang-timing: dry run, ${plan.length} step(s) (${pageSteps} of them a published page, not planned), ${builds.length} build(s), nothing measured, nothing written`
    )
    lines.push(`  refs: ${refsNote.mounted ? refs : `not mounted (${refsNote.why})`}`)
    lines.push(`  reps ${reps}, warmup ${warmup} (discarded), timeout ${timeoutMs} ms, order round-robin`)
    if (meta.pin_relation.pin) {
      lines.push(
        `  pin_relation: ${meta.pin_relation.pin} ahead ${meta.pin_relation.ahead} behind ${meta.pin_relation.behind} markers ${JSON.stringify(meta.pin_relation.markers)}`
      )
    }
    for (const build of builds) lines.push(`  [gxx ${build.program}] compile (outside every timed value): ${build.argv.join(' ')}`)
    for (const step of plan) {
      if (step.kind === 'page') {
        lines.push(`  [${step.language} ${step.program} rep ${step.rep}] not planned: ${step.reason}`)
        continue
      }
      lines.push(`  [${step.language} ${step.program} rep ${step.rep}] run: ${step.argv.join(' ')}`)
    }
    lines.push(`  meta skeleton keys: ${Object.keys(meta).join(', ')}`)
    lines.push(
      `  window: ${windowLabel || '(no label)'} -- started_at, ended_at and load at both ends are recorded in the meta; no step above ran`
    )
    lines.push(`  meta program list: ${meta.programs.join(', ')}`)
    process.stdout.write(`${lines.join('\n')}\n`)
    return
  }

    if (!refsNote.mounted && !argv.includes('--allow-absent-refs')) {
    exit2('no --refs checkout: the reference programs are not in this tree, so there is nothing to run (--allow-absent-refs records every step as not measured instead)')
  }
  fs.mkdirSync(out, { recursive: true })
  const results = []
  const buildResults = new Map()
  for (const build of builds) {
    if (build.needs && !fs.existsSync(path.join(refs, build.needs))) {
      buildResults.set(build.program, { status: 'not measured', reason: `the reference file is not in the checkout: ${build.needs}` })
      continue
    }
    const started = Date.now()
    const built = spawnSync(build.argv[0], build.argv.slice(1), { encoding: 'utf8' })
    const compileMs = Date.now() - started
    buildResults.set(
      build.program,
      built.status === 0
        ? { status: 'built', compile_ms: compileMs }
        : { status: 'not measured', compile_ms: compileMs, reason: `the compile failed: ${(built.stderr || '').split('\n')[0]}` }
    )
  }
  for (const step of plan) {
    if (step.kind === 'page') {
      results.push({ ...step, status: 'not measured', reason: step.reason })
      continue
    }
    const missing = step.needs && !fs.existsSync(path.join(refs, step.needs))
    if (missing) {
      results.push({ ...step, status: 'not measured', reason: `the reference file is not in the checkout: ${step.needs}` })
      continue
    }
    if (step.language === 'gxx') {
      const build = buildResults.get(step.program)
      if (!build || build.status !== 'built') {
        results.push({ ...step, ...(build || { status: 'not measured', reason: 'the program was not built' }) })
        continue
      }
    }
    const run = spawnSync(step.argv[0], step.argv.slice(1), { encoding: 'utf8', timeout: step.timeout_ms })
    // `spawnSync` ends a timed-out child in more than one way across platforms: an `ETIMEDOUT` error, or
    // a null status with the signal that stopped it. Both mean no reading, and neither is 0.
    const timedOut = (run.error && run.error.code === 'ETIMEDOUT') || (run.status === null && Boolean(run.signal))
    if (timedOut) {
      results.push({ ...step, status: 'not measured', reason: `timeout after ${step.timeout_ms} ms` })
      continue
    }
    if (run.status !== 0) {
      results.push({
        ...step,
        status: 'not measured',
        reason: `exit ${run.status}${run.signal ? ` (${run.signal})` : ''}: ${(run.stderr || '').split('\n')[0]}`
      })
      continue
    }
    let reading
    try {
      reading = JSON.parse(run.stdout.trim().split('\n').pop())
    } catch (error) {
      results.push({ ...step, status: 'not measured', reason: `the driver printed no reading: ${error.message}` })
      continue
    }
    results.push({ ...step, status: 'measured', clock: reading.clock, times_ns: reading.times_ns, median_ns: median(reading.times_ns) })
  }

  meta.window.ended_at = new Date().toISOString()
  meta.window.load_1m_end = os.loadavg()[0] || 0

  fs.writeFileSync(
    path.join(out, 'crosslang-timing.json'),
    `${JSON.stringify({ meta, builds: Object.fromEntries(buildResults), steps: results }, null, 2)}\n`,
    'utf8'
  )
  if (metaFile) fs.writeFileSync(metaFile, `${JSON.stringify(meta, null, 2)}\n`, 'utf8')
  const measured = results.filter((step) => step.status === 'measured').length
  process.stdout.write(
    `crosslang-timing: ${measured} of ${results.length} step(s) measured; wrote ${path.join(out, 'crosslang-timing.json')}\n`
  )
}

main()

