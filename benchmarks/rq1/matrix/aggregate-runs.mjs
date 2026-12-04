// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Aggregates the per-repetition rows a cell driver prints into one row per cell: drop the
// repetitions a caller names, then take the median and a percentile bootstrap interval of it.
//
//   node benchmarks/rq1/matrix/aggregate-runs.mjs --runs <file.csv> --out <dir>
//        [--bootstrap 10000] [--seed 1204] [--drop-first 1] [--metrics exec_ms,startup_ms,wall_ms]
//
// The input is the CSV the Windows cell driver writes, one row per repetition:
//   id,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
// plus whatever the caller appended after `detail` (this pass appends `rep,cpu_pct,started`). The
// `rep` column is what the drop rule reads, so a caller that does not append it gets an error rather
// than a silently shuffled first repetition.
//
// The interval is the same one `benchmarks/cc/paper-data/matrix-run.mjs` takes: percentile bootstrap
// of the median, the same mulberry32 generator over the same seed, the same 2.5/97.5 cuts. The two
// files that compute it are kept apart because the drivers are apart -- this one reads rows a driver
// already printed, that one runs the cells -- but the arithmetic is the same code, copied, and the
// selftest below checks it on a constant sample and on a replay of the same seed.
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { mkdirSync } from "node:fs";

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

function parseArgs(argv) {
  const o = { runs: "", out: "", bootstrap: 10000, seed: 1204, dropFirst: 1, metrics: "exec_ms,startup_ms,wall_ms" };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    const next = () => argv[++i];
    if (a === "--runs") o.runs = next();
    else if (a === "--out") o.out = next();
    else if (a === "--bootstrap") o.bootstrap = Number(next());
    else if (a === "--seed") o.seed = Number(next());
    else if (a === "--drop-first") o.dropFirst = Number(next());
    else if (a === "--metrics") o.metrics = next();
    else if (a === "--help") { console.log(USAGE); process.exit(0); }
    else if (a === "--selftest") { selftest(); process.exit(0); }
    else throw new Error(`unknown option ${a}`);
  }
  if (!o.runs || !o.out) throw new Error("--runs and --out are required");
  return o;
}

const USAGE = `aggregate-runs.mjs --runs <file.csv> --out <dir> [--bootstrap N] [--seed N] [--drop-first N] [--metrics a,b,c]`;

// A CSV reader that keeps quoted fields: `detail` carries commas that a driver replaced with `;`,
// but a caller-appended column may not, so splitting on the first N columns is not safe either.
function splitCsv(line) {
  const out = [];
  let cur = "";
  let quoted = false;
  for (let i = 0; i < line.length; i++) {
    const ch = line[i];
    if (quoted) {
      if (ch === '"' && line[i + 1] === '"') { cur += '"'; i++; }
      else if (ch === '"') quoted = false;
      else cur += ch;
    } else if (ch === '"') quoted = true;
    else if (ch === ",") { out.push(cur); cur = ""; }
    else cur += ch;
  }
  out.push(cur);
  return out;
}

function selftest() {
  const one = bootstrapMedian([5, 5, 5, 5, 5], 2000, 1204);
  if (!(one.median === 5 && one.lo === 5 && one.hi === 5)) throw new Error("a constant sample must give a degenerate interval");
  const a = bootstrapMedian([1, 2, 3, 4, 5, 6, 7], 2000, 1204);
  const b = bootstrapMedian([1, 2, 3, 4, 5, 6, 7], 2000, 1204);
  if (a.lo !== b.lo || a.hi !== b.hi) throw new Error("the same seed must replay the same interval");
  // A different seed is checked on the draws themselves: with seven integer samples the percentile
  // ends land on the same two values for many seeds, so comparing ends would pass by accident.
  const draws = (seed) => { const r = rng(seed); return Array.from({ length: 5 }, () => r()); };
  if (JSON.stringify(draws(1204)) !== JSON.stringify(draws(1204))) throw new Error("the generator must replay its draws");
  if (JSON.stringify(draws(1204)) === JSON.stringify(draws(7))) throw new Error("another seed must draw differently");
  if (!(a.lo <= a.median && a.median <= a.hi)) throw new Error("the interval must bracket the median");
  console.log("selftest: ok");
}

