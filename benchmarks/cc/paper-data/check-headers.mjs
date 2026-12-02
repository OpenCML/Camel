#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The header check of the paper's data contract.
 *
 * The contract promises that a frozen night's file can replace the paper's mock file without the
 * paper being edited: the **same name** and the **same columns**, in the same order. A generator
 * that drifts from that promise fails silently -- the paper re-renders with empty columns, or with
 * a column that no longer means what the figure says -- so the drift is checked here, where it is
 * cheap, rather than discovered in the figure.
 *
 * It reads only what a generator wrote: the CSV's header against `columns.json`, every row against
 * that header's width, the meta file's four pieces the contract asks for, and the fifth: the
 * implementation behind every pass a reading goes through. It writes nothing and concludes nothing.
 *
 * Where the contract has no mock file to compare against (the mock files live in the archive
 * repository), `columns.json` is the copy of the contract's own column list, and this check compares
 * against that. It therefore catches a generator that drifts from the contract; it cannot catch the
 * contract itself drifting from the mock. The units and the meaning of a column are not checkable
 * from this tree at all.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/check-headers.mjs [--dir <dir>] [--quiet]
 *
 * Exit: 0 every family matched; 1 a mismatch (named, one line each); 2 a file or the contract could
 * not be read, or nothing was checked.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const CONTRACT_FILE = path.join(HERE, 'columns.json')

// Where the contract fixes the rows themselves and not just the header: `perf-startup`'s nine rows
// are the matrix's nine columns, in the mock's order.
const ROW_LABELS = {
  'perf-startup': ['nvm', 'fvm', 'jit', 'prl', 'cpp', 'cpython', 'node', 'gxx', 'tensor']
}

const exit2 = (message) => {
  process.stderr.write(`check-headers: ${message}\n`)
  process.exit(2)
}

function argValue(argv, flag, fallback = '') {
  const i = argv.indexOf(flag)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}

function splitCsvLine(line) {
  const cells = []
  let cell = ''
  let quoted = false
  for (let i = 0; i < line.length; i += 1) {
    const ch = line[i]
    if (quoted) {
      if (ch === '"' && line[i + 1] === '"') {
        cell += '"'
        i += 1
      } else if (ch === '"') {
        quoted = false
      } else {
        cell += ch
      }
    } else if (ch === '"') {
      quoted = true
    } else if (ch === ',') {
      cells.push(cell)
      cell = ''
    } else {
      cell += ch
    }
  }
  cells.push(cell)
  return cells
}

const argv = process.argv.slice(2)
const dir = path.resolve(argValue(argv, '--dir', path.join(os.tmpdir(), 'camel-paper-data')))
const quiet = argv.includes('--quiet')

if (!fs.existsSync(CONTRACT_FILE)) exit2(`the contract's column list is missing: ${CONTRACT_FILE}`)
const contract = JSON.parse(fs.readFileSync(CONTRACT_FILE, 'utf8'))
if (!Array.isArray(contract.csvs) || contract.csvs.length === 0) exit2('the contract lists no family to check')

// The runtime-cost long table has no mock: the contract names the file and no header. Its columns are
// fixed in the generator, and the check reads them from the generator's own record of them.
const RUNTIME_COST_COLUMNS = ['item', 'program', 'backend', 'metric', 'value', 'unit', 'reps', 'take', 'meta']
const families = contract.csvs.map((family) => ({ ...family }))
families.push({ name: 'runtime-cost', paper: 'the runtime-cost paragraph of RQ1', placeholders: 8, columns: RUNTIME_COST_COLUMNS })

if (!fs.existsSync(dir)) exit2(`no output directory: ${dir} (run paper-data.mjs first)`)

let checked = 0
const failures = []

