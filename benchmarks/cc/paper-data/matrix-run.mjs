#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The formal matrix of the first question, run as repetitions with a bootstrap interval.
//
// One cell is one program on one back end with or without `std::opt`, at the bench size that
// `benchmarks/rq1/matrix/programs.tsv` gives it. A cell is run `--reps` times; the first
// repetition is dropped (it pays for the loader and the first allocation), and the rest are
// summarised by their median with a percentile bootstrap interval.
//
// The cell itself is not re-implemented here: this script calls `run_cell.sh`, which knows how
// each back end is timed, and reads the CSV line it prints. What this script adds is the
// repetition, the drop-first rule, the interval and the per-repetition table.
//
//   node benchmarks/cc/paper-data/matrix-run.mjs --ids a1,b1,c2 --reps 10 \
//        --out <dir>
//
// Options (all optional except --out):
//   --ids a1,b1,c2 or all      programs from programs.tsv               (default: all)
//   --backends nvm,fvm,jit,prl,cpp                                       (default: nvm,fvm,jit,prl,cpp)
//   --opt 0,1                  without / with `std::opt`                  (default: 0,1)
//   --size check|bench         the column of programs.tsv to take args from (default: bench)
//   --reps N                   runs per cell, the first is dropped        (default: 10)
//   --keep-first               do not drop the first run (the meta must then say so)
//   --bootstrap N              resamples per interval                     (default: 10000)
//   --seed N                   seed of the resampling                      (default: 1204)
//   --metrics exec,startup,wall  which columns get a median and an interval
//   --out DIR                  where matrix.csv and matrix-runs.csv go     (required)
//   --jobs N                   cells run in parallel                      (default: 1)
//   --timeout S                per-run CELL_TIMEOUT handed to run_cell.sh  (default: 600)
//   --help                     this text
//   --selftest                 check the drop-first rule and the interval arithmetic, then exit
//
// Environment: CAMEL_HOME must point at the installation whose `bin/camel` is measured; the
// other variables run_cell.sh reads (CAMEL, CXX, CPP_INCLUDES, CPP_LIBS) pass straight through.

