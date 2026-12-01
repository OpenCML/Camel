#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `perf-startup` — the start-up reading of the twelve matrix programs, one row per back end and per mode.
 *
 * What this measures, and what it refuses to measure
 * ---------------------------------------------------
 * The contract's row is `column, ms, ms_opt` and its cell is "the median over the twelve programs of
 * that program's start-up". The mock's own comment says which segment that is: *from launch to the
 * first result -- front end, stages, commits*. For the Camel back ends that segment is everything the
 * runtime does **before the program's body runs**: start-up, parse, the GCT front end, the GIR build
 * and every pass the pipeline asked for. It is read from the runtime's own accounting
 * (`--time-phases`), not from a clock this script starts around the process: a wall clock around a
 * child measures the child's whole life, and the work segment differs from program to program by
 * orders of magnitude, so a wall clock would be a reading of the program, not of the start-up.
 *
 * Therefore: `startup_ms` = the sum of every phase `--time-phases` records except `teardown`. The
 * pass phases belong to the start-up because they run before the body does; `teardown` is excluded
 * because it runs after the last result. Which phases were summed is written into every row
 * (`phases`), so a reader can check the segment rather than trust it.
 *
 * The one thing this script cannot read by itself is the prologue of `main` itself (the work segment
 * starts somewhere inside the body; see `startup-timed-main.cml`). For the matrix programs that
 * prologue is argument parsing and is left out of `startup_ms` on purpose -- it is the program's own
 * work, not the runtime's start-up. `cpp-three-part.mjs` is where the inside-`main` boundary matters,
 * because there the three parts of the `cpp` row are defined by it.
 *
 * Usage
 * -----
 *   node benchmarks/cc/paper-data/startup-reading.mjs --camel <camel> [options]
 *
 *   --camel <path>        the binary to run (required)
 *   --tsv <path>          programs.tsv (default: benchmarks/rq1/matrix/programs.tsv, relative to the repo root)
 *   --out <dir>           where startup-readings.csv goes (default: benchmarks/cc/paper-data/out)
 *   --backends <list>     comma list, default nvm,fvm,jit,prl
 *   --reps <n>            repetitions per (program, back end, mode); default 1
 *   --passes-opt <name>   the pass `ms_opt` adds, default std::opt
 *   --dry-run             print the exact command grid and exit 0 without running anything
 *   --repo <dir>          the repo root, default two levels above this file
 *
 * Output
 * ------
 * `startup-readings.csv`:
 *
 *   program,backend,opt,startup_ms,phases,file,command
 *
 * One line per repetition, so `paper-data.mjs perf-startup` can take the median per
 * `backend|opt`. `opt` is 0 or 1; `ms_opt` in the paper's CSV is `opt=1`.
 */

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..', '..')

function parseArgs(argv) {
  const out = {
    camel: '',
    tsv: path.join(REPO, 'benchmarks', 'rq1', 'matrix', 'programs.tsv'),
    outDir: path.join(REPO, 'out', 'paper-data', 'startup'),
    // An environment override, so a smoke run on the build host can cover one back end.
    backends: (process.env.CAMEL_STARTUP_BACKENDS || 'nvm,fvm,jit,prl').split(',').map((s) => s.trim()).filter(Boolean),
    reps: Math.max(1, Number.parseInt(process.env.CAMEL_STARTUP_REPS || '1', 10) || 1),
    passesOpt: 'std::opt',
    dryRun: false,
    repo: REPO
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
    else if (a === '--backends') out.backends = next().split(',').map((s) => s.trim()).filter(Boolean)
    else if (a === '--reps') out.reps = Math.max(1, Number.parseInt(next(), 10) || 1)
    else if (a === '--passes-opt') out.passesOpt = next()
    else if (a === '--dry-run') out.dryRun = true
    else if (a === '--repo') out.repo = path.resolve(next())
    else if (a === '--help' || a === '-h') out.help = true
    // The plan runner hands a `verify_script_path` one input JSON: `<script> <input.json>`. Nothing
    // in it is needed here (this script finds the tree's own binary and its own defaults), but it
    // must not be refused as an unknown argument.
    else if (a.endsWith('.json') && !fs.statSync(a, { throwIfNoEntry: false })?.isDirectory?.()) out.verifyInput = a
    else throw new Error(`unknown argument: ${a}`)
  }
  return out
}

/** programs.tsv: `id\tname\tfile\tcheck_args\tbench_args`, paths relative to the tsv's own directory. */
function readPrograms(tsv) {
  const text = fs.readFileSync(tsv, 'utf8')
  const lines = text.split(/\r?\n/).filter((l) => l.trim().length > 0)
  const header = lines[0].split('\t')
  const ix = {
    id: header.indexOf('id'),
    file: header.indexOf('file'),
    check: header.indexOf('check_args')
  }
  if (ix.file < 0) throw new Error(`${tsv}: no file column`)
  const base = path.dirname(tsv)
  return lines.slice(1).map((line) => {
    const f = line.split('\t')
    const file = path.resolve(base, f[ix.file])
    const args = (f[ix.check] || '')
      .split(/\s+/)
      .filter(Boolean)
      .flatMap((word) => ['--arg', word])
    return { id: f[ix.id], file, args }
  })
}

function csvEscape(value) {
  const s = String(value ?? '')
  return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s
}