for (const family of families) {
  const csvFile = path.join(dir, `${family.name}.csv`)
  const metaFile = path.join(dir, `${family.name}.meta.json`)
  if (!fs.existsSync(csvFile)) {
    failures.push(`missing ${family.name}.csv`)
    continue
  }
  const lines = fs.readFileSync(csvFile, 'utf8').split(/\r?\n/).filter((l) => l.length > 0)
  if (lines.length === 0) {
    failures.push(`empty ${family.name}.csv`)
    continue
  }
  const header = splitCsvLine(lines[0])
  const expected = family.columns
  const same = header.length === expected.length && header.every((name, i) => name === expected[i])
  if (!same) {
    failures.push(
      `header ${family.name}.csv: expected [${expected.join(',')}] wrote [${header.join(',')}]`
    )
    continue
  }
  const rows = lines.slice(1).map(splitCsvLine)
  const ragged = rows.map((row, i) => (row.length === header.length ? -1 : i + 1)).filter((i) => i > 0)
  if (ragged.length > 0) {
    failures.push(`row width ${family.name}.csv: row(s) ${ragged.join(',')} do not hold ${header.length} cells`)
    continue
  }
  // The rows are part of the contract for the tables whose rows are the contract's own labels
  // rather than data. A generator that drops a column's row, adds one, or renames one still writes a
  // well-formed header, and then the figure reads a row the paper does not name -- which is the same
  // silent drift this check exists for, one level down.
  const labels = ROW_LABELS[family.name]
  if (labels) {
    const got = rows.map((row) => row[0])
    const ordered = got.length === labels.length && got.every((value, index) => value === labels[index])
    if (!ordered) {
      const missing = labels.filter((label) => !got.includes(label))
      const extra = got.filter((label) => !labels.includes(label))
      const what = [
        missing.length > 0 ? `missing ${missing.join(',')}` : '',
        extra.length > 0 ? `not in the contract ${extra.join(',')}` : '',
        missing.length === 0 && extra.length === 0 ? 'the rows are out of order' : ''
      ].filter(Boolean)
      failures.push(
        `row labels ${family.name}.csv: the contract names ${labels.length} row(s) [${labels.join(',')}], the file holds ${got.length} [${got.join(',')}]: ${what.join('; ')}`
      )
      continue
    }
  }
  // A cell that could not be read is empty; a marker in its place would read as data later.
  const marked = []
  for (const row of rows) {
    for (const value of row) {
      if (value === 'NA' || value === 'n/a' || value === '?') marked.push(value)
    }
  }
  if (marked.length > 0) {
    failures.push(`empty-vs-marker ${family.name}.csv: ${marked.length} cell(s) spell "no reading" ${marked[0]}, which must be an empty cell`)
    continue
  }
  if (!fs.existsSync(metaFile)) {
    failures.push(`missing ${family.name}.meta.json`)
    continue
  }
  let meta
  try {
    meta = JSON.parse(fs.readFileSync(metaFile, 'utf8'))
  } catch (error) {
    failures.push(`unreadable ${family.name}.meta.json: ${error.message}`)
    continue
  }
  const missing = ['tree', 'binary', 'columns_from', 'backend_and_tier', 'machine_and_window', 'timing'].filter(
    (key) => !(key in meta)
  )
  if (missing.length > 0) {
    failures.push(`meta ${family.name}.meta.json: no ${missing.join(', ')}`)
    continue
  }
  if (meta.rows !== rows.length) {
    failures.push(`meta ${family.name}.meta.json: says ${meta.rows} rows, the CSV holds ${rows.length}`)
    continue
  }
  // The fifth piece: every pass a reading goes through, and which set answers it. Presence and shape
  // only -- this cannot tell whether a sentence is true, and does not try. A pass with no sentence is
  // a gap; a pass whose answer this tree does not state is null, and then the reason must be beside it.
  const implementation = meta.implementation
  if (!implementation || typeof implementation !== 'object' || Array.isArray(implementation)) {
    failures.push(`meta ${family.name}.meta.json: no implementation, so no pass says which set answers it`)
    continue
  }
  const passNames = Object.keys(implementation)
  if (passNames.length === 0) {
    failures.push(`meta ${family.name}.meta.json: implementation names no pass`)
    continue
  }
  const blank = passNames.filter((pass) => {
    const value = implementation[pass]
    return typeof value === 'string' ? value.trim().length === 0 : value !== null
  })
  if (blank.length > 0) {
    failures.push(
      `meta ${family.name}.meta.json: implementation has no sentence for ${blank.join(', ')} (null with implementation_note is the only way to say "not in this tree")`
    )
    continue
  }
  const unstated = passNames.filter((pass) => implementation[pass] === null)
  if (unstated.length > 0 && (typeof meta.implementation_note !== 'string' || meta.implementation_note.trim().length === 0)) {
    failures.push(`meta ${family.name}.meta.json: implementation leaves ${unstated.join(', ')} null with no implementation_note`)
    continue
  }
  checked += 1
  if (!quiet) {
    const filled = rows.reduce((sum, row) => sum + row.filter((value) => value.length > 0).length, 0)
    process.stdout.write(
      `ok ${family.name} rows=${rows.length} placeholders=${family.placeholders} columns=${header.length} filled_cells=${filled} implementation=${passNames.length}\n`
    )
  }
}

const total = families.length
if (failures.length > 0) {
  for (const failure of failures) process.stderr.write(`FAIL ${failure}\n`)
  process.stdout.write(`[HEADERS] ${checked} of ${total} ok, ${failures.length} failed\n`)
  process.exit(1)
}
if (checked === 0) exit2('nothing was checked')
process.stdout.write(`[HEADERS] ${checked} of ${total} ok\n`)
process.exit(0)