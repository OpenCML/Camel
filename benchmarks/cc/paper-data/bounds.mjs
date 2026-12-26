#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The perf-bounds instrument: `bound = T1 / T_serial`.
 *
 * It times nothing itself. Each reading is a `time::timed` span the program under test takes
 * inside itself (design principles 3.4: a span is a count, not a moment), which is why this script
 * can run on the build machine at all: the two numbers are read from the program's own stdout and
 * only their ratio is used. Wall time around the child process is never divided by anything.
 *
 * What it runs, per program:
 *
 *   camel -t 1 <variant> --arg name=value ... std::prl
 *
 * The variant is a copy of a case under `benchmarks/parallel/cases/` whose bodies are wrapped in the
 * spans `bounds.json` declares (`benchmarks/cc/paper-data/bounds/<program>-timed.cml`); the case
 * itself is not touched. A program prints one line
 *
 *   BOUNDS program=<name> total_s=<T1> serial_s=<T_serial> segments=<k> check=<value> [extra...]
 *
 * The spans come out in seconds (`time::timed` answers seconds); the instrument records them in
 * nanoseconds (seconds * 1e9, rounded), the unit the spans CSV and the paper's bounds readings use.
 *
 * and `bounds.json` names, for every program, which field is T1 and which fields are the serial
 * segments -- with the reason each segment is serial. A declared field the program does not print
 * is an error here and not an empty cell; a program missing from `bounds.json` is not measured.
 *
 * Output, in `--out` (default `$TMPDIR/camel-perf-bounds`):
 *
 *   perf-bounds.csv        program,bound                       (the contract's two columns)
 *   perf-bounds-spans.csv  program,total_ns,serial_ns,...      (what the ratio was read from)
 *   perf-bounds.meta.json  revision, binary sha256, arguments, and the declarations used
 *
 * The build machine decides right and wrong; the timing readings that go into the paper are taken
 * in the workstation's measuring window, by the same command.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/bounds.mjs [options]
 *
 *     --bin <path>     the camel binary ($CAMEL_HOME/bin/camel, else <root>/out/latest/bin/camel)
 *     --root <dir>     the repository root (the directory this script lives three levels under)
 *     --out <dir>      where the CSV and the meta file go ($TMPDIR/camel-perf-bounds)
 *     --only <names>   a comma list of programs to run (default: every program in bounds.json)
 *     --timeout <ms>   per program (default 900000)
 *     --tier <name>    the layer this run belongs to (default "fast")
 *     --window <text>  the measuring window, recorded in the meta file
 *     --json           print the readings as JSON on stdout as well
 */

import { spawnSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { cpus, hostname, loadavg, platform, release, tmpdir } from 'node:os'
import { dirname, isAbsolute, join, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'

const here = dirname(fileURLToPath(import.meta.url))
const DEFAULT_ROOT = resolve(here, '..', '..', '..');

function usage(message) {
  if (message) process.stderr.write(`bounds: ${message}\n`);
  process.stderr.write('usage: node benchmarks/cc/paper-data/bounds.mjs [--bin p] [--root d] [--out d] [--only a,b] [--timeout ms] [--tier n] [--window t] [--json]\n');
  process.exit(2);
}

function parseArgs(argv) {
  const options = {
    bin: null,
    root: DEFAULT_ROOT,
    out: join(process.env.TMPDIR || tmpdir(), 'camel-perf-bounds'),
    only: null,
    timeout: 900000,
    tier: 'fast',
    window: null,
    json: false,
  };
  for (let i = 0; i < argv.length; i += 1) {
    const arg = argv[i];
    const value = () => {
      i += 1;
      if (i >= argv.length) usage(`${arg} needs a value`);
      return argv[i];
    };
    if (arg === '--bin') options.bin = value();
    else if (arg === '--root') options.root = resolve(value());
    else if (arg === '--out') options.out = resolve(value());
    else if (arg === '--only') options.only = value().split(',').map((v) => v.trim()).filter(Boolean);
    else if (arg === '--timeout') options.timeout = Number(value());
    else if (arg === '--tier') options.tier = value();
    else if (arg === '--window') options.window = value();
    else if (arg === '--json') options.json = true;
    else if (arg === '-h' || arg === '--help') usage();
    else usage(`unknown option ${arg}`);
  }
  if (options.bin === null) {
    const home = process.env.CAMEL_HOME;
    options.bin = home ? join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel') : join(options.root, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel');
  }
  if (!isAbsolute(options.root)) options.root = resolve(options.root);
  return options;
}

// `key=value` words on the BOUNDS line.
function parseBoundsLine(text) {
  const line = text.split(/\r?\n/).filter((l) => l.startsWith('BOUNDS ')).pop();
  if (!line) return null;
  const fields = {};
  for (const [, key, value] of line.matchAll(/([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)/g)) fields[key] = value;
  return fields;
}

function sha256(file) {
  return createHash('sha256').update(readFileSync(file)).digest('hex');
}

// The revision the readings were taken at, and whether the tree under it was clean: the contract
// asks every file to carry this, and a reading of a dirty tree is worth less than a clean one.
function readTree(root) {
  const revision = spawnSync('git', ['-C', root, 'rev-parse', 'HEAD'], { encoding: 'utf8' });
  if (revision.status !== 0) return { tree: null, dirty: null };
  const status = spawnSync('git', ['-C', root, 'status', '--porcelain', '-u', 'normal'], { encoding: 'utf8' });
  const dirty = status.status === 0 ? status.stdout.split('\n').filter(Boolean).length : null;
  return { tree: revision.stdout.trim(), dirty };
}

function main() {
  const options = parseArgs(process.argv.slice(2));
  const metaPath = join(here, 'bounds.json');
  const meta = JSON.parse(readFileSync(metaPath, 'utf8'));
  const programs = options.only ? meta.programs.filter((p) => options.only.includes(p.program)) : meta.programs;
  if (programs.length === 0) usage('--only matched no program in bounds.json');
  if (!existsSync(options.bin)) {
    process.stderr.write(`bounds: no binary at ${options.bin}\n`);
    process.exit(2);
  }
  const tree = readTree(options.root);
  options.tree = tree.tree;
  options.dirty = tree.dirty;

  mkdirSync(options.out, { recursive: true });
  const rows = [];
  let failed = 0;
  for (const program of programs) {
    const variant = join(options.root, program.variant);
    if (!existsSync(variant)) {
      process.stderr.write(`bounds: ${program.program}: variant missing at ${variant}\n`);
      failed += 1;
      continue;
    }
    const args = ['-t', '1', variant];
    for (const [name, value] of Object.entries(program.args || {})) args.push('--arg', `${name}=${value}`);
    args.push('std::prl');

    const started = Date.now();
    const run = spawnSync(options.bin, args, { encoding: 'utf8', timeout: options.timeout, maxBuffer: 64 * 1024 * 1024 });
    const fields = run.stdout ? parseBoundsLine(run.stdout) : null;
    const declared = [program.t1_field, ...program.serial_fields];
    const missing = declared.filter((name) => !fields || !(name in fields));

    if (run.error || run.status !== 0 || !fields || missing.length > 0) {
      process.stderr.write(`bounds: ${program.program}: FAILED\n`);
      if (run.error) process.stderr.write(`  ${run.error.message}\n`);
      if (run.status !== 0) process.stderr.write(`  exit ${run.status}\n`);
      if (!fields) process.stderr.write(`  no BOUNDS line in stdout\n`);
      if (missing.length > 0) process.stderr.write(`  declared field(s) not printed: ${missing.join(', ')}\n`);
      if (run.stdout) process.stderr.write(`  stdout tail: ${run.stdout.split(/\r?\n/).slice(-4).join(' | ')}\n`);
      if (run.stderr) process.stderr.write(`  stderr tail: ${run.stderr.split(/\r?\n/).slice(-4).join(' | ')}\n`);
      failed += 1;
      continue;
    }

    // The variants print the spans in seconds; the readings and the spans CSV keep nanoseconds.
    const t1 = Math.round(Number(fields[program.t1_field]) * 1e9);
    const serial = Math.round(program.serial_fields.reduce((sum, name) => sum + Number(fields[name]), 0) * 1e9);
    if (!Number.isFinite(t1) || t1 <= 0 || !Number.isFinite(serial) || serial <= 0) {
      process.stderr.write(`bounds: ${program.program}: FAILED -- T1=${t1} ns serial=${serial} ns\n`);
      failed += 1;
      continue;
    }
    // The serial spans are taken inside the total span of the same run, so their sum is a part of
    // it: a serial total larger than the whole means the two were read from different runs (or
    // from different regions), and the ratio would then claim a program can be sped up below its
    // serial part -- `bound = T1 / T_serial` under 1 is that arithmetic, not a reading.
    if (serial > t1) {
      process.stderr.write(
        `bounds: ${program.program}: FAILED -- T_serial ${serial} ns exceeds T1 ${t1} ns: the serial spans must be measured inside the total span of the same run\n`
      );
      failed += 1;
      continue;
    }
    const row = {
      program: program.program,
      total_ns: t1,
      serial_ns: serial,
      bound: t1 / serial,
      segments: Number(fields.segments),
      check: fields.check,
      extra: Object.fromEntries(Object.entries(fields).filter(([k]) => !['program', 'segments', 'check', program.t1_field, ...program.serial_fields].includes(k)).map(([k, v]) => [k.replace(/_s$/, '_ns'), Math.round(Number(v) * 1e9)])),
      elapsed_ms: Date.now() - started,
    };
    rows.push(row);
    process.stdout.write(`${program.program.padEnd(18)} T1=${String(row.total_ns).padStart(12)} ns  T_serial=${String(row.serial_ns).padStart(12)} ns  bound=${row.bound.toFixed(3)}\n`);
  }

  const csvHead = 'program,bound\n';
  const spansHead = 'program,total_ns,serial_ns,bound,segments,check\n';
  writeFileSync(join(options.out, 'perf-bounds.csv'), csvHead + rows.map((r) => `${r.program},${r.bound.toFixed(6)}`).join('\n') + (rows.length ? '\n' : ''));
  writeFileSync(join(options.out, 'perf-bounds-spans.csv'), spansHead + rows.map((r) => `${r.program},${r.total_ns},${r.serial_ns},${r.bound.toFixed(6)},${r.segments},${r.check}`).join('\n') + (rows.length ? '\n' : ''));
  // The four pieces the contract asks to travel with every file, plus the fifth (the pass behind the
  // reading) and the declarations the ratio was read with. `check-headers.mjs` checks this shape.
  writeFileSync(join(options.out, 'perf-bounds.meta.json'), JSON.stringify({
    csv: 'perf-bounds.csv',
    columns: ['program', 'bound'],
    rows: rows.length,
    placeholders: null,
    paper: 'the upper bound line of figure perf-dynamics',
    tree: options.tree ? { sha: options.tree, dirty_files: options.dirty } : { read: false, why: 'git could not read the tree' },
    binary: { path: options.bin, sha256: sha256(options.bin) },
    columns_from: 'benchmarks/cc/paper-data/columns.json',
    backend_and_tier: { backends: ['std::prl'], tier: options.tier },
    machine_and_window: {
      host: hostname(),
      platform: `${platform()} ${release()}`,
      logical_cpus: cpus().length,
      load_1m: loadavg()[0] || 0,
      window: options.window,
    },
    timing: 'program-internal only: T1 and T_serial are time::timed spans the program takes inside itself; this script starts no clock and divides no wall time',
    containment: 'the serial span is measured inside the total span, in the same run: T_serial <= T1 holds by construction, and a program whose whole work is serial has both spans over the same region, so its ratio is 1 plus the outer span\'s own overhead',
    implementation: {
      'std::prl': 'the parallel scheduler of this tree (src/stdlib/std/prl), the pass the run names; the spans themselves are time::timed, an operator of this tree',
    },
    definition: meta.definition,
    declarations: programs.map((p) => ({ program: p.program, case: p.case, variant: p.variant, args: p.args || {}, t1_field: p.t1_field, serial_fields: p.serial_fields, serial_segments: p.serial_segments, bound_note: p.bound_note })),
    readings: rows,
    method: "camel -t 1 <variant> --arg name=value ... std::prl, one run per program; the BOUNDS line's fields are read and only their ratio is used",
    note: 'Spans are measured inside each program by time::timed. On the build host these are correctness readings; the paper timing readings come from the workstation measuring window.',
    generated_at: new Date().toISOString(),
  }, null, 2) + '\n');

  if (options.json) process.stdout.write(JSON.stringify({ out: options.out, rows }, null, 2) + '\n');
  process.stdout.write(`wrote ${join(options.out, 'perf-bounds.csv')} (${rows.length} programs, ${failed} failed)\n`);
  process.exit(failed === 0 ? 0 : 1);
}

main();