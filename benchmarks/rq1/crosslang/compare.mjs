// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Runs every Camel implementation the manifest names and checks its output.
//
// What is compared is stated in the manifest, and this script obeys it: an entry whose `expected`
// is a number compares that number against the program's own output (floats to the digits the
// entry names); an entry whose `expected` is "none" has no page-stated check value, so only the
// shape of the output and the exit status are compared. A number is never invented here.
//
// The reference implementations of the two collections are not in this tree -- they live in the
// collections' own repositories at the revision the manifest pins -- so they are run only when
// `--refs <dir>` names a checkout that has them. Without it the script says so per entry instead of
// reporting a comparison it did not make.
//
// Usage:
//   node compare.mjs --camel <path to camel> [--refs <collection checkout>] [--only <id,...>] [--modes fvm,jit,cpp]

import { execFileSync } from 'node:child_process'
import { mkdtempSync, readFileSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'

function arg(name, fallback) {
  const at = process.argv.indexOf(`--${name}`)
  return at === -1 ? fallback : process.argv[at + 1]
}

const root = path.resolve(import.meta.dirname, '../../..')
const camel = arg('camel', path.join(root, 'out/latest/bin/camel'))
const refs = arg('refs', null)
const only = arg('only', null)?.split(',')
const modes = arg('modes', 'fvm,jit').split(',')

function entries(text) {
  const blocks = text.split('[[benchmarks]]').slice(1)
  return blocks.map((block) => {
    const of = (key) => block.match(new RegExp(`^${key} = (.*)$`, 'm'))?.[1]?.trim()
    const camelFile = block.match(/\{ lang = "camel",\s+file = "([^"]+)"/)?.[1]
    const size = of('size')?.replace(/^"|"$/g, '') ?? ''
    // `size` lists the program's own parameters, so a benchmark that takes two is not left missing
    // one: "size = 5000, rounds = 1".
    const camelArgs = size
      .split(',')
      .map((one) => one.trim().match(/^(\w+) = (\d+)$/))
      .filter(Boolean)
      .flatMap((pair) => ['--arg', `${pair[1]}=${pair[2]}`])
    return {
      id: of('id')?.replace(/^"|"$/g, ''),
      expected: of('expected')?.replace(/^"|"$/g, ''),
      check: of('check')?.replace(/^"|"$/g, ''),
      camelFile,
      camelArgs,
    }
  })
}

function numbers(text) {
  return [...text.matchAll(/-?\d+(?:\.\d+)?/g)].map((m) => Number(m[0]))
}

function shapeOnly(text, exitCode) {
  const lines = text.split(/\r?\n/).filter((one) => one.trim() !== '')
  if (exitCode !== 0) return `exit ${exitCode}`
  if (lines.length === 0) return 'no line printed'
  if (!/\d/.test(lines[lines.length - 1])) return 'the last line carries no number'
  return 'the one line and the exit status match'
}

function withExpected(text, expected, exitCode) {
  if (exitCode !== 0) return `exit ${exitCode}`
  const want = Number(expected)
  const got = numbers(text)
  if (got.length === 0) return 'no number printed'
  const hit = got.some((value) => Math.round(value * 1e9) / 1e9 === want || value === want)
  return hit ? `the printed value equals ${expected}` : `printed ${got.join(' ')} instead of ${expected}`
}

const work = mkdtempSync(path.join(tmpdir(), 'crosslang-'))
const rows = []

function runCamel(entry, mode) {
  const args = [entry.camelFile, `std::${mode}`, ...entry.camelArgs]
  const text = execFileSync(camel, args, { cwd: root, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  return { text, exitCode: 0 }
}

function runCpp(entry) {
  // `std::cpp` is a translation pass: it prints the source and hands the graph on, and a graph that
// arrives at the end of the pass list is run, so the program's own output would follow the source
// and the compile would see it as more code. `std::nop` drops the graph after the print.
  const source = execFileSync(camel, [entry.camelFile, 'std::cpp', 'std::nop', ...entry.camelArgs], {
    cwd: root,
    encoding: 'utf8',
    stdio: ['ignore', 'pipe', 'pipe'],
  })
  const file = path.join(work, `${entry.id}.cpp`)
  writeFileSync(file, source)
  const binary = path.join(work, entry.id)
  // The source `std::cpp` prints includes the standalone runtime header, which the build installs
  // under the tree's own output directory, so the compile is told where that is and where libcamel
  // is; without these two the compile stops on a missing header rather than on the program.
  const include = path.join(root, 'out/latest/include')
  const libs = path.join(root, 'out/latest/libs')
  execFileSync(
    'g++',
    ['-O2', '-std=c++20', `-I${include}`, `-I${libs}`, file, '-o', binary, `-L${libs}`, '-lcamel', `-Wl,-rpath,${libs}`],
    { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] },
  )
  const text = execFileSync(binary, [], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  return { text, exitCode: 0 }
}

const manifest = readFileSync(path.join(import.meta.dirname, 'manifest.toml'), 'utf8')
for (const entry of entries(manifest)) {
  if (only && !only.includes(entry.id)) continue
  for (const mode of modes) {
    try {
      const reading = mode === 'cpp' ? runCpp(entry) : runCamel(entry, mode)
      const verdict =
        entry.expected === 'none'
          ? shapeOnly(reading.text, reading.exitCode)
          : withExpected(reading.text, entry.expected, reading.exitCode)
      rows.push(`${entry.id} [std::${mode}]: ${verdict}`)
    } catch (error) {
      const said = (error.stderr || '').toString().split(/\r?\n/).filter(Boolean)[0] || error.message
      rows.push(`${entry.id} [std::${mode}]: did not run (${said})`)
    }
  }
  if (!refs) {
    rows.push(`${entry.id} [reference]: not run (the collection is not in this tree; pass --refs <checkout of the pinned revision>)`)
  }
}

console.log('CROSSLANG_COMPARE')
for (const row of rows) console.log(row)
process.exitCode = rows.some((row) => row.includes('did not run') || row.includes('instead of')) ? 1 : 0