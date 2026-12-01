#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `perf-startup`'s `cpp` row — the three parts that add up to it.
 *
 * The mock file's comment says "cpp includes g++", and the old page's `4.2 / 4.4 / 4.7 / 6.1 ms`
 * was read as "the C++ column's start-up". It is not: those numbers are the fourth part below, the
 * programme's own `main` body left out. The C++ row answers a different question from the Camel rows
 * -- it asks how long it takes to *get to the point where the C++ programme starts working* when the
 * toolchain is `camel -> C++ -> g++ -> executable` -- so its cell is a sum, and this script writes
 * the three addends beside the sum rather than one number nobody can check.
 *
 * The three parts, and who measured each
 * --------------------------------------
 *  1. `translate_ms`  -- the `std::cpp` translation process: read from that process's own phase
 *     accounting (`--time-phases`), summed over every phase but `teardown`. It is a reading the
 *     runtime took inside itself, not a clock this script started.
 *  2. `compile_ms`    -- `g++` compiling the generated source. **External process**: no clock inside
 *     `g++` records anything for us, so this is the wall time of a child process, and every row says
 *     so in `part2_instrument`. It is the only part measured this way, and it is labelled because a
 *     wall clock around a child is exactly the quantity the directory's README refuses to pass off as
 *     an in-process reading.
 *  3. `outside_main_ms` -- the generated executable's time **outside its own `main` body**: process
 *     wall time minus the interval from entering `main` to exiting it. The interval is taken by a
 *     copy of the generated source instrumented with `std::chrono::steady_clock` (`CAMEL_MAIN_BODY_NS`
 *     on stderr); the copy lives in `--work`, the generated source in the tree is not edited. What is
 *     left is the loader, the static initialisers and the exit path -- the executable's start-up.
 *
 * `sum_ms = translate_ms + compile_ms + outside_main_ms`, and it is written as its own column so that
 * whoever fills the paper's cell copies one number and can still see its three parts. The sum is
 * **not** comparable with a Camel row: those are two different subjects (a process that runs a
 * program versus a toolchain that produces one), and adding or subtracting them is refused by the
 * contract.
 *
 * Usage
 * -----
 *   node benchmarks/cc/paper-data/cpp-three-part.mjs --camel <camel> [options]
 *
 *   --camel <path>    the binary that translates (required)
 *   --tsv <path>      programs.tsv (default benchmarks/rq1/matrix/programs.tsv)
 *   --out <dir>       where cpp-three-part.csv goes (default benchmarks/cc/paper-data/out)
 *   --work <dir>      scratch for the generated .cpp, the instrumented copy and the executables
 *   --cxx <name>      the compiler, default: $CXX, else g++ if it answers, else clang++
 *   --mode <m>        `plain`, `opt` or `both` (default both: the paper's `cpp` and `cpp_opt`)
 *   --repo <dir>      the repo root, default three levels above this file
 *   --dry-run         print the commands each program would get, then exit 0
 *
 * Output columns
 * --------------
 *   program,opt,translate_ms,compile_ms,outside_main_ms,sum_ms,translate_phases,part2_instrument,note
 */

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..', '..')

// Where the C++ headers a generated program includes live. Same list as test/tools/cppexec/run.py,
// which has to find them rather than assume them because the tree was laid out again once already.
const CPP_INCLUDE_ROOTS = [
  path.join('src', 'stdlib', 'std', 'cpp', 'include'),
  path.join('src', 'kernel', 'include'),
  path.join('lib', 'std', 'cpp', 'include'),
  path.join('kernel', 'include'),
  'include'
]

function parseArgs(argv) {
  const out = {
    camel: '',
    tsv: path.join(REPO, 'benchmarks', 'rq1', 'matrix', 'programs.tsv'),
    outDir: path.join(REPO, 'out', 'paper-data', 'startup'),
    work: path.join(REPO, 'out', 'paper-data', 'startup', 'cpp-work'),
    cxx: process.env.CXX || '',
    mode: process.env.CAMEL_CPP_MODE || 'both',
    repo: REPO,
    dryRun: false
  }
  for (let i = 0; i < argv.length; i += 1) {
    const a = argv[i]
    const next = () => {
      i += 1
      if (i >= argv.length) throw new Error(`missing value for ${a}`)
      return argv[i]
    }
    if (a === '--camel') out.camel = next()
    else if (a === '--tsv') out.tsv = next()
    else if (a === '--out') out.outDir = next()
    else if (a === '--work') out.work = next()
    else if (a === '--cxx') out.cxx = next()
    else if (a === '--mode') out.mode = next()
    else if (a === '--repo') out.repo = path.resolve(next())
    else if (a === '--dry-run') out.dryRun = true
    else if (a === '--help' || a === '-h') out.help = true
    // The plan runner hands a `verify_script_path` one input JSON: `<script> <input.json>`.
    else if (a.endsWith('.json') && !fs.statSync(a, { throwIfNoEntry: false })?.isDirectory?.()) out.verifyInput = a
    else throw new Error(`unknown argument: ${a}`)
  }
  return out
}

function readPrograms(tsv) {
  const lines = fs.readFileSync(tsv, 'utf8').split(/\r?\n/).filter((l) => l.trim().length > 0)
  const header = lines[0].split('\t')
  const ixFile = header.indexOf('file')
  const ixId = header.indexOf('id')
  const ixCheck = header.indexOf('check_args')
  if (ixFile < 0) throw new Error(`${tsv}: no file column`)
  const base = path.dirname(tsv)
  return lines.slice(1).map((line) => {
    const f = line.split('\t')
    const args = (f[ixCheck] || '').split(/\s+/).filter(Boolean).flatMap((w) => ['--arg', w])
    return { id: f[ixId], file: path.resolve(base, f[ixFile]), args }
  })
}

function includeDirs(repo) {
  const found = CPP_INCLUDE_ROOTS.map((rel) => path.join(repo, rel)).filter((dir) => fs.existsSync(dir))
  return found.length > 0 ? found : [path.join(repo, CPP_INCLUDE_ROOTS[0])]
}

function whichCompiler(preferred, repo) {
  const candidates = [preferred, process.env.CXX, 'g++', 'clang++'].filter(Boolean)
  for (const name of candidates) {
    const probe = spawnSync(name, ['--version'], { stdio: 'ignore' })
    if (probe.status === 0) return name
  }
  throw new Error(`no C++ compiler answered among ${candidates.join(', ')}`)
}

function ms(ns) {
  return (ns / 1e6).toFixed(3)
}

/** The tree's own link line for a generated program, asked once: `run.py --link-line` prints
 * `link: <compiler> ... PROGRAM.cpp ... PROGRAM`, where the two placeholders name the source and the
 * target. Compiling a generated program with a hand-written flag list is how the first build-host
 * attempt failed (missing headers and the runtime library). */
let LINK_LINE_CACHE
function linkLine(options) {
  if (LINK_LINE_CACHE !== undefined) return LINK_LINE_CACHE
  const runPy = path.join(options.repo, 'test', 'tools', 'cppexec', 'run.py')
  if (!fs.existsSync(runPy)) return (LINK_LINE_CACHE = null)
  const python = spawnSync('python3', [runPy, '--link-line'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  const line = (python.stdout || '').split(/\r?\n/).find((text) => text.startsWith('link: '))
  LINK_LINE_CACHE = line ? line.slice('link: '.length).trim().split(/\s+/) : null
  return LINK_LINE_CACHE
}

/** Sum every phase `--time-phases` recorded except `teardown` (see startup-reading.mjs). */
function sumTranslatePhases(phasesPath) {
  const doc = JSON.parse(fs.readFileSync(phasesPath, 'utf8'))
  const summed = []
  let wallNs = 0
  const walk = (node, name) => {
    if (node === null || typeof node !== 'object') return
    if (Array.isArray(node)) {
      node.forEach((child) => walk(child, name))
      return
    }
    if (typeof node.wall_ns === 'number') {
      // The phase's own name, not the key it hangs under: the entries live in an array, so the key
      // is `phases` for every one of them.
      const phaseName = node.name || node.phase || name
      if (/teardown/i.test(phaseName)) return
      wallNs += node.wall_ns
      summed.push(phaseName)
    }
    for (const [key, value] of Object.entries(node)) {
      if (value !== null && typeof value === 'object') walk(value, key)
    }
  }
  for (const [key, value] of Object.entries(doc)) walk(value, key)
  return { wallNs, summed }
}

/**
 * Instrument a **copy** of the generated source so the executable reports the interval it spends
 * inside `main`. Two insertions: a chronological marker set as the first statement of `main`, and a
 * static object whose destructor prints the elapsed nanoseconds. The destructor runs at exit, after
 * `main` returns, so the interval is `main` entry to end of `main` body; whatever the process spends
 * before the marker and after that destructor is part three.
 */
function instrumentMain(cppSource, destPath) {
  let text = fs.readFileSync(cppSource, 'utf8')
  if (!/#include <chrono>/.test(text)) text = '#include <chrono>\n#include <cstdio>\n' + text
  const prologue = [
    'namespace { std::chrono::steady_clock::time_point camel_main_entry; }',
    'struct CamelMainBodyReporter {',
    '    ~CamelMainBodyReporter() {',
    '        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(',
    '            std::chrono::steady_clock::now() - camel_main_entry).count();',
    '        std::fprintf(stderr, "CAMEL_MAIN_BODY_NS=%lld\\n", static_cast<long long>(ns));',
    '    }',
    '} camel_main_body_reporter;',
    ''
  ].join('\n')
  // After the last `#include`, not at line 1: the generated source includes `<chrono>` already, so
  // prepending the helper above the includes is what the build host refused (`error: use of undeclared
  // identifier 'std'` at 1:13).
  const sourceLines = text.split(/\r?\n/)
  let afterIncludes = 0
  for (let i = 0; i < 80 && i < sourceLines.length; i += 1) {
    if (/^#include\b/.test(sourceLines[i])) afterIncludes = i + 1
  }
  sourceLines.splice(afterIncludes, 0, prologue)
  text = sourceLines.join('\n')
  const mainMatch = text.match(/int\s+main\s*\([^)]*\)\s*\{/)
  if (!mainMatch) throw new Error('generated source has no `int main(` to instrument')
  const at = mainMatch.index + mainMatch[0].length
  text = text.slice(0, at) + '\n    camel_main_entry = std::chrono::steady_clock::now();' + text.slice(at)
  fs.writeFileSync(destPath, text)
  return destPath
}

function runOne(program, opt, options, compiler, includes) {
  const tag = `${program.id}.${opt}`
  const cppSource = path.join(options.work, `${tag}.cpp`)
  const instrumented = path.join(options.work, `${tag}.instrumented.cpp`)
  const exe = path.join(options.work, `${tag}.exe`)
  const phases = path.join(options.work, `${tag}.translate.json`)
  // `std::cpp` prints the source and hands the graph on, so `std::nop` follows it: without it the
  // default `std::run` executes the program too and its output lands in the captured source (the first
  // build-host attempt compiled `6765` as if it were C++).
  const passes = opt === 'opt' ? ['std::opt', 'std::cpp', 'std::nop'] : ['std::cpp', 'std::nop']

  // (1) translate: the runtime's own phase accounting. `std::cpp` *prints* the program as standalone
  // C++ source, so the source is this process's standard output -- `-o` would name the program's
  // result and be refused (`EntryResultNotWritten`), which is what the build host said first.
  const translateArgv = [program.file, ...passes, ...program.args, `--time-phases=${phases}`]
  if (options.dryRun) {
    process.stdout.write(`[dry-run] ${options.camel} ${translateArgv.join(' ')} > ${cppSource}\n`)
    process.stdout.write(`[dry-run] ${compiler} -std=c++17 -O2 ${cppSource} -o ${exe} ${includes.map((i) => `-I${i}`).join(' ')}\n`)
    process.stdout.write(`[dry-run] ${exe} ${program.args.join(' ')}   (instrumented copy: ${instrumented})\n`)
    return null
  }
  const translate = spawnSync(options.camel, translateArgv, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  if (translate.status !== 0 || !fs.existsSync(phases) || !translate.stdout || translate.stdout.trim().length === 0) {
    return { tag, note: `translate failed (exit ${translate.status}); ${(translate.stderr || '').trim().split('\n')[0] || 'no stderr'}` }
  }
  // The captured stdout is the source, but this runtime prints the source and the program it
  // translated still runs afterwards (the trailing output is the program's own). The source is kept
  // up to its last closing brace at column zero; what follows is output, not code.
  const lines = translate.stdout.split(/\r?\n/)
  let lastBrace = -1
  for (let i = 0; i < lines.length; i += 1) if (lines[i] === '}') lastBrace = i
  const sourceText = lastBrace >= 0 ? lines.slice(0, lastBrace + 1).join('\n') + '\n' : translate.stdout
  fs.writeFileSync(cppSource, sourceText)
  const { wallNs: translateNs, summed } = sumTranslatePhases(phases)

  // (2) compile: external process, wall clock, labelled as such. The command is the tree's own link
  // line (`test/tools/cppexec/run.py --link-line`), because a generated program needs the headers, the
  // runtime library and the standard library the install ships -- guessing that line is how the first
  // attempt failed (`In file included from a1.plain.cpp:7`).
  const treeLine = linkLine(options)
  const compileFor = (source, target) => {
    if (treeLine) {
      return treeLine.map((word) => (word === 'PROGRAM.cpp' ? source : word === 'PROGRAM' ? target : word))
    }
    return [compiler, '-std=c++20', '-O2', '-ffp-contract=off', '-w', ...includes.map((dir) => `-I${dir}`), source, '-o', target]
  }
  const t0 = process.hrtime.bigint()
  const compile = spawnSync(compileFor(cppSource, exe)[0], compileFor(cppSource, exe).slice(1), { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  const compileNs = Number(process.hrtime.bigint() - t0)
  if (compile.status !== 0 || !fs.existsSync(exe)) {
    return { tag, note: `compile failed (exit ${compile.status}); ${(compile.stderr || '').trim().split('\n').slice(0, 2).join(' ') || 'no stderr'}` }
  }

  // (3) outside `main`: process wall time minus the instrumented `main` interval.
  instrumentMain(cppSource, instrumented)
  const instrumentedExe = path.join(options.work, `${tag}.instrumented.exe`)
  const build2Argv = compileFor(instrumented, instrumentedExe)
  const build2 = spawnSync(build2Argv[0], build2Argv.slice(1), {
    encoding: 'utf8',
    stdio: ['ignore', 'pipe', 'pipe']
  })
  if (build2.status !== 0) {
    return { tag, note: `instrumented build failed (exit ${build2.status}); ${(build2.stderr || '').trim().split('\n')[0] || 'no stderr'}` }
  }
  // No arguments: the translation was given `--arg`, so the parameters are constants in the emitted
  // source and the executable's entry takes none (`main` takes no parameters).
  const runArgv = []
  const w0 = process.hrtime.bigint()
  const run = spawnSync(instrumentedExe, runArgv, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  const wallNs = Number(process.hrtime.bigint() - w0)
  if (run.status !== 0) {
    return { tag, note: `executable failed (exit ${run.status}); ${(run.stderr || '').trim().split('\n').slice(0, 1).join('') || 'no stderr'}` }
  }
  const marker = /CAMEL_MAIN_BODY_NS=(\d+)/.exec(run.stderr || '')
  if (!marker) return { tag, note: 'the instrumented executable printed no CAMEL_MAIN_BODY_NS' }
  const mainBodyNs = Number(marker[1])
  const outsideNs = Math.max(0, wallNs - mainBodyNs)
  return {
    program: program.id,
    opt,
    translate_ms: ms(translateNs),
    compile_ms: ms(compileNs),
    outside_main_ms: ms(outsideNs),
    sum_ms: ms(translateNs + compileNs + outsideNs),
    translate_phases: summed.join('+'),
    part2_instrument: 'external process wall clock (g++ has no in-process clock for us)',
    note: `main body ${ms(mainBodyNs)} ms (not part of the start-up)`
  }
}

function main() {
  const options = parseArgs(process.argv.slice(2))
  // The plan runner's payload carries the test name; a test whose name says `prove` is a smoke run
  // that must show the fields it read (see the exit code 3 at the end of this file).
  if (options.verifyInput) {
    try {
      const payload = JSON.parse(fs.readFileSync(options.verifyInput, 'utf8'))
      options.prove = /prove/i.test(String(payload.test_name || ''))
      if (payload.repo_root) options.repo = payload.repo_root
    } catch (error) {
      process.stderr.write(`[cpp-three-part] could not read the verify payload: ${error.message}\n`)
    }
  }
  if (options.help) {
    process.stdout.write(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').split('*/')[0])
    return 0
  }
  if (!options.camel && !options.dryRun) {
    const guess = [path.join(options.repo, 'out', 'latest', 'bin', 'camel'), path.join(options.repo, 'out', 'latest', 'bin', 'camel.exe')].find((p) => fs.existsSync(p))
    if (!guess) throw new Error('--camel is required (out/latest/bin/camel was not found)')
    options.camel = guess
  }
  const programs = readPrograms(options.tsv)
  const includes = includeDirs(options.repo)
  const compiler = options.dryRun ? options.cxx || 'g++' : whichCompiler(options.cxx, options.repo)
  const modes = options.mode === 'both' ? ['plain', 'opt'] : [options.mode]
  fs.mkdirSync(options.work, { recursive: true })
  fs.mkdirSync(options.outDir, { recursive: true })

  const rows = []
  for (const program of programs) {
    for (const mode of modes) rows.push(runOne(program, mode, options, compiler, includes))
  }
  if (options.dryRun) {
    process.stdout.write(`[dry-run] ${programs.length} programs x ${modes.join('/')} = ${programs.length * modes.length} cpp rows\n`)
    process.stdout.write('[dry-run] fields: program,opt,translate_ms,compile_ms,outside_main_ms,sum_ms,translate_phases,part2_instrument,note\n')
    return 0
  }

  const header = ['program', 'opt', 'translate_ms', 'compile_ms', 'outside_main_ms', 'sum_ms', 'translate_phases', 'part2_instrument', 'note']
  const lines = [header.join(',')]
  let failures = 0
  for (const row of rows) {
    if (!row) continue
    if (row.note && !row.sum_ms) failures += 1
    lines.push(header.map((name) => {
      const value = String(row[name] ?? '')
      return /[",\n]/.test(value) ? `"${value.replace(/"/g, '""')}"` : value
    }).join(','))
  }
  const outFile = path.join(options.outDir, 'cpp-three-part.csv')
  fs.writeFileSync(outFile, lines.join('\n') + '\n')
  process.stdout.write(`[cpp-three-part] wrote ${outFile}: ${rows.filter(Boolean).length} rows, ${failures} unreadable\n`)
  // Same as startup-reading.mjs: a build-host smoke run shows the fields instead of only writing them.
  if (options.prove) {
    for (const line of lines.slice(0, 7)) process.stdout.write(line + '\n')
    process.stdout.write(`[prove] ${rows.filter(Boolean).length} rows; fields ${header.join(',')}\n`)
    return 3
  }
  return failures === 0 ? 0 : 1
}

process.exitCode = main()