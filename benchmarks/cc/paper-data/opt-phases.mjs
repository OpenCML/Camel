#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The optimizer phase table from one command: for every programme and for each side of the rewrite
// comparison, run that side's pass pipeline under `--time-phases` and split the run into load and
// compile, the passes themselves, and teardown.
//
// Two sides, because the table's question is what each side of the rewrite comparison costs:
//
//   cpp   std::opt                                   the C++ pass pipeline
//   lang  opt::inline opt::fold opt::cse opt::algebra opt::dce   the same work written in Camel
//
// `std::nop` is appended to both pipelines: the last pass throws the graph away, so the numbers are
// the phases and nothing else (a scheduling pass would add program execution to the total).
//
// Columns, in this order:
//
//   program,side,run,load_compile_ms,passes_ms,commit_ms,total_ms,n_passes,passes_detail
//
// `load_compile_ms` sums the startup, parse, compile and encode phase rows; `passes_ms` sums the
// depth-0 `pass` rows and `passes_detail` names each of them with its own milliseconds; `commit_ms`
// sums teardown; `total_ms` is the file's own `total_ns`; `n_passes` counts the pass rows.
//
// A run with no phase file, a non-zero exit, or an unreadable file writes `ERR` in every numeric
// column of that row and is reported at the end; the exit code is then 1. A timer that cannot be
// read is an error, not a zero.
//
// `--time-phases` writes wall time; `cpu_ns` is zero on platforms whose clock has no such
// accounting, which is why only `wall_ns` is read here.
//
// Everything is Node's own: no package is installed, imported or required.

import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const COLUMNS = [
  "program",
  "side",
  "run",
  "load_compile_ms",
  "passes_ms",
  "commit_ms",
  "total_ms",
  "n_passes",
  "passes_detail",
];

// Written here and not read from a file: the table's sides are the two implementations being
// compared, and a side that changes member is a different reading.
const SIDES = [
  ["cpp", ["std::opt"]],
  [
    "lang",
    ["opt::inline", "opt::fold", "opt::cse", "opt::algebra", "opt::dce"],
  ],
];

const PROGRAMS = ["p1_fib.cml", "p2_expr.cml", "p3_call.cml"];

const SCRIPT_DIR = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(SCRIPT_DIR, "..", "..", "..");
const DEFAULT_PROGRAMS = path.join(REPO_ROOT, "internal", "reports", "cc-prelim", "optimizer");

const USAGE = `opt-phases — the optimizer phase table (phases.csv) from one command

Usage:
  node benchmarks/cc/paper-data/opt-phases.mjs --install <dir> --out <path> [options]

Options:
  --install <dir>     installation root; it must contain bin/camel.exe (or bin/camel) and is
                      exported as CAMEL_HOME for every run
  --camel <exe>       instead of --install: the camel executable itself; its grandparent directory
                      is taken as the installation root
  --out <path>        where to write the table: a directory (phases.csv lands inside it) or a
                      path ending in .csv
  --repeats <n>       runs per programme per side; default 11 (one warm-up plus ten measured)
  --programs <dir>    directory holding ${PROGRAMS.join(", ")}
                      (default: internal/reports/cc-prelim/optimizer)
  --summary           after writing, print the per-programme, per-side median table
  --help              this text

What it writes:
  <out>/phases.csv    the table, columns in this order:
                      ${COLUMNS.join(",")}
  <out>/meta.json     installation, binary hash, host, repeats, load samples, start and finish

Exit codes:
  0  every run produced a readable phase file
  1  at least one run did not; those rows carry ERR and the table is still written
  2  arguments or the installation are unusable (nothing is written)

The table does not depend on where it is run from: programme paths, the phase file and the output
are all absolute.`;

function fail(message) {
  process.stderr.write(`opt-phases: ${message}\n`);
  process.stderr.write(`Try \`node ${path.relative(process.cwd(), fileURLToPath(import.meta.url))} --help\`.\n`);
  process.exit(2);
}