import { spawnSync } from 'node:child_process';
import { mkdirSync, writeFileSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const repo = resolve(here, '..', '..', '..');
const matrixDir = join(repo, 'benchmarks', 'rq1', 'matrix');

function help() {
  const text = readFileSync(fileURLToPath(import.meta.url), 'utf8');
  const body = text.split('\n').filter((l) => l.startsWith('//')).map((l) => l.replace(/^\/\/ ?/, ''));
  console.log(body.join('\n'));
}

function parseArgs(argv) {
  const a = {
    ids: 'all', backends: 'nvm,fvm,jit,prl,cpp', opt: '0,1', size: 'bench', reps: 10,
    keepFirst: false, bootstrap: 10000, seed: 1204, metrics: 'exec,startup,wall',
    out: '', jobs: 1, timeout: 600, help: false, selftest: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const k = argv[i];
    const v = () => argv[++i];
    if (k === '--help' || k === '-h') a.help = true;
    else if (k === '--selftest') a.selftest = true;
    else if (k === '--keep-first') a.keepFirst = true;
    else if (k === '--ids') a.ids = v();
    else if (k === '--backends') a.backends = v();
    else if (k === '--opt') a.opt = v();
    else if (k === '--size') a.size = v();
    else if (k === '--reps') a.reps = Number(v());
    else if (k === '--bootstrap') a.bootstrap = Number(v());
    else if (k === '--seed') a.seed = Number(v());
    else if (k === '--metrics') a.metrics = v();
    else if (k === '--out') a.out = v();
    else if (k === '--jobs') a.jobs = Number(v());
    else if (k === '--timeout') a.timeout = Number(v());
    else throw new Error(`unknown option ${k} (try --help)`);
  }
  return a;
}

// --- the numbers -----------------------------------------------------------

// mulberry32: a small seeded generator, so an interval can be reproduced from its seed alone.
function rng(seed) {
  let s = seed >>> 0;
  return () => {
    s = (s + 0x6D2B79F5) >>> 0;
    let t = s;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function median(xs) {
  const s = [...xs].sort((p, q) => p - q);
  const n = s.length;
  if (n === 0) return NaN;
  return n % 2 ? s[(n - 1) / 2] : (s[n / 2 - 1] + s[n / 2]) / 2;
}

// percentile bootstrap of the median: resample the used runs with replacement, take the median
// of each resample, and cut the interval at lo/hi percentiles of those medians.
function bootstrapMedian(xs, resamples, seed, lo = 2.5, hi = 97.5) {
  if (xs.length === 0) return { median: NaN, lo: NaN, hi: NaN };
  const rand = rng(seed);
  const n = xs.length;
  const meds = new Array(resamples);
  for (let r = 0; r < resamples; r++) {
    const sample = new Array(n);
    for (let i = 0; i < n; i++) sample[i] = xs[Math.floor(rand() * n)];
    meds[r] = median(sample);
  }
  meds.sort((p, q) => p - q);
  const at = (p) => meds[Math.min(meds.length - 1, Math.max(0, Math.round((p / 100) * (meds.length - 1))))];
  return { median: median(xs), lo: at(lo), hi: at(hi) };
}

function selftest() {
  let ok = true;
  const say = (name, pass, detail) => {
    if (!pass) ok = false;
    console.log(`${pass ? 'ok  ' : 'FAIL'} ${name}${detail ? ' -- ' + detail : ''}`);
  };
  // drop-first: the first repetition is not part of the summary
  const used = [9, 1, 2, 3, 4].slice(1);
  say('drop-first drops exactly the first run', used.length === 4 && used[0] === 1, JSON.stringify(used));
  // median of an odd and an even count
  say('median odd', median([3, 1, 2]) === 2, String(median([3, 1, 2])));
  say('median even', median([4, 1, 3, 2]) === 2.5, String(median([4, 1, 3, 2])));
  // the interval brackets the median and is reproducible from its seed
  const xs = [10, 11, 12, 13, 14, 15, 16, 17, 18, 19];
  const a = bootstrapMedian(xs, 2000, 1204);
  const b = bootstrapMedian(xs, 2000, 1204);
  say('interval contains the median', a.lo <= a.median && a.median <= a.hi, JSON.stringify(a));
  say('same seed, same interval', a.lo === b.lo && a.hi === b.hi, `${a.lo}-${a.hi}`);
  // the seed is what makes an interval reproducible: the same seed replays the same draws, and a
  // different seed draws a different sequence (the interval ends may coincide on a coarse sample,
  // so the sequence itself is what is checked here)
  const seq = (seed) => { const r = rng(seed); return [0, 0, 0, 0, 0].map(() => r()); };
  say('same seed replays the draws', JSON.stringify(seq(1204)) === JSON.stringify(seq(1204)));
  say('another seed draws differently', JSON.stringify(seq(1205)) !== JSON.stringify(seq(1204)));
  // a constant sample has a degenerate interval
  const d = bootstrapMedian([5, 5, 5, 5], 500, 7);
  say('constant sample', d.lo === 5 && d.hi === 5 && d.median === 5, JSON.stringify(d));
  console.log(ok ? 'selftest: ok' : 'selftest: FAILED');
  process.exitCode = ok ? 0 : 1;
}

// --- the cells -------------------------------------------------------------

function programs() {
  const text = readFileSync(join(matrixDir, 'programs.tsv'), 'utf8').replace(/\r\n/g, '\n');
  const lines = text.split('\n').filter((l) => l.trim() !== '');
  const head = lines.shift().split('\t');
  return lines.map((l) => {
    const f = l.split('\t');
    const row = {};
    head.forEach((h, i) => (row[h.trim()] = (f[i] ?? '').trim()));
    return row;
  });
}

// run_cell.sh prints one CSV line whose last field (detail) may itself contain commas.
function splitCellLine(line) {
  const f = line.split(',');
  const head = f.slice(0, 12);
  const detail = f.slice(12).join(',');
  return { head, detail };
}

function runCell(id, be, opt, size, timeout) {
  const r = spawnSync('bash', [join(matrixDir, 'run_cell.sh'), id, be, String(opt), size], {
    encoding: 'utf8', timeout: (timeout + 120) * 1000, env: { ...process.env, CELL_TIMEOUT: String(timeout) },
  });
  const out = (r.stdout || '').trim().split('\n').filter((l) => l.includes(','));
  if (out.length === 0) {
    return { status: 'no-output', detail: (r.stderr || '').trim().slice(0, 300), cols: {} };
  }
  const { head, detail } = splitCellLine(out[out.length - 1]);
  const [, , , , status, exec, fe, passes, startup, wall, translate, compile] = head;
  const num = (x) => (x === 'NA' || x === '' || x === undefined ? null : Number(x));
  return {
    status,
    detail: detail || '',
    cols: { exec_ms: num(exec), frontend_ms: num(fe), passes_ms: num(passes), startup_ms: num(startup), wall_ms: num(wall), translate_ms: num(translate), compile_ms: num(compile) },
  };
}

function load1m() {
  try {
    return Number(readFileSync('/proc/loadavg', 'utf8').split(' ')[0]);
  } catch {
    return null;
  }
}

function pick(rows, ids) {
  if (ids === 'all') return rows.map((r) => r.id);
  return ids.split(',').map((s) => s.trim()).filter(Boolean);
}

async function main() {
  const a = parseArgs(process.argv.slice(2));
  if (a.help) return help();
  if (a.selftest) return selftest();
  if (!a.out) {
    console.error('--out is required (try --help)');
    process.exitCode = 2;
    return;
  }
  const rows = programs();
  const known = new Set(rows.map((r) => r.id));
  const ids = pick(rows, a.ids);
  for (const id of ids) if (!known.has(id)) throw new Error(`no row ${id} in programs.tsv`);

  const backends = a.backends.split(',').map((s) => s.trim()).filter(Boolean);
  const opts = a.opt.split(',').map((s) => Number(s.trim()));
  const metrics = a.metrics.split(',').map((s) => s.trim()).filter(Boolean);
  const cells = [];
  for (const id of ids) for (const be of backends) for (const opt of opts) cells.push({ id, be, opt });

  const out = resolve(a.out);
  mkdirSync(out, { recursive: true });
  const startedAt = new Date().toISOString();
  const runs = [];
  const loadBefore = [];
  const summaries = [];

  let next = 0;
  const worker = async () => {
    while (true) {
      const i = next++;
      if (i >= cells.length) return;
      const { id, be, opt } = cells[i];
      const perCell = [];
      for (let rep = 1; rep <= a.reps; rep++) {
        const load = load1m();
        loadBefore.push(load);
        const r = runCell(id, be, opt, a.size, a.timeout);
        const row = { id, backend: be, opt, size: a.size, rep, load_1m: load, status: r.status, detail: r.detail, ...r.cols };
        perCell.push(row);
        runs.push(row);
        process.stderr.write(`${id}/${be}/opt${opt} rep ${rep}/${a.reps}: ${r.status}` +
          (r.cols.exec_ms === null ? '' : ` exec ${r.cols.exec_ms} ms`) + '\n');
        if (r.status !== 'same') break; // a refused or timed-out cell has nothing to repeat
        // write the per-run table as we go, so a long matrix can be inspected while it runs
        writeFileSync(join(out, 'matrix-runs.csv'), runsCsv(runs));
      }
      const sameRuns = perCell.filter((r) => r.status === 'same');
      const used = a.keepFirst ? sameRuns : sameRuns.slice(1);
      const cellRow = { id, backend: be, opt, size: a.size, status: perCell[0]?.status ?? 'no-output', reps: perCell.length, used: used.length, detail: perCell[0]?.detail ?? '' };
      for (const m of metrics) {
        const xs = used.map((r) => r[`${m}_ms`]).filter((x) => x !== null && Number.isFinite(x));
        const b = bootstrapMedian(xs, a.bootstrap, a.seed);
        cellRow[`median_${m}_ms`] = round3(b.median);
        cellRow[`lo_${m}_ms`] = round3(b.lo);
        cellRow[`hi_${m}_ms`] = round3(b.hi);
      }
      summaries.push(cellRow);
      writeFileSync(join(out, 'matrix.csv'), summaryCsv(summaries, metrics));
      process.stderr.write(`  -> ${id}/${be}/opt${opt} done (${cellRow.status}, ${cellRow.used}/${cellRow.reps} used)\n`);
    }
  };
  await Promise.all(Array.from({ length: Math.max(1, a.jobs) }, worker));

  writeFileSync(join(out, 'matrix.csv'), summaryCsv(summaries, metrics));
  writeFileSync(join(out, 'matrix-runs.csv'), runsCsv(runs));
  const invocation = {
    command: ['node', 'benchmarks/cc/paper-data/matrix-run.mjs', ...process.argv.slice(2)],
    programs: ids, backends, opt: opts, size: a.size, reps: a.reps,
    first_run: a.keepFirst ? 'kept' : 'dropped',
    interval: { method: 'percentile bootstrap of the median', resamples: a.bootstrap, seed: a.seed, percentiles: [2.5, 97.5] },
    metrics,
    driver: 'benchmarks/rq1/matrix/run_cell.sh (one CSV line per run)',
    startedAt,
    finishedAt: new Date().toISOString(),
    node: process.version,
    camel_home: process.env.CAMEL_HOME ?? null,
    load_1m_per_rep: loadBefore,
    load_1m_sampled: { first: loadBefore[0] ?? null, last: loadBefore[loadBefore.length - 1] ?? null, n: loadBefore.length },
  };
  writeFileSync(join(out, 'matrix-run.json'), JSON.stringify(invocation, null, 2) + '\n');
  const bad = summaries.filter((s) => s.status !== 'same');
  console.error(`wrote ${summaries.length} cells to ${join(out, 'matrix.csv')}; ${bad.length} not 'same'`);
}

function round3(x) {
  return Number.isFinite(x) ? Math.round(x * 1000) / 1000 : '';
}

const runCols = ['id', 'backend', 'opt', 'size', 'rep', 'load_1m', 'status', 'exec_ms', 'frontend_ms', 'passes_ms', 'startup_ms', 'wall_ms', 'translate_ms', 'compile_ms', 'detail'];
function runsCsv(rs) {
  const esc = (v) => {
    const s = v === null || v === undefined ? '' : String(v);
    return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
  };
  return [runCols.join(','), ...rs.map((r) => runCols.map((c) => esc(r[c])).join(','))].join('\n') + '\n';
}

function summaryCsv(ss, metrics) {
  const cols = ['id', 'backend', 'opt', 'size', 'status', 'reps', 'used', 'detail'];
  for (const m of metrics) cols.push(`median_${m}_ms`, `lo_${m}_ms`, `hi_${m}_ms`);
  const esc = (v) => {
    const s = v === null || v === undefined ? '' : String(v);
    return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
  };
  return [cols.join(','), ...ss.map((r) => cols.map((c) => esc(r[c])).join(','))].join('\n') + '\n';
}

main().catch((e) => {
  console.error(e && e.stack ? e.stack : String(e));
  process.exitCode = 1;
});