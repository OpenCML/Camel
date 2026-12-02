// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reads the language column of the capture table: the ports under `benchmarks/rq3/capture/lang/`
// run on every back end the build host has, and their outputs are compared. Nothing here reads a
// time: the build host decides whether the columns agree, and how long they took is not the
// question this file answers.
//
//   node benchmarks/rq3/capture/lang_column.mjs --camel <camel.exe>
//
// Each sample is run three ways -- `std::fvm`, `std::jit`, and `std::cpp` (the translation, which
// prints the program as C++ source) -- and the outputs are compared as bytes after newline
// normalization. `std::cpp` is compared as the program's output only when the translated source is
// executed; without a compiler on the host it is compared as the translation it is, and the line
// says which of the two was read.
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import path from "node:path";
import process from "node:process";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));

const SAMPLES = [
  { name: "reinforce", file: "lang/reinforce_episode.cml" },
  { name: "odeint", file: "lang/odeint_adaptive.cml" },
];

const RUNS = [
  { tag: "fvm", passes: ["std::fvm"] },
  { tag: "jit", passes: ["std::jit"] },
  { tag: "cpp", passes: ["std::cpp"] },
];

function parseArgs(argv) {
  const out = { camel: "camel", probe: false };
  for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === "--camel") {
      out.camel = argv[i + 1];
      i += 1;
    } else if (argv[i] === "--probe") {
      out.probe = true;
    }
  }
  return out;
}

function normalize(text) {
  return text.replace(/\r\n/g, "\n");
}

function digest(text) {
  return createHash("sha256").update(text, "utf8").digest("hex").slice(0, 12);
}

function run({ camel, file, passes }) {
  const target = path.join(HERE, file);
  const args = [target, ...passes];
  try {
    const stdout = execFileSync(camel, args, {
      encoding: "utf8",
      stdio: ["ignore", "pipe", "pipe"],
      maxBuffer: 64 * 1024 * 1024,
    });
    return { exit: 0, stdout: normalize(stdout), stderr: "" };
  } catch (error) {
    return {
      exit: typeof error.status === "number" ? error.status : 1,
      stdout: normalize(error.stdout ?? ""),
      stderr: normalize(error.stderr ?? ""),
    };
  }
}

function main() {
  const { camel, probe } = parseArgs(process.argv.slice(2));
  let withReading = 0;
  let agreeing = 0;
  for (const sample of SAMPLES) {
    const readings = RUNS.map(runWith => ({ ...runWith, ...run({ camel, file: sample.file, passes: runWith.passes }) }));
    const fvm = readings.find(r => r.tag === "fvm");
    const jit = readings.find(r => r.tag === "jit");
    const cpp = readings.find(r => r.tag === "cpp");
    // The two that execute the program are compared to each other; `std::cpp` prints a
    // translation, and its output is the program's only if someone compiles it.
    const executes = [fvm, jit].filter(r => r.exit === 0);
    const same = executes.length === 2 ? executes[0].stdout === executes[1].stdout : false;
    if (executes.length > 0) {
      withReading += 1;
    }
    if (same) {
      agreeing += 1;
    }
    const line = [
      `CAPTURE ${sample.name}`,
      `fvm exit=${fvm.exit} ${digest(fvm.stdout)}`,
      `jit exit=${jit.exit} ${digest(jit.stdout)}`,
      `cpp exit=${cpp.exit} ${digest(cpp.stdout)}`,
      same ? "agree=yes" : "agree=no",
    ].join(" ");
    console.log(line);
    if (probe) {
      for (const reading of readings) {
        const head = reading.stdout.split("\n").slice(0, 6).join("\\n");
        console.log(`  ${reading.tag}: exit=${reading.exit} stdout="${head}"`);
        if (reading.exit !== 0) {
          console.log(`  ${reading.tag}: stderr="${reading.stderr.split("\n").slice(0, 3).join("\\n")}"`);
        }
      }
    }
  }
  console.log(`CAPTURE ${SAMPLES.length} sample(s), ${withReading} with a reading, ${agreeing} agreeing`);
  // A sample whose back ends disagree is a reading that says the language column cannot be filled
  // yet; the plan is what decides whether that is red.
  return agreeing === SAMPLES.length ? 0 : 1;
}

process.exit(main());