function parseArguments(argv) {
  const options = {
    install: null,
    camel: null,
    out: null,
    repeats: 11,
    programs: DEFAULT_PROGRAMS,
    summary: false,
    help: false,
  };
  for (let i = 0; i < argv.length; i++) {
    const word = argv[i];
    const value = () => {
      const next = argv[++i];
      if (next === undefined) fail(`${word} needs a value`);
      return next;
    };
    if (word === "--help" || word === "-h") options.help = true;
    else if (word === "--install") options.install = value();
    else if (word === "--camel") options.camel = value();
    else if (word === "--out") options.out = value();
    else if (word === "--programs") options.programs = value();
    else if (word === "--summary") options.summary = true;
    else if (word === "--repeats") {
      const raw = value();
      const repeats = Number(raw);
      if (!Number.isInteger(repeats) || repeats < 1) fail(`--repeats takes a positive integer, not ${raw}`);
      options.repeats = repeats;
    } else fail(`unknown argument ${word}`);
  }
  return options;
}

function resolveInstall(options) {
  let root = options.install;
  if (!root && options.camel) root = path.resolve(options.camel, "..", "..");
  if (!root) fail("one of --install or --camel is required");
  root = path.resolve(root);
  const exe = ["camel.exe", "camel"]
    .map((name) => path.join(root, "bin", name))
    .find((candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isFile());
  if (!exe) fail(`no bin/camel.exe or bin/camel under ${root}`);
  return { root, exe };
}

function resolveOutput(options) {
  if (!options.out) fail("--out is required");
  const target = path.resolve(options.out);
  let directory = target;
  let file = path.join(target, "phases.csv");
  if (/\.csv$/i.test(target)) {
    directory = path.dirname(target);
    file = target;
  }
  fs.mkdirSync(directory, { recursive: true });
  return { directory, file };
}

// PowerShell's [math]::Round(x, 3) and Number#toFixed(3) agree on everything but an exact tie at
// the fourth decimal; a phase split in nanoseconds does not land on one, and the table's cells are
// compared as text, so rounding is written down once and used everywhere.
function round3(value) {
  return Math.round(value * 1000) / 1000;
}

function fmt(value) {
  return String(round3(value));
}

function sleepSync(milliseconds) {
  Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, milliseconds);
}

// The load column the recorded table carries: the whole machine's busy share over a short window,
// sampled the same way at the start and at the end of the sweep. Pure Node: the per-core times are
// read twice and differenced, so no counter service and no platform command is needed.
function cpuPercent(milliseconds = 250) {
  const before = os.cpus();
  sleepSync(milliseconds);
  const after = os.cpus();
  let idle = 0;
  let total = 0;
  const cores = Math.min(before.length, after.length);
  for (let i = 0; i < cores; i++) {
    const a = before[i].times;
    const b = after[i].times;
    const used = ["user", "nice", "sys", "irq"].reduce((sum, key) => sum + (b[key] - a[key]), 0);
    idle += b.idle - a.idle;
    total += used + (b.idle - a.idle);
  }
  return total > 0 ? Math.round((1 - idle / total) * 1000) / 10 : null;
}

function readPhases(filePath) {
  const text = fs.readFileSync(filePath, "utf8");
  return JSON.parse(text);
}

// One run: the pipeline, then `std::nop`, then the phase file. The programme and every path are
// absolute so the working directory is irrelevant.
function runOnce({ exe, environment, program, passes, phaseFile }) {
  const argv = [program, ...passes, "std::nop", `--time-phases=${phaseFile}`];
  if (fs.existsSync(phaseFile)) fs.rmSync(phaseFile, { force: true });
  const result = spawnSync(exe, argv, {
    encoding: "utf8",
    env: environment,
    windowsHide: true,
    timeout: 10 * 60 * 1000,
    maxBuffer: 64 * 1024 * 1024,
  });
  const failed = Boolean(result.error) || result.status !== 0 || !fs.existsSync(phaseFile);
  if (failed) {
    const detail = result.error
      ? String(result.error.message)
      : `exit ${result.status}: ${(result.stderr || "").trim().split(/\r?\n/).slice(-1)[0] || "no stderr"}`;
    return { row: null, reason: detail };
  }
  let document;
  try {
    document = readPhases(phaseFile);
  } catch (error) {
    return { row: null, reason: `unreadable phase file: ${error.message}` };
  } finally {
    fs.rmSync(phaseFile, { force: true });
  }
  let loadNs = 0;
  let passNs = 0;
  let commitNs = 0;
  const detail = [];
  for (const phase of document.phases || []) {
    if (phase.depth !== 0) continue;
    switch (phase.name) {
      case "startup":
      case "parse":
      case "compile":
      case "encode":
        loadNs += phase.wall_ns;
        break;
      case "pass":
        passNs += phase.wall_ns;
        detail.push(`${phase.detail}=${round3(phase.wall_ns / 1e6)}`);
        break;
      case "teardown":
        commitNs += phase.wall_ns;
        break;
      default:
        break;
    }
  }
  return {
    row: {
      load_compile_ms: round3(loadNs / 1e6),
      passes_ms: round3(passNs / 1e6),
      commit_ms: round3(commitNs / 1e6),
      total_ms: round3(Number(document.total_ns) / 1e6),
      n_passes: detail.length,
      passes_detail: detail.join(";"),
    },
    reason: null,
  };
}

function median(values) {
  const sorted = [...values].sort((left, right) => left - right);
  const middle = Math.floor(sorted.length / 2);
  if (sorted.length === 0) return null;
  if (sorted.length % 2 === 1) return sorted[middle];
  return (sorted[middle - 1] + sorted[middle]) / 2;
}

function printSummary(rows) {
  const groups = new Map();
  for (const row of rows) {
    if (row.load_compile_ms === "ERR") continue;
    const key = `${row.program}\u0000${row.side}`;
    if (!groups.has(key)) groups.set(key, []);
    groups.get(key).push(row);
  }
  process.stdout.write(
    "\nprogram        side   load_compile median [min..max]   passes median [min..max]   " +
      "commit  total   n_passes\n",
  );
  for (const [key, group] of groups) {
    const [program, side] = key.split("\u0000");
    const column = (name) => group.map((row) => row[name]);
    const line = (name) => {
      const values = column(name);
      return `${String(round3(median(values))).padStart(9)} [${round3(Math.min(...values))}..${round3(
        Math.max(...values),
      )}]`;
    };
    process.stdout.write(
      `${program.padEnd(14)} ${side.padEnd(6)} ${line("load_compile_ms").padEnd(28)} ` +
        `${line("passes_ms").padEnd(26)} ${String(round3(median(column("commit_ms")))).padStart(6)} ` +
        `${String(round3(median(column("total_ms")))).padStart(8)} ${String(group[0].n_passes).padStart(4)}\n`,
    );
  }
}

function main(argv) {
  const options = parseArguments(argv);
  if (options.help) {
    process.stdout.write(`${USAGE}\n`);
    return 0;
  }
  const { root, exe } = resolveInstall(options);
  const { directory, file } = resolveOutput(options);
  const phaseFile = path.join(os.tmpdir(), `opt-phases-${process.pid}.json`);
  const environment = {
    ...process.env,
    CAMEL_HOME: root,
    PATH: [path.join(root, "bin"), path.join(root, "libs"), process.env.PATH || ""].join(path.delimiter),
  };
  const programsDirectory = path.resolve(options.programs);
  for (const program of PROGRAMS) {
    if (!fs.existsSync(path.join(programsDirectory, program))) {
      fail(`no ${program} under ${programsDirectory}`);
    }
  }

  const buildInfoFile = path.join(root, "build-info.json");
  let buildInfo = {};
  if (fs.existsSync(buildInfoFile)) {
    try {
      buildInfo = JSON.parse(fs.readFileSync(buildInfoFile, "utf8"));
    } catch {
      buildInfo = {};
    }
  }
  const meta = {
    tool: "camel",
    binary_sha256: createHash("sha256").update(fs.readFileSync(exe)).digest("hex"),
    binary: exe,
    install: root,
    install_tag: buildInfo.tag ?? null,
    revision:
      buildInfo.revision ??
      (typeof buildInfo.git === "object" && buildInfo.git ? buildInfo.git.revision ?? null : null),
    config: buildInfo.config ?? null,
    built_at: buildInfo.builtAt ?? null,
    host: os.hostname(),
    platform: `${process.platform}/${process.arch}`,
    logical_cpus: os.cpus().length,
    node: process.version,
    programs: PROGRAMS.map((program) => path.join(programsDirectory, program)),
    side_pipelines: Object.fromEntries(SIDES),
    repeats: options.repeats,
    load_start: cpuPercent(),
    started: new Date().toISOString(),
    finished: null,
    load_end: null,
    discipline: `${options.repeats} runs per programme and side; the table is every run, not a summary (one warm-up, then the rest measured)`,
    note: "the phase split is --time-phases wall_ns; cpu_ns is zero where the clock has no such accounting",
  };

  const rows = [];
  const failures = [];
  for (const program of PROGRAMS) {
    for (const [side, passes] of SIDES) {
      for (let run = 0; run < options.repeats; run++) {
        const outcome = runOnce({
          exe,
          environment,
          program: path.join(programsDirectory, program),
          passes,
          phaseFile,
        });
        if (outcome.row) {
          rows.push({ program, side, run, ...outcome.row });
        } else {
          failures.push({ program, side, run, reason: outcome.reason });
          rows.push({
            program,
            side,
            run,
            load_compile_ms: "ERR",
            passes_ms: "ERR",
            commit_ms: "ERR",
            total_ms: "ERR",
            n_passes: "ERR",
            passes_detail: "ERR",
          });
        }
        process.stdout.write(`[phases] ${program} ${side} ${run + 1}/${options.repeats}\n`);
      }
    }
  }

  const lines = [COLUMNS.join(",")];
  for (const row of rows) {
    lines.push(
      [
        row.program,
        row.side,
        row.run,
        typeof row.load_compile_ms === "number" ? fmt(row.load_compile_ms) : row.load_compile_ms,
        typeof row.passes_ms === "number" ? fmt(row.passes_ms) : row.passes_ms,
        typeof row.commit_ms === "number" ? fmt(row.commit_ms) : row.commit_ms,
        typeof row.total_ms === "number" ? fmt(row.total_ms) : row.total_ms,
        row.n_passes,
        row.passes_detail,
      ].join(","),
    );
  }
  fs.writeFileSync(file, `${lines.join("\n")}\n`, "utf8");

  meta.finished = new Date().toISOString();
  meta.load_end = cpuPercent();
  meta.failed_runs = failures.length;
  fs.writeFileSync(path.join(directory, "meta.json"), `${JSON.stringify(meta, null, 2)}\n`, "utf8");

  process.stdout.write(`\nwrote ${file} (${rows.length} rows)\n`);
  if (options.summary) printSummary(rows);
  if (failures.length > 0) {
    process.stdout.write(`\n${failures.length} run(s) produced no readable phase file:\n`);
    for (const failure of failures.slice(0, 20)) {
      process.stdout.write(`  ${failure.program} ${failure.side} run ${failure.run}: ${failure.reason}\n`);
    }
    if (failures.length > 20) process.stdout.write(`  … and ${failures.length - 20} more\n`);
    return 1;
  }
  return 0;
}

process.exitCode = main(process.argv.slice(2));