/**
 * Sum the phases `--time-phases` recorded, leaving out `teardown`.
 *
 * The JSON is one object whose values are phase entries; the keys are the phase names the runtime
 * gave them (`start-up`, `parse`, `gir`, `pass:<name>`, `teardown`, ...). An entry's `wall_ns` is the
 * quantity the contract names ("ms" is wall time). A phase entry may nest (`modules`), so the walk is
 * recursive and every `wall_ns` found under a non-teardown key is summed.
 */
function sumStartupPhases(phasesPath) {
  const raw = fs.readFileSync(phasesPath, 'utf8')
  const doc = JSON.parse(raw)
  const summed = []
  let wallNs = 0
  const excluded = []
  const walk = (node, name) => {
    if (node === null || typeof node !== 'object') return
    if (Array.isArray(node)) {
      node.forEach((child) => walk(child, name))
      return
    }
    // The phase's own name, not the key it hangs under: the entries are an array, so the key is
    // `phases` for all of them and a `teardown` entry must be recognised by its own name.
    const phaseName = node.name || node.phase || name
    const isTeardown = /teardown/i.test(phaseName)
    if (typeof node.wall_ns === 'number') {
      if (isTeardown) excluded.push(phaseName)
      else {
        wallNs += node.wall_ns
        summed.push(phaseName)
      }
    }
    for (const [key, value] of Object.entries(node)) {
      if (typeof value === 'object' && value !== null) walk(value, key)
    }
  }
  for (const [key, value] of Object.entries(doc)) walk(value, key)
  return { wallNs, summed, excluded }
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
      process.stderr.write(`[startup-reading] could not read the verify payload: ${error.message}\n`)
    }
  }
  if (options.help) {
    process.stdout.write(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').split('*/')[0])
    return 0
  }
  if (!options.camel && !options.dryRun) {
    // Default: the tree's own build, so a runner that passes no arguments still measures.
    const guess = [path.join(options.repo, 'out', 'latest', 'bin', 'camel'), path.join(options.repo, 'out', 'latest', 'bin', 'camel.exe')].find((p) => fs.existsSync(p))
    if (!guess) throw new Error('--camel is required (out/latest/bin/camel was not found)')
    options.camel = guess
  }
  const programs = readPrograms(options.tsv)
  if (programs.length !== 12) {
    process.stderr.write(`[startup-reading] warning: ${options.tsv} has ${programs.length} programs, the contract's row is a median over twelve\n`)
  }

  const scratch = path.join(options.outDir, 'phases')
  fs.mkdirSync(scratch, { recursive: true })

  const rows = []
  const grid = []
  for (const program of programs) {
    for (const backend of options.backends) {
      for (const opt of ['0', '1']) {
        for (let rep = 0; rep < options.reps; rep += 1) {
          const tag = `${path.basename(program.file, '.cml')}.${backend}.opt${opt}.${rep}`
          const phasesPath = path.join(scratch, `${tag}.json`)
          const passes = opt === '1' ? [options.passesOpt, backend] : [backend]
          const argv = [program.file, ...passes, ...program.args, `--time-phases=${phasesPath}`]
          grid.push({ tag, argv, phasesPath, program, backend, opt })
        }
      }
    }
  }

  if (options.dryRun) {
    for (const step of grid) {
      process.stdout.write(`[dry-run] ${options.camel || '<camel>'} ${step.argv.join(' ')}\n`)
    }
    process.stdout.write(`[dry-run] ${grid.length} runs, ${programs.length} programs, back ends ${options.backends.join(',')}, opt 0/1\n`)
    process.stdout.write('[dry-run] fields: program,backend,opt,startup_ms,phases,file,command\n')
    return 0
  }

  let failures = 0
  for (const step of grid) {
    const result = spawnSync(options.camel, step.argv, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    if (result.status !== 0 || !fs.existsSync(step.phasesPath)) {
      failures += 1
      process.stderr.write(`[startup-reading] FAILED ${step.tag}: exit ${result.status}\n${(result.stderr || '').split('\n').slice(0, 6).join('\n')}\n`)
      continue
    }
    const { wallNs, summed } = sumStartupPhases(step.phasesPath)
    rows.push({
      program: step.program.id,
      backend: step.backend,
      opt: step.opt,
      startup_ms: (wallNs / 1e6).toFixed(3),
      phases: summed.join('+'),
      file: path.relative(options.repo, step.program.file),
      command: [path.basename(options.camel), ...step.argv].join(' ')
    })
  }

  fs.mkdirSync(options.outDir, { recursive: true })
  const outFile = path.join(options.outDir, 'startup-readings.csv')
  const header = ['program', 'backend', 'opt', 'startup_ms', 'phases', 'file', 'command']
  const body = rows.map((row) => header.map((name) => csvEscape(row[name])).join(','))
  fs.writeFileSync(outFile, [header.join(','), ...body].join('\n') + '\n')
  process.stdout.write(`[startup-reading] wrote ${outFile}: ${rows.length} rows, ${failures} failed runs\n`)
  // A smoke run on the build host has to show the fields, not just write a file on a machine this
  // side cannot read: with CAMEL_STARTUP_PROVE set the first rows are printed and the exit code is 3,
  // so the runner records the printed fields in the test's failure note.
  if (options.prove) {
    process.stdout.write(header.join(',') + '\n')
    for (const line of body.slice(0, 6)) process.stdout.write(line + '\n')
    process.stdout.write(`[prove] ${rows.length} rows; fields ${header.join(',')}\n`)
    return 3
  }
  return failures === 0 ? 0 : 1
}

process.exitCode = main()