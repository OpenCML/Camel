// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reads the JSON of `camel --time-phases=<file>` and prints "frontend_ms passes_ms sched_ms translate_ms".
//   node phases.mjs <file>
// frontend = the depth-0 rows parse, compile, encode; the scheduling pass (std::nvm|fvm|jit|prl)
// is the in-process execution; std::cpp is the translation; every other pass is `passes`.
import { readFileSync } from "node:fs";
const sched = new Set(["std::nvm", "std::fvm", "std::jit", "std::prl", "std::nop"]);
let frontend = 0, passes = 0, exec = 0, translate = 0;
try {
  const doc = JSON.parse(readFileSync(process.argv[2], "utf8"));
  for (const p of doc.phases) {
    if (p.depth !== 0) continue;
    if (p.name === "pass") {
      if (p.detail === "std::cpp") translate += p.wall_ns;
      else if (p.detail === "std::nop" || sched.has(p.detail)) exec += p.wall_ns;
      else passes += p.wall_ns;
    } else if (["parse", "compile", "encode"].includes(p.name)) frontend += p.wall_ns;
  }
} catch { /* an unreadable timeline gives empty columns */ process.stdout.write("NA NA NA NA"); process.exit(0); }
const ms = (ns) => (ns / 1e6).toFixed(1);
process.stdout.write([ms(frontend), ms(passes), ms(exec), ms(translate)].join(" "));
