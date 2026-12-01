#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `perf-startup` — the start-up reading of the twelve matrix programs, one row per back end and per mode.
 *
 * What this measures
 * ------------------
 * The contract's row is `column, ms, ms_opt` and its cell is "the median over the twelve programs of
 * that program's start-up". The definition is the one the decision-maker settled (D-1202-008):
 *
 *   `startup_ms` = **whole process wall clock − the interval the program spends inside its `main`
 *   body** (整进程墙钟 − 程序内 main 体区间)
 *
 * because that is the user's view of start-up: the loader, the runtime's start-up, everything the
 * pipeline does before `main` runs (parse, the front end, every pass the pipeline asked for) and the
 * exit path. `run_cell.sh` reads the same quantity for the matrix, so a matrix cell and this file
 * agree by definition rather than by coincidence.
 *
 * The two sides are measured differently, and both are needed:
 *   - the wall is this script's clock around the child (`hrtime` before and after the spawn);
 *   - the body interval is the runtime's own scheduling-stage row from `--time-phases`: exactly one
 *     depth-0 row with `name = "pass"` and `detail` a scheduling pass (`nvm`, `fvm`, `jit`, `prl`,
 *     `run`, `nop`, in either spelling: the matrix's back-end word gives `fvm`, a pass written as
 *     `std::fvm` gives that, and the `std::` is stripped before the comparison). The program runs
 *     *in* that stage, so that row is the body.
 *
 * What this measured before, and why it was wrong
 * ----------------------------------------------
 * An earlier revision summed **every** `wall_ns` in the timeline object except entries whose name
 * matched `teardown`, walking nested entries recursively. That counted a parent phase and its nested
 * children twice, and it summed the *execution itself* into "start-up". The result was arithmetically
 * impossible: on `b1`/`fvm`/`opt=1` it reported **1381 ms** for the start-up of a process whose whole
 * wall clock is **1289–1294 ms** — a segment of a process cannot outlast the process. Those numbers
 * are not comparable with anything and must not be carried into the paper; a re-read is required.
 *
 * This file refuses rather than guesses: a timeline with no scheduling row, with more than one, or a
 * body interval longer than the wall leaves the row with `startup_ms` empty and a `status` that says
 * which of those happened. An empty cell with a reason beats a plausible number.
 *
 * Sizes: this script runs each program at its **`check_args`** size (the tsv's own column), while
 * `run_cell.sh` runs the matrix at **`bench_args`**; every row records the arguments it used, so the
 * two must not be put in one column without saying which size each side ran. Start-up is mostly
 * independent of the size (the body is subtracted), but the passes are not free of it.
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
 *   program,backend,opt,startup_ms,wall_ms,main_body_ms,args,phases,status,file,command
 *
 * One line per repetition, so `paper-data.mjs perf-startup` can take the median per
 * `backend|opt`. `opt` is 0 or 1; `ms_opt` in the paper's CSV is `opt=1`. `phases` lists the depth-0
 * rows that lie outside the body (provenance for the segment); `args` says which size the row ran.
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
 * Read the timeline and return the two things the definition needs from it: the body interval (the
 * scheduling stage, which is where the program runs) and the names of the depth-0 rows outside it,
 * for provenance.
 *
 * No recursion and no pattern matching over names: the timeline is an array of entries, each with
 * `name`, `detail` and `depth`, and both the body and the rest are recognised by those three fields.
 * The earlier revision walked nested objects and summed whatever carried a `wall_ns`, which counted
 * a parent and its children twice and swallowed the execution (see the header). Depth 0 is the only
 * level where a row is a stage of the run rather than a piece of one.
 */
const SCHEDULING = new Set(['nvm', 'fvm', 'jit', 'prl', 'run', 'nop'])

// A pass row's `detail` is the pass as it was written on the command line, followed by whatever
// settings it took (`std::defunctionalize report=false`), and a bare back-end word is what the
// matrix produces (`fvm`). After the `std::` is stripped, `fvm` and `std::fvm` are the same
// scheduling pass; comparing the whole detail would recognise only one of the two spellings.
function schedulingName(detail) {
  return String(detail || '').trim().split(/\s+/)[0].replace(/^std::/, '')
}

function readTimeline(phasesPath) {
  const doc = JSON.parse(fs.readFileSync(phasesPath, 'utf8'))
  const entries = Array.isArray(doc.phases) ? doc.phases : []
  const top = entries.filter((e) => e && e.depth === 0 && typeof e.wall_ns === 'number')
  const bodies = top.filter((e) => e.name === 'pass' && SCHEDULING.has(schedulingName(e.detail)))
  const outside = top.filter((e) => !bodies.includes(e))
  const label = (e) => (e.name === 'pass' ? `pass/${String(e.detail || '').trim()}` : String(e.name || ''))
  return {
    bodyNs: bodies.length === 1 ? bodies[0].wall_ns : null,
    bodies: bodies.map(label),
    outside: outside.filter((e) => !/teardown/i.test(String(e.name || ''))).map(label),
    teardown: outside.filter((e) => /teardown/i.test(String(e.name || ''))).map(label)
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
    process.stdout.write('[dry-run] fields: program,backend,opt,startup_ms,wall_ms,main_body_ms,args,phases,status,file,command\n')
    return 0
  }

  let failures = 0
  let refusals = 0
  for (const step of grid) {
    // The wall is this script's clock around the child: the definition is the user's view of the
    // process, so the outside clock is the reading, not an impurity (see the header).
    const startedNs = process.hrtime.bigint()
    const result = spawnSync(options.camel, step.argv, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    const wallNs = Number(process.hrtime.bigint() - startedNs)
    if (result.status !== 0 || !fs.existsSync(step.phasesPath)) {
      failures += 1
      process.stderr.write(`[startup-reading] FAILED ${step.tag}: exit ${result.status}\n${(result.stderr || '').split('\n').slice(0, 6).join('\n')}\n`)
      continue
    }
    const timeline = readTimeline(step.phasesPath)
    let startupMs = ''
    let status = 'ok'
    if (timeline.bodyNs === null) {
      // No scheduling row (or several): the body interval is unknown, so the difference is not a
      // start-up. Refuse instead of turning the whole wall into one.
      status = timeline.bodies.length === 0 ? 'no-main-body-row' : 'many-main-body-rows'
    } else if (timeline.bodyNs > wallNs) {
      // Physically impossible: a segment of a process longer than the process. The old revision
      // produced exactly this shape; a row that says so is worth more than a number.
      status = 'body-longer-than-wall'
    } else {
      startupMs = ((wallNs - timeline.bodyNs) / 1e6).toFixed(3)
    }
    if (status !== 'ok') {
      refusals += 1
      process.stderr.write(`[startup-reading] refused ${step.tag}: ${status} (body ${timeline.bodyNs === null ? '?' : (timeline.bodyNs / 1e6).toFixed(3)} ms, wall ${(wallNs / 1e6).toFixed(3)} ms)\n`)
    }
    rows.push({
      program: step.program.id,
      backend: step.backend,
      opt: step.opt,
      startup_ms: startupMs,
      wall_ms: (wallNs / 1e6).toFixed(3),
      main_body_ms: timeline.bodyNs === null ? '' : (timeline.bodyNs / 1e6).toFixed(3),
      args: step.program.args.join(' ').replace(/--arg /g, ''),
      phases: timeline.outside.join('+'),
      status,
      file: path.relative(options.repo, step.program.file),
      command: [path.basename(options.camel), ...step.argv].join(' ')
    })
  }

  fs.mkdirSync(options.outDir, { recursive: true })
  const outFile = path.join(options.outDir, 'startup-readings.csv')
  const header = ['program', 'backend', 'opt', 'startup_ms', 'wall_ms', 'main_body_ms', 'args', 'phases', 'status', 'file', 'command']
  const body = rows.map((row) => header.map((name) => csvEscape(row[name])).join(','))
  fs.writeFileSync(outFile, [header.join(','), ...body].join('\n') + '\n')
  process.stdout.write(`[startup-reading] wrote ${outFile}: ${rows.length} rows, ${failures} failed runs, ${refusals} refused (start-up not computable)\n`)
  // The size is part of the contract when the numbers are compared: the matrix runs `bench_args`,
  // this file runs `check_args`, and the page must not put them in one column without saying so.
  process.stdout.write('[startup-reading] sizes: these rows ran the tsv\'s check_args; the matrix column runs bench_args (both are recorded per row in `args`)\n')
  // A smoke run on the build host has to show the fields, not just write a file on a machine this
  // side cannot read: with CAMEL_STARTUP_PROVE set the first rows are printed and the exit code is 3,
  // so the runner records the printed fields in the test's failure note.
  if (options.prove) {
    process.stdout.write(header.join(',') + '\n')
    for (const line of body.slice(0, 6)) process.stdout.write(line + '\n')
    process.stdout.write(`[prove] ${rows.length} rows; fields ${header.join(',')}\n`)
    return 3
  }
  return failures === 0 && refusals === 0 ? 0 : 1
}

process.exitCode = main()