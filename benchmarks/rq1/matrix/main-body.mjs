// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Instrument a copy of a `std::cpp` translation so the executable reports the interval it spends
 * inside `main`, and write the copy out:
 *
 *   node main-body.mjs <generated.cpp> <instrumented.cpp>
 *
 * The cell's start-up is "whole process wall clock minus the program's own `main` body": the
 * loader, the runtime's start-up, argument handling outside the body and the exit path. The only
 * clock inside `main` is one this file puts there -- two `steady_clock` reads, as the first
 * statement of `main` and in a static destructor that runs after `main` returns -- because the
 * generated source belongs to the cell's own translation and must not be edited in place. The
 * instrumented copy is a separate file; the run's stdout is unchanged, so the cell still compares
 * it with the expected output, and the interval appears on stderr as `CAMEL_MAIN_BODY_NS=<n>`.
 *
 * Same insertion, and the same two traps, as `benchmarks/cc/paper-data/cpp-three-part.mjs`
 * (`instrumentMain`): the prologue goes after the last `#include` -- the generated source includes
 * `<chrono>` already, and putting the helper above the includes was refused by the build host with
 * "use of undeclared identifier 'std'" -- and a translation without `int main(` is a hard failure
 * rather than a silent fallback, because a silent fallback would hand the cell a different
 * quantity under the column's name.
 */
import fs from 'node:fs'

const [src, dest] = process.argv.slice(2)
if (!src || !dest) {
  process.stderr.write('usage: main-body.mjs <generated.cpp> <instrumented.cpp>\n')
  process.exit(2)
}

let text = fs.readFileSync(src, 'utf8')
if (!/#include <chrono>/.test(text)) text = '#include <chrono>\n#include <cstdio>\n' + text
const prologue = [
  'namespace { std::chrono::steady_clock::time_point camel_main_entry; }',
  'struct CamelMainBodyReporter {',
  '    ~CamelMainBodyReporter() {',
  '        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(',
  '            std::chrono::steady_clock::now() - camel_main_entry).count();',
  '        std::fprintf(stderr, "CAMEL_MAIN_BODY_NS=%lld\\n", static_cast<long long>(ns));',
  '    }',
  '} camel_main_body_reporter;',
  ''
].join('\n')
const lines = text.split(/\r?\n/)
let afterIncludes = 0
for (let i = 0; i < 80 && i < lines.length; i += 1) {
  if (/^#include\b/.test(lines[i])) afterIncludes = i + 1
}
lines.splice(afterIncludes, 0, prologue)
text = lines.join('\n')

const mainMatch = text.match(/int\s+main\s*\([^)]*\)\s*\{/)
if (!mainMatch) {
  process.stderr.write('main-body.mjs: the generated source has no `int main(` to instrument\n')
  process.exit(1)
}
const at = mainMatch.index + mainMatch[0].length
text = text.slice(0, at) + '\n    camel_main_entry = std::chrono::steady_clock::now();' + text.slice(at)
fs.writeFileSync(dest, text)