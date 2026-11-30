// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// node phase_ms.mjs <tp.json>  ->  "opt_ms sched_ms compile_ms": depth-0 rows of `camel --time-phases`:
// opt = every `pass` row that is neither a scheduling pass nor std::defunctionalize's; sched = the
// scheduling pass (std::nvm|std::fvm); compile = the `compile` row (library load included).
import { readFileSync } from "node:fs";
const d = JSON.parse(readFileSync(process.argv[2], "utf8"));
let opt = 0, sched = 0, comp = 0;
for (const p of d.phases) {
  if (p.depth !== 0) continue;
  if (p.name === "pass") { if (/^std::(nvm|fvm)$/.test(p.detail)) sched += p.wall_ns; else opt += p.wall_ns; }
  else if (p.name === "compile") comp += p.wall_ns;
}
console.log([opt, sched, comp].map((x) => (x / 1e6).toFixed(2)).join(" "));