function main() {
  const opt = parseArgs(process.argv.slice(2));
  const lines = readFileSync(opt.runs, "utf8").split("\n").filter((l) => l.trim());
  const head = splitCsv(lines[0]);
  const rows = lines.slice(1).map((l) => {
    const c = splitCsv(l);
    const row = {};
    head.forEach((h, i) => (row[h] = c[i] ?? ""));
    return row;
  });
  if (!head.includes("rep")) throw new Error("the input has no `rep` column, so the drop-first rule cannot be applied");
  const metrics = opt.metrics.split(",");
  const cells = new Map();
  // A cell that was re-run after an interruption leaves two rows with the same repetition number in
  // one file; the later row is the one that counts, and the earlier one is dropped here rather than
  // inflating `reps`. The file order is the run order, so the later occurrence wins.
  const byCell = new Map();
  for (const r of rows) {
    const key = `${r.id}|${r.backend}|${r.opt}|${r.size}`;
    if (!byCell.has(key)) byCell.set(key, new Map());
    byCell.get(key).set(r.rep, r);
  }
  for (const [key, reps] of byCell) cells.set(key, [...reps.values()]);
  const outRows = [];
  const runsOut = [];
  for (const [key, list] of cells) {
    const [id, backend, optName, size] = key.split("|");
    list.sort((p, q) => Number(p.rep) - Number(q.rep));
    const used = list.filter((r) => Number(r.rep) > opt.dropFirst);
    const status = list.map((r) => r.status).filter((s) => s !== "same")[0] ?? "same";
    for (const r of list) runsOut.push(r);
    const rec = { id, backend, opt: optName, size, status, reps: list.length, used: used.length };
    for (const m of metrics) {
      const xs = used.map((r) => Number(r[m])).filter((x) => Number.isFinite(x));
      if (xs.length === 0) { rec[`${m}_med`] = "NA"; rec[`${m}_lo`] = "NA"; rec[`${m}_hi`] = "NA"; continue; }
      const b = bootstrapMedian(xs, opt.bootstrap, opt.seed);
      rec[`${m}_med`] = b.median.toFixed(1);
      rec[`${m}_lo`] = b.lo.toFixed(1);
      rec[`${m}_hi`] = b.hi.toFixed(1);
    }
    outRows.push(rec);
  }
  mkdirSync(opt.out, { recursive: true });
  const cols = ["id", "backend", "opt", "size", "status", "reps", "used"];
  for (const m of metrics) cols.push(`${m}_med`, `${m}_lo`, `${m}_hi`);
  const csv = [cols.join(",")];
  for (const r of outRows) csv.push(cols.map((c) => r[c]).join(","));
  writeFileSync(join(opt.out, "matrix.csv"), csv.join("\n") + "\n");
  writeFileSync(join(opt.out, "matrix-runs.csv"), [head.join(",")].concat(runsOut.map((r) => head.map((h) => r[h]).join(","))).join("\n") + "\n");
  writeFileSync(join(opt.out, "aggregate.json"), JSON.stringify({
    invocation: process.argv.slice(2).join(" "),
    runs: opt.runs,
    cells: outRows.length,
    bootstrap: opt.bootstrap,
    seed: opt.seed,
    drop_first: opt.dropFirst,
    metrics,
    interval: "percentile bootstrap of the median, mulberry32 over the seed, 2.5/97.5",
    node: process.version,
  }, null, 2) + "\n");
  console.log(`aggregated ${outRows.length} cells from ${rows.length} run rows`);
}

if (process.argv.includes("--selftest")) { selftest(); } else { main(); }