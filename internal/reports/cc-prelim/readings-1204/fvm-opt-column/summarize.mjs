// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Summarise the two columns: median and min-max of the time::timed execution segment per cell,
// and the markdown table the reading page carries.
//
//   node summarize.mjs <out-dir>
//
// A cell whose runs did not all produce a reading is printed with the statuses it did get; a run
// that was refused or empty is never read as zero.
import { readFileSync, writeFileSync, existsSync } from "node:fs";
import { join } from "node:path";

const dir = process.argv[2];
if (!dir) {
  console.error("usage: node summarize.mjs <out-dir>");
  process.exit(2);
}
const parseCsv = (text) => {
  const lines = text.replace(/\r/g, "").trim().split("\n");
  const head = lines[0].split(",");
  return lines.slice(1).map((l) => {
    // the fields never contain a comma except the diagnostic text, which this file does not carry
    const cells = l.split(",");
    return Object.fromEntries(head.map((h, i) => [h, cells[i] ?? ""]));
  });
};
const rawPath = join(dir, "fvm-opt-column.raw.csv");
if (!existsSync(rawPath)) {
  console.error(`missing ${rawPath}`);
  process.exit(2);
}
const raw = parseCsv(readFileSync(rawPath, "utf8"));

const median = (xs) => {
  const s = [...xs].sort((a, b) => a - b);
  const n = s.length;
  if (!n) return null;
  return n % 2 ? s[(n - 1) / 2] : (s[n / 2 - 1] + s[n / 2]) / 2;
};
const min = (xs) => xs.reduce((a, b) => (a < b ? a : b), Infinity);
const max = (xs) => xs.reduce((a, b) => (a > b ? a : b), -Infinity);

const ids = [...new Set(raw.map((r) => r.program))];
const out = ["program,name,column,reps,runs_with_reading,status,exec_median_ms,exec_min_ms,exec_max_ms,load1_min,load1_max"];
const md = [
  "| row | program | `std::fvm` median (min-max) ms | `std::opt std::fvm` median (min-max) ms | ratio opt/plain | status |",
  "|---|---|---|---|---|---|",
];

for (const id of ids) {
  const per = {};
  for (const col of ["plain", "opt"]) {
    const runs = raw.filter((r) => r.program === id && r.column === col);
    const nums = runs.filter((r) => r.exec_ms !== "NA" && r.exec_ms !== "").map((r) => Number(r.exec_ms));
    const l1 = runs.map((r) => r.load1).filter((v) => v && v !== "NA").map(Number);
    const statuses = [...new Set(runs.map((r) => r.status))].join("/");
    per[col] = { runs, nums, l1, statuses };
    out.push(
      [
        id,
        runs[0]?.name ?? "",
        col,
        runs.length,
        nums.length,
        statuses,
        nums.length ? median(nums).toFixed(3) : "NA",
        nums.length ? min(nums).toFixed(3) : "NA",
        nums.length ? max(nums).toFixed(3) : "NA",
        l1.length ? min(l1).toFixed(2) : "NA",
        l1.length ? max(l1).toFixed(2) : "NA",
      ].join(",")
    );
  }
  const f = (c) => (per[c].nums.length ? `${median(per[c].nums).toFixed(2)} (${min(per[c].nums).toFixed(2)}-${max(per[c].nums).toFixed(2)})` : "NA");
  const ratio = per.plain.nums.length && per.opt.nums.length ? (median(per.opt.nums) / median(per.plain.nums)).toFixed(3) : "NA";
  const st = [...new Set([per.plain.statuses, per.opt.statuses])].join("/");
  md.push(`| ${id} | ${per.plain.runs[0]?.name ?? per.opt.runs[0]?.name ?? ""} | ${f("plain")} | ${f("opt")} | ${ratio} | ${st} |`);
}

writeFileSync(join(dir, "fvm-opt-column.csv"), out.join("\n") + "\n");
writeFileSync(join(dir, "fvm-opt-column.md"), md.join("\n") + "\n");
console.log(`wrote ${join(dir, "fvm-opt-column.csv")} and ${join(dir, "fvm-opt-column.md")}`);