// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import { readFileSync } from "node:fs";
const rows = readFileSync(process.argv[2], "utf8").trim().split("\n").map(l => l.split(" "));
const med = a => { a = a.map(Number).sort((x,y)=>x-y); return a[Math.floor(a.length/2)]; };
const mn = a => Math.min(...a.map(Number));
for (const b of ["fvm","nvm"]) for (const v of ["plain","indirect","whole","hotstages"]) {
  const r = rows.filter(x => x[0]===b && x[1]===v);
  console.log(b, v, "opt med/min", med(r.map(x=>x[4])), mn(r.map(x=>x[4])), "sched med/min", med(r.map(x=>x[5])), mn(r.map(x=>x[5])), "compile med/min", med(r.map(x=>x[6])), mn(r.map(x=>x[6])));
}
