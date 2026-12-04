#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The paper's data contract, as a script.
 *
 * The paper's tables and figures read one CSV per table and figure from the archive repository's
 * mock data, by file name and by column. A frozen night replaces those files with readings of the
 * same shape, and the paper then re-renders without being edited. This script writes that shape:
 * `columns.json` holds the names and the columns, and each subcommand fills the cells it can read
 * from the tree it runs in.
 *
 * Two rules decide every cell, and they are the reason several columns are empty:
 *
 *   - **It never times anything itself.** A time cell is copied from a reading a program took
 *     *inside* itself (`time::now()`, `--time-phases`, `std::profile`). A clock this script started
 *     around a child process measures that process's wall time, which is a different quantity and
 *     not the one the contract names. Where a column needs such a reading and none exists, the cell
 *     stays empty.
 *   - **It never invents a cell.** A column with no reading in the tree is empty, and the meta file
 *     beside the CSV names that column and the reason. An empty cell is a fact about the reading; a
 *     filled-in guess would look like a reading.
 *
 * It writes data and nothing else: one CSV and one meta file per family. It draws no conclusion and
 * edits no page.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/paper-data.mjs <subcommand|all> [options]
 *
 * The subcommands are the names in `columns.json` plus `runtime-cost`. Options:
 *
 *   --out <dir>              where the CSVs and their meta files go ($TMPDIR/camel-paper-data)
 *   --camel <path>           the binary whose sha256 goes into every meta file
 *   --window <text>          the measuring window, recorded in every meta file
 *   --tier <name>            the layer the readings were taken at ("fast")
 *   --backends <list>        the back ends the readings cover
 *   --matrix-bench <path>    the RQ1 matrix's bench-sized cells: 13 columns, one line per repetition
 *   --ablation <path>        the RQ2 ablation's per-configuration table
 *   --w8 <path>              the saturating-versus-greedy reading
 *   --rewrite-quality <path> the Lang-versus-C++ per-case table
 *   --libraries <path>       the library size reading
 *   --stage-faults <path>    the injected-fault reading
 *   --runtime-cost <path>    a long table of the runtime-cost items, if one was measured
 *   --size-sweep <path>      `size-sweep-<id>.csv`: one row per size, back end and repetition, from
 *                            `benchmarks/cc/paper-data/size-sweep.ps1` (the run through
 *                            `size-sweep.mjs`); `perf-b1-size` pivots it to `n,nvm,fvm,jit,cpp`
 */

import { execFileSync } from 'node:child_process'
import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..', '..')
const CONTRACT = JSON.parse(fs.readFileSync(path.join(HERE, 'columns.json'), 'utf8'))

// The runtime-cost paragraph: eight placeholders and the sentence's total. The item names are this
// script's short handles for those eight numbers; `program`, `metric`, `take` and `unit` are copied
// from the measuring page, and `unit` is filled only where that page states one.
const RUNTIME_COST = {
  name: 'runtime-cost',
  paper: 'the runtime-cost paragraph of RQ1',
  placeholders: 8,
  columns: ['item', 'program', 'backend', 'metric', 'value', 'unit', 'reps', 'take', 'meta'],
  rows: [
    { item: 'commit-select', program: 'benchmarks/e8-commit', metric: 'commit time, tiered check', take: 'median', meta: 'one fixed replace at 10^2 to 10^6 nodes; the whole curve is reported' },
    { item: 'commit-all', program: 'benchmarks/e8-commit', metric: 'commit time, every check asked', take: 'median', meta: 'the same commit as commit-select, with every check asked' },
    { item: 'version-live-max', program: 'opt::cse then with_grad, 10^4 rounds', metric: 'graph_versions_max', meta: 'graph_versions_final and the collection count are reported beside it' },
    { item: 'first-exec', program: 'opt::cse then with_grad, 10^4 rounds', metric: 'exec:plan and fvm:bytecode, per new version', unit: 'ms', take: 'median', meta: 'the bytecode share of the first execution is reported beside it' },
    { item: 'stage-per-step', program: 'the training program of the running example', metric: 'loss->opt::cse->with_grad over one training step', meta: 'both intervals framed by time::now() in the program' },
    { item: 'stage-per-run', program: 'the training program of the running example', metric: 'the same stage over the whole main body', meta: 'compile time is outside the interval' },
    { item: 'frontend-share-min', program: 'every RQ1 program', metric: 'frontend time over whole-process wall time', meta: 'the minimum over the programs' },
    { item: 'frontend-share-max', program: 'every RQ1 program', metric: 'frontend time over whole-process wall time', meta: 'the maximum over the programs' },
    { item: 'combined-share', program: 'the training program of the running example', metric: 'commit + first execution + stage, over the main body', meta: 'each item is reported apart as well' }
  ]
}

const exit2 = (message) => {
  process.stderr.write(`paper-data: ${message}\n`)
  process.exit(2)
}

function argValue(argv, flag, fallback = '') {
  const i = argv.indexOf(flag)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}

function git(args) {
  try {
    return execFileSync('git', ['-C', ROOT, ...args], { encoding: 'utf8' }).trim()
  } catch {
    return ''
  }
}

function sha256Of(file) {
  try {
    return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
  } catch {
    return ''
  }
}

/** Splits a CSV line, honouring the quoting the readings use (double quotes, doubled inside). */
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
  return cells.map((c) => c.trim())
}

/**
 * Reads a reading's CSV. `skip` says how many leading lines are the reading's provenance rather
 * than table (a reading often carries its tip and its instrument above the header).
 */
function readReading(file, { skip = 0 } = {}) {
  if (!file || !fs.existsSync(file)) return null
  const lines = fs.readFileSync(file, 'utf8').split(/\r?\n/)
  const table = lines.slice(skip).filter((l) => l.length > 0)
  if (table.length === 0) return null
  return { header: splitCsvLine(table[0]), rows: table.slice(1).map(splitCsvLine), file }
}

/**
 * As `readReading`, for readings that write their provenance as `#` lines above the header (the size
 * sweep does). A `#` line is a comment by the convention of every instrument in this directory, so
 * the count of them need not be passed in.
 */
function readReadingSkippingComments(file) {
  if (!file || !fs.existsSync(file)) return null
  const lines = fs.readFileSync(file, 'utf8').split(/\r?\n/).filter((line) => line.length > 0 && !line.startsWith('#'))
  if (lines.length === 0) return null
  return { header: splitCsvLine(lines[0]), rows: lines.slice(1).map(splitCsvLine), file }
}

function cell(reading, row, name) {
  const i = reading.header.indexOf(name)
  return i >= 0 && i < row.length ? row[i] : ''
}

function median(values) {
  const numbers = values.map(Number).filter((v) => Number.isFinite(v)).sort((a, b) => a - b)
  if (numbers.length === 0) return ''
  const middle = Math.floor(numbers.length / 2)
  return numbers.length % 2 === 1 ? numbers[middle] : (numbers[middle - 1] + numbers[middle]) / 2
}

function csvText(header, rows) {
  const escape = (value) => {
    const text = value === undefined || value === null ? '' : String(value)
    return /[",\n]/.test(text) ? `"${text.replace(/"/g, '""')}"` : text
  }
  const lines = [header.map(escape).join(',')]
  for (const row of rows) lines.push(header.map((name) => escape(row[name])).join(','))
  return `${lines.join('\n')}\n`
}

// ---------------------------------------------------------------- the twelve families

/**
 * One function per family. Each returns `rows` (objects keyed by the contract's column names, so a
 * row cannot drift out of alignment with the header), the readings it consumed, the command each
 * filled column comes from, and the reason each empty column is empty.
 */
const GENERATORS = {
  'perf-matrix': (options) => {
    const reading = readReading(options.matrixBench)
    const byId = new Map()
    if (reading) {
      for (const row of reading.rows) {
        const id = cell(reading, row, 'program')
        if (!id) continue
        if (!byId.has(id)) byId.set(id, { id })
        const backend = cell(reading, row, 'backend')
        const opt = cell(reading, row, 'opt')
        // `exec_ms` is the program's own in-process execution time (--time-phases), not a clock
        // around the process: it is the only time a plan cell of this table may carry.
        byId.get(id)[opt === '1' ? `${backend}_opt` : backend] = cell(reading, row, 'exec_ms')
      }
    }
    const expectedOf = (id) => {
      const file = path.join(ROOT, 'benchmarks', 'rq1', 'matrix', 'expected', `${id}-bench.txt`)
      return fs.existsSync(file) ? fs.readFileSync(file, 'utf8').trim().split(/\r?\n/)[0] : ''
    }
    const rows = [...byId.values()].map((entry) => ({ ...entry, expected: expectedOf(entry.id) }))
    return {
      rows,
      inputs: [options.matrixBench],
      columnsFrom: {
        id: 'matrix program id',
        nvm_s: 'matrix exec_ms, back end nvm, opt 0, check-sized cell',
        nvm: 'matrix exec_ms, back end nvm, opt 0',
        nvm_opt: 'matrix exec_ms, back end nvm, opt 1',
        fvm: 'matrix exec_ms, back end fvm, opt 0',
        fvm_opt: 'matrix exec_ms, back end fvm, opt 1',
        jit: 'matrix exec_ms, back end jit, opt 0',
        jit_opt: 'matrix exec_ms, back end jit, opt 1',
        prl: 'matrix exec_ms, back end prl, opt 0',
        prl_opt: 'matrix exec_ms, back end prl, opt 1',
        cpp: 'matrix exec_ms, back end cpp, opt 0',
        cpp_opt: 'matrix exec_ms, back end cpp, opt 1',
        expected: 'benchmarks/rq1/matrix/expected/<id>-bench.txt, first line'
      },
      // Two different reasons live in these cells, and neither is "the reading is missing" for a row
      // the table never had one for (D-1202-059, the mock's own shape): the reference columns exist
      // for the classes the paper compares them in, and nowhere else.
      unreadable: {
        name: 'programs.tsv carries an id and a size, not a display name',
        class: 'the paper groups the programs, and that grouping is in no reading here',
        cpython:
          'the table carries a cross-language reference for the A and B rows only: the C and D rows have no CPython peer by the table\'s design, not for want of a reading. Where the column does exist, nothing in this tree times it (`benchmarks/rq1/crosslang/README.md:97`)',
        node:
          'as cpython, and inside A and B the CLBG programs have no published Node implementation (`benchmarks/rq1/crosslang/README.md:34-39`)',
        gxx: 'as cpython',
        tensor:
          'the table carries a tensor peer for the D rows only (D1 PyTorch, D2 NumPy, D3 PyTorch): the A, B and C rows have no tensor reference by the table\'s design, and the D rows\' reading is the second batch\'s',
        tensor_peer: 'as tensor'
      },
      crosslangTiming: CROSSLANG_TIMING
    }
  },

  'perf-startup': (options) => {
    // The table's rows are the matrix's nine columns (D-1202-050): the five Camel back ends
    // (`nvm`, `fvm`, `jit`, `prl`, `cpp`) are read at both settings; the four reference columns
    // (`cpython`, `node`, `gxx`, `tensor`) are read once and have no optimizer setting, so their
    // `ms_opt` is empty -- that is the contract's own shape, not a missing reading.
    const COLUMNS = ['nvm', 'fvm', 'jit', 'prl', 'cpp', 'cpython', 'node', 'gxx', 'tensor']
    const WITH_OPT = new Set(['nvm', 'fvm', 'jit', 'prl', 'cpp'])
    const reading = readReading(options.matrixBench)
    const values = new Map()
    const programs = new Set()
    const runsPerCell = new Map()
    if (reading) {
      for (const row of reading.rows) {
        const column = cell(reading, row, 'backend')
        if (!COLUMNS.includes(column)) continue
        // The reading spells the setting `plain`/`opt`; an earlier revision wrote `0`/`1`, and a
        // reader that accepted only the old spelling emitted two rows per column and no `ms_opt`.
        const setting = /^(1|opt|true|yes)$/i.test(cell(reading, row, 'opt').trim()) ? 'opt' : 'plain'
        // `cpp`'s cell is the three segments of one run (D-1202-050): the translation process, the
        // C++ compiler, and the built program outside its own `main`. The matrix keeps them in three
        // columns, so the column's number is their sum -- no clock is started here.
        const parts = column === 'cpp' ? ['startup_ms', 'translate_ms', 'compile_ms'] : ['startup_ms']
        const numbers = parts.map((name) => Number(cell(reading, row, name)))
        if (!numbers.every((number) => Number.isFinite(number))) continue
        const ms = numbers.reduce((sum, number) => sum + number, 0)
        const key = `${column}|${setting}`
        if (!values.has(key)) values.set(key, [])
        values.get(key).push(ms)
        const program = cell(reading, row, 'program')
        if (program) programs.add(program)
        const perProgram = `${program}|${key}`
        runsPerCell.set(perProgram, (runsPerCell.get(perProgram) || 0) + 1)
      }
    }
    const reps = runsPerCell.size > 0 ? Math.max(...runsPerCell.values()) : 0
    const rows = COLUMNS.map((column) => ({
      column,
      ms: median(values.get(`${column}|plain`) || []),
      ms_opt: WITH_OPT.has(column) ? median(values.get(`${column}|opt`) || []) : ''
    }))
    return {
      rows,
      inputs: [options.matrixBench],
      columnsFrom: {
        column: 'one of the table\'s nine columns: the five Camel back ends (nvm, fvm, jit, prl, cpp) and the four reference columns (cpython, node, gxx, tensor)',
        // One definition for every row, cpp included (D-1202-008): the matrix column is the whole
        // process wall minus the interval the program spends inside its `main` body -- for the Camel
        // back ends the scheduling stage, for `cpp` the instrumented copy's `CAMEL_MAIN_BODY_NS`
        // (`main-body.mjs`, the same insertion as `cpp-three-part.mjs`). `startup-reading.mjs` reads
        // the same quantity; its rows run the check sizes while these run the bench sizes.
        ms: 'matrix startup_ms = whole-process wall minus the in-main interval, opt 0, median over the programs; for cpp the three segments of the run (translate_ms + compile_ms + startup_ms), so the row carries the generation and the compiler run',
        ms_opt: 'the same quantity at opt 1, for the five Camel back ends only; empty for the four reference columns, which have no optimizer setting (D-1202-050)',
        programs: `${programs.size} matrix program(s): ${[...programs].join(', ')}`,
        reps: `${reps} repetition(s) per program, column and setting; the row takes the median over every repetition of every program`
      },
      // A reader of the CSV sees empty cells and no reason, so the reason travels with the file.
      // The four reference columns are empty in this tree for two different reasons, and each is
      // written on the row's own name; `ms_opt` has one reason for all four.
      unreadable: {
        ...(reading
          ? {}
          : {
              column:
                'no matrix reading was handed in (--matrix-bench), so no column is named: the reading is the RQ1 matrix driver\'s, one line per repetition'
            }),
        ...Object.fromEntries(
          COLUMNS.filter((column) => !WITH_OPT.has(column) && !values.has(`${column}|plain`)).map((column) => [
            column,
            'across-language reference implementations are not timed in this tree (`benchmarks/rq1/crosslang/README.md:97`), so the tree carries no reading for this column'
          ])
        ),
        ...(COLUMNS.filter((column) => !WITH_OPT.has(column)).every((column) => !values.has(`${column}|plain`))
          ? { ms_opt: 'no optimizer setting for this column: cpython, node, gxx and tensor are read once, not at two settings' }
          : {})
      },
      crosslangTiming: CROSSLANG_TIMING
    }
  },

  'perf-b1-size': (options) => {
    // The sweep's own reading (`size-sweep.mjs`, one row per size, back end and repetition) is
    // pivoted here: one row per size, the median over repetitions, in seconds. The reading's first
    // lines are its provenance (`# sizes: …`), not table, so they are skipped by prefix.
    const reading = readReadingSkippingComments(options.sizeSweep)
    if (!reading) {
      return {
        rows: [],
        inputs: [options.sizeSweep],
        columnsFrom: {},
        unreadable: {
          all:
            'no size sweep was handed in (--size-sweep): the driver is benchmarks/cc/paper-data/size-sweep.mjs, ' +
            'run through size-sweep.ps1, and its reading is one row per size, back end and repetition'
        }
      }
    }
    const bySize = new Map()
    for (const row of reading.rows) {
      const n = cell(reading, row, 'size')
      const backend = cell(reading, row, 'backend')
      const status = cell(reading, row, 'status')
      const wallMs = cell(reading, row, 'wall_ms')
      if (!n || !backend) continue
      if (!bySize.has(n)) bySize.set(n, { n })
      const bucket = bySize.get(n)
      const cellName = `_${backend}`
      if (status !== 'ok' || !wallMs) continue
      if (!bucket[cellName]) bucket[cellName] = []
      bucket[cellName].push(Number(wallMs) / 1000)
    }
    const rows = [...bySize.values()]
      .sort((a, b) => Number(a.n) - Number(b.n))
      .map((bucket) => {
        const filled = { n: bucket.n }
        for (const backend of ['nvm', 'fvm', 'jit', 'cpp']) {
          const values = bucket[`_${backend}`] ?? []
          filled[backend] = values.length > 0 ? median(values).toFixed(6) : ''
        }
        return filled
      })
    return {
      rows,
      inputs: [options.sizeSweep],
      columnsFrom: {
        n: 'the `size` column: the size the sweep ran at, handed to the programme as `--arg size=<n>`',
        nvm: 'the median over repetitions of the `wall_ms` of the nvm cell, in seconds',
        fvm: 'as nvm, with `std::fvm`',
        jit: 'as nvm, with `std::jit`',
        cpp: 'as nvm, with `cpp`: the reading\'s `wall_ms` for that back end is the generated programme\'s run, and the generation (`gen_ms`) and the compiler (`compile_ms`) are its own columns'
      },
      unreadable: {
        startup:
          'this family\'s unit is the whole-run time (start-up, compilation, run), so its cells are a process wall time by the family\'s own definition -- the one place in this table where that is the quantity the paper names'
      }
    }
  },

  'perf-e-size': () => ({
    rows: [],
    inputs: [],
    columnsFrom: {},
    unreadable: {
      all: 'no size-sweep driver, and no page maps the E-class rows to the tensor benchmark harness',
      pytorch: 'the tensor harness times PyTorch models (mlp, lenet, gru, transformer), not the E-class rows'
    }
  }),

  'perf-cores': () => ({
    rows: [],
    inputs: [],
    columnsFrom: {},
    unreadable: {
      all: 'the prl window names three programs (merge sort, binary trees, fib) where this table has five (C0 to C4), and the RQ1 matrix carries no C3 program',
      C3: 'no program of that name is in benchmarks/rq1/matrix/programs.tsv'
    }
  }),

  'perf-bounds': () => ({
    rows: [],
    inputs: [],
    columnsFrom: {},
    unreadable: { all: 'no instrument computes an upper bound, and the definition of the bound is written down nowhere in this tree' }
  }),

  'local-rewrite': (options) => {
    const reading = readReading(options.ablation)
    const rows = reading
      ? reading.rows.map((row) => ({
        program: 'mlp',
        config: cell(reading, row, 'config'),
        read: cell(reading, row, 'read_data'),
        scalar: cell(reading, row, 'scalar'),
        tensor: cell(reading, row, 'tensor_ops'),
        infer: cell(reading, row, 'evaluation'),
        handoff: cell(reading, row, 'handoff')
      }))
      : []
    return {
      rows,
      inputs: [options.ablation],
      columnsFrom: {
        program: 'the RQ2 ablation runs the mlp training program (benchmarks/README.md, RQ2 ablation)',
        config: 'matrix.csv config',
        read: 'matrix.csv read_data',
        scalar: 'matrix.csv scalar',
        tensor: 'matrix.csv tensor_ops',
        infer: 'matrix.csv evaluation',
        handoff: 'matrix.csv handoff'
      },
      unreadable: { row: 'the contract has one row per row of the figure, the reading one per configuration' }
    }
  },

  'rewrite-eqsat': (options) => {
    const reading = readReading(options.w8)
    const rows = reading
      ? reading.rows.map((row) => ({
        program: cell(reading, row, 'program'),
        cost_greedy: cell(reading, row, 'greedy_nodes'),
        cost_eqsat: cell(reading, row, 'saturate_nodes')
      }))
      : []
    return {
      rows,
      inputs: [options.w8],
      columnsFrom: {
        program: 'the reading program column',
        cost_greedy: 'greedy_nodes: GRAPH_STATS of the greedy road',
        cost_eqsat: 'saturate_nodes: GRAPH_STATS of the saturating road'
      },
      unreadable: {
        time_greedy: 'the saturating-versus-greedy reading takes no time: the page says that reading waits for a workstation window',
        time_eqsat: 'as time_greedy',
        time_saturation: 'as time_greedy',
        saturation_s: 'as time_greedy'
      }
    }
  },

  'rewrite-native': (options) => {
    const reading = readReading(options.rewriteQuality)
    const stages = [...new Set((reading ? reading.rows : []).map((row) => cell(reading, row, 'rewrite')).filter(Boolean))]
    return {
      rows: stages.map((stage) => ({ stage })),
      inputs: [options.rewriteQuality],
      columnsFrom: { stage: 'the per-case table rewrite column' },
      unreadable: {
        lines_lang: 'no page carries a line count per rewrite stage: the sizes in the tree are per file group (552 against 8768 and 5504)',
        lines_cxx: 'as lines_lang',
        same_graph_pct: 'the agreement page reports two units, per function and per document; neither is per stage, and the paper must pick one',
        time_ratio: 'no page carries a per-stage time ratio',
        run_ratio: 'as time_ratio'
      }
    }
  },

  libraries: (options) => {
    const reading = readReading(options.libraries, { skip: 2 })
    const rows = reading
      ? reading.rows.map((row) => {
        const kind = cell(reading, row, 'decl_kind')
        return {
          library: cell(reading, row, 'category'),
          lines: cell(reading, row, 'lines_wc_l'),
          rules: kind === 'rule' ? cell(reading, row, 'decl_count') : ''
        }
      })
      : []
    return {
      rows,
      inputs: [options.libraries],
      columnsFrom: {
        library: 'the size reading category',
        lines: 'lines_wc_l: physical lines, the count wc -l gives',
        rules: 'decl_count where decl_kind is rule'
      },
      unreadable: {
        operators: 'the run-time operator count is per module (benchmarks/cc/paper-data/w9-module-operators.mjs) and these rows are per file group; the two key spaces differ',
        contract: 'the meaning of this column is written nowhere in this tree',
        metric: 'as contract',
        value: 'as contract',
        metric2: 'as contract',
        value2: 'as contract'
      }
    }
  },

  'stage-faults-roots': () => ({
    rows: [],
    inputs: [],
    columnsFrom: {},
    unreadable: {
      all: 'the root causes are recorded as a markdown table in internal/reports/2026-11-28-progen-findings/tab-stage-faults.md; transcribing prose into cells would not be a reading'
    }
  }),

  'stage-faults-injected': (options) => {
    const reading = readReading(options.stageFaults)
    const rows = reading
      ? reading.rows.map((row) => ({
        kind: cell(reading, row, 'class'),
        fault: cell(reading, row, 'shape'),
        injected: cell(reading, row, 'injection')
      }))
      : []
    return {
      rows,
      inputs: [options.stageFaults],
      columnsFrom: {
        kind: 'the fault reading class column',
        fault: 'the fault reading shape column',
        injected: 'the fault reading injection column'
      },
      unreadable: {
        caught_commit: 'the reading names the layer that caught a fault in found_by, per row and in prose; the two counts this table wants are summed nowhere',
        caught_difftest: 'as caught_commit'
      }
    }
  }
}

// ---------------------------------------------------------------- which set answers a pass

// The contract asks every file to say, per pass, whether the C++ fast path or the Camel library
// answered the name. A timing of "the optimizer" is two different programs depending on the answer,
// and a reader who cannot see it cannot tell a change of implementation from a change of speed.
// Each sentence is read off the tree, and nothing here is a guess: a pass whose answer this tree does
// not write down stays null with the reason in IMPLEMENTATION_NOTES.
const IMPLEMENTATION = {
  // The optimizing pipeline and its C++ stages. std.cml says the optimize-by-default choice resolves
  // to `std::opt` and that this name runs the C++ pipeline; the Camel stages are the separate module
  // `opt`, kept beside the C++ ones so the two can be compared
  // (test/plans/feat/opt/cxx_isolation.plan.toml).
  'std::opt': 'native, the C++ pipeline: src/stdlib/std.cml says the optimize-by-default choice resolves to this name and that this name runs the C++ pipeline',
  'std::cxx::fold': 'native: the C++ fold stage, declared under namespace cxx in src/stdlib/std.cml',
  'std::cxx::cse': 'native: the C++ cse stage, declared under namespace cxx in src/stdlib/std.cml',
  'std::cxx::dce': 'native: the C++ dce stage, declared under namespace cxx in src/stdlib/std.cml',
  'std::cxx::inline': 'native: the C++ inline stage, declared under namespace cxx in src/stdlib/std.cml',
  'std::cxx::algebra': 'native: the C++ algebra stage, declared under namespace cxx in src/stdlib/std.cml',
  'std::cxx::saturate': 'native: the C++ saturating road, declared under namespace cxx in src/stdlib/std.cml',
  'opt::fold': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::fold',
  'opt::cse': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::cse',
  'opt::dce': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::dce',
  'opt::inline': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::inline',
  'opt::algebra': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::algebra',
  'opt::saturate': 'the Camel library src/stdlib/opt.cml; its native counterpart is std::cxx::saturate',
  // The transforms: the Camel libraries answer these, and the derivative is assembled out of them.
  with_grad: 'both sets answer it: the Camel library assembles it as grad keeping the value (src/stdlib/vjp.cml), and the autodiff module also declares it (src/stdlib/autodiff/signatures/autodiff.cml) and answers autodiff::with_grad_aux',
  vjp: 'the Camel library src/stdlib/vjp.cml, assembled there as transpose(split(jvp(f))) out of the transforms module',
  vmap: 'the Camel library src/stdlib/array.cml, declared as a macro in src/stdlib/transforms/signatures/transforms.cml',
  'rewrite<[…]>': 'the Camel library src/stdlib/rewrite.cml: the rewrite operator, whose rule set is the one named in its angle brackets',
  'jit::compile': 'native: the kernel reads the jit tags itself, and the tag table names jit::compile as the reader',
  'tiles::compile': 'native: the kernel reads the tiles tags itself, and the tag table names tiles::compile as the reader',
  'onnx::export': 'the Camel module src/stdlib/onnx.cml (onnx:export_model)',
  'onnx::model': 'the Camel module src/stdlib/onnx.cml (onnx:model)',
  // The schedulers: declared in std.cml without a body, so the kernel answers them.
  'std::nvm': 'native: declared in src/stdlib/std.cml without a body, so the kernel\'s node VM answers it',
  'std::fvm': 'native: declared in src/stdlib/std.cml without a body, so the kernel\'s bytecode VM answers it',
  'std::jit': 'native: declared in src/stdlib/std.cml without a body, so the kernel\'s JIT VM answers it',
  'std::prl': 'native: declared in src/stdlib/std.cml without a body, so the kernel\'s parallel scheduler answers it',
  'std::cpp': 'native: declared in src/stdlib/std.cml without a body, so the kernel\'s C++ translator and compiler answer it'
}

// A sentence a row needs beside a value that is true but incomplete: the sets are named and the
// default is not claimed, because the tree does not state it.
const IMPLEMENTATION_NOTES = {
  with_grad: 'which of the two answers a bare with_grad is written down nowhere in this tree; both are named rather than picking one'
}

// Which passes each file's readings pass through. A file names the ones its own cells depend on, not
// the whole pipeline: perf-startup reads no optimizer, and local-rewrite reads the optimizer's stages.
const IMPLEMENTATION_BY_CSV = {
  'perf-matrix': ['std::nvm', 'std::fvm', 'std::jit', 'std::prl', 'std::cpp', 'std::opt'],
  'perf-startup': ['std::nvm', 'std::fvm', 'std::jit', 'std::prl', 'std::cpp'],
  'perf-b1-size': ['std::opt', 'std::nvm', 'std::fvm', 'std::jit', 'std::cpp'],
  'perf-e-size': ['std::opt', 'std::nvm', 'std::fvm', 'std::jit', 'std::cpp'],
  'perf-cores': ['std::opt', 'std::prl', 'std::fvm'],
  'perf-bounds': ['std::opt', 'std::prl'],
  'local-rewrite': ['std::opt', 'opt::fold', 'opt::cse', 'opt::dce', 'opt::inline', 'opt::algebra', 'std::cxx::fold', 'std::cxx::cse', 'std::cxx::dce', 'std::jit'],
  'rewrite-eqsat': ['std::cxx::saturate', 'opt::saturate', 'std::opt'],
  'rewrite-native': ['opt::fold', 'opt::cse', 'opt::dce', 'std::cxx::fold', 'std::cxx::cse', 'std::cxx::dce'],
  libraries: ['with_grad', 'vjp', 'vmap', 'onnx::export', 'onnx::model', 'tiles::compile', 'std::cxx::saturate', 'rewrite<[…]>'],
  'stage-faults-roots': ['std::opt', 'opt::fold', 'opt::cse', 'opt::dce', 'opt::inline', 'opt::algebra', 'std::cxx::fold', 'std::prl', 'std::cpp'],
  'stage-faults-injected': ['std::opt', 'opt::fold', 'opt::cse', 'opt::dce'],
  'runtime-cost': ['std::opt', 'opt::fold', 'opt::cse', 'with_grad', 'std::cxx::saturate', 'jit::compile']
}

function implementationOf(name) {
  const passes = IMPLEMENTATION_BY_CSV[name] ?? []
  return Object.fromEntries(passes.map((pass) => [pass, IMPLEMENTATION[pass] ?? null]))
}

function implementationNoteOf(name) {
  const passes = IMPLEMENTATION_BY_CSV[name] ?? []
  const unstated = passes.filter((pass) => IMPLEMENTATION[pass] === undefined)
  const parts = []
  if (unstated.length > 0) parts.push(`not found in this tree: ${unstated.join(', ')}`)
  for (const pass of passes) {
    if (IMPLEMENTATION_NOTES[pass]) parts.push(`${pass}: ${IMPLEMENTATION_NOTES[pass]}`)
  }
  return parts.length > 0 ? parts.join('; ') : null
}

// ---------------------------------------------------------------- writing

// The second batch's timing plan for the reference columns (D-1202-056, D-1202-064): what will be
// timed, in which language the program frames it, and how often. **No number here is a reading**: it
// exists so a reader of the meta knows what the empty cells wait for, and so the second batch measures
// the thing the caption says it measures. The `tensor` column has no plan: the table carries no tensor
// reference for the A, B and C rows (D-1202-059), and nothing in this tree implements these six
// algorithms in PyTorch or NumPy.
const CROSSLANG_TIMING = {
  state: 'planned, not measured: the reference columns wait for the second batch\'s window',
  framing:
    'each program frames its own algorithm with its own language\'s high-resolution clock, inside the process: the timed interval is the algorithm body the manifest names, and import, argument parsing and printing are outside it. It is neither a stopwatch outside the process nor the whole process',
  interleaving:
    'the languages run round-robin over the same programs inside one quiet window, so a load change cannot favour one of them',
  programs:
    'benchmarks/rq1/crosslang/manifest.toml, the entries whose source has the language the column names',
  columns: {
    cpython: {
      timer: 'time.perf_counter_ns()',
      framed: 'the benchmark\'s own algorithm body',
      reps: '1 discarded run, then 5 timed; the column takes the median'
    },
    node: {
      timer: 'process.hrtime.bigint()',
      framed: 'the benchmark\'s own algorithm body, after V8 has warmed',
      reps: '1 discarded run (the warm-up), then 5 timed; the column takes the median',
      gap: 'the manifest entries with `lang = "node"` are the AWFY four only: the CLBG programs have no published Node implementation (`benchmarks/rq1/crosslang/README.md:34-39`)'
    },
    gxx: {
      timer: 'std::chrono::steady_clock',
      framed: 'the benchmark\'s own algorithm body, the compile (`g++ -O2`) being before the timed segment',
      reps: '1 discarded run, then 5 timed; the column takes the median'
    },
    tensor: 'no reading is planned: the table carries no tensor reference for the A, B and C rows, and the baselines under `benchmarks/baselines/` are training and inference runners, not these six algorithms'
  }
}

function buildMeta(name, family, produced, options) {
  const tree = git(['rev-parse', 'HEAD'])
  const dirty = git(['status', '--porcelain', '-u', 'normal']).split('\n').filter(Boolean).length
  return {
    csv: `${name}.csv`,
    columns: family.columns,
    rows: produced.rows.length,
    placeholders: family.placeholders ?? null,
    paper: family.paper,
    // The four pieces the contract asks to travel with every file, in the order it asks for them.
    tree: tree ? { sha: tree, dirty_files: dirty } : { read: false, why: 'git could not read the tree' },
    binary: options.camel && fs.existsSync(options.camel)
      ? { path: options.camel, sha256: sha256Of(options.camel) }
      : { read: false, why: 'no binary was named with --camel, so no build is claimed' },
    columns_from: produced.columnsFrom,
    // What the reference columns' empty cells wait for, when a plan exists for them (no numbers).
    crosslang_timing: produced.crosslangTiming ?? null,
    backend_and_tier: { backends: options.backends, tier: options.tier },
    machine_and_window: {
      host: os.hostname(),
      platform: `${os.platform()} ${os.release()}`,
      logical_cpus: os.cpus().length,
      load_1m: os.loadavg()[0] || 0,
      window: options.window
    },
    timing: 'program-internal only: every time cell is copied from a reading the program took inside itself; this script starts no clock',
    // The pass each reading goes through, and which set answers that name, pass by pass: a reading of
    // "the optimizer" is two different programs depending on the answer.
    implementation: implementationOf(name),
    implementation_note: implementationNoteOf(name),
    unreadable: produced.unreadable,
    inputs: produced.inputs.filter(Boolean),
    generated_at: new Date().toISOString()
  }
}

function writeOne(name, family, produced, options) {
  const csvFile = path.join(options.out, `${name}.csv`)
  const metaFile = path.join(options.out, `${name}.meta.json`)
  fs.writeFileSync(csvFile, csvText(family.columns, produced.rows), 'utf8')
  fs.writeFileSync(metaFile, `${JSON.stringify(buildMeta(name, family, produced, options), null, 2)}\n`, 'utf8')
  const empty = produced.rows.reduce(
    (sum, row) => sum + family.columns.filter((column) => !row[column]).length,
    0
  )
  process.stdout.write(
    `wrote ${name}.csv rows=${produced.rows.length} columns=${family.columns.length} empty_cells=${empty}\n`
  )
}

function runtimeCostFamily(options) {
  const reading = readReading(options.runtimeCost)
  return {
    rows: reading
      ? reading.rows.map((row) => Object.fromEntries(RUNTIME_COST.columns.map((column) => [column, cell(reading, row, column)])))
      : RUNTIME_COST.rows.map((row) => ({ ...row })),
    inputs: [options.runtimeCost],
    columnsFrom: reading ? { value: 'the long table handed in with --runtime-cost', unit: 'as handed in' } : {},
    unreadable: reading
      ? {}
      : { value: 'no runtime-cost reading was handed in, so every value is empty until a measuring window fills it' }
  }
}

function main() {
  const argv = process.argv.slice(2)
  const wanted = argv[0] && !argv[0].startsWith('--') ? argv[0] : ''
  const out = path.resolve(argValue(argv, '--out', path.join(os.tmpdir(), 'camel-paper-data')))
  const options = {
    out,
    camel: argValue(argv, '--camel'),
    window: argValue(argv, '--window'),
    tier: argValue(argv, '--tier', 'fast'),
    backends: argValue(argv, '--backends'),
    matrixBench: argValue(argv, '--matrix-bench', path.join(ROOT, 'benchmarks', 'rq1', 'matrix', 'matrix-bench.csv')),
    ablation: argValue(argv, '--ablation', path.join(ROOT, 'benchmarks', 'rq2', 'matrix.csv')),
    w8: argValue(argv, '--w8', path.join(ROOT, 'benchmarks', 'cc', 'paper-data', 'w8-field-equality.csv')),
    rewriteQuality: argValue(argv, '--rewrite-quality', path.join(ROOT, 'internal', 'reports', 'cc-eval-prelim', '2026-11-28', 'B-rewrite-quality.csv')),
    libraries: argValue(argv, '--libraries', path.join(ROOT, 'internal', 'reports', 'cc-eval-prelim', '2026-11-28', 'A-libraries.csv')),
    stageFaults: argValue(argv, '--stage-faults', path.join(ROOT, 'internal', 'reports', 'cc-eval-prelim', '2026-11-28', 'C-stage-faults.csv')),
    runtimeCost: argValue(argv, '--runtime-cost'),
    sizeSweep: argValue(argv, '--size-sweep')
  }

  const families = new Map(CONTRACT.csvs.map((family) => [family.name, family]))
  families.set(RUNTIME_COST.name, RUNTIME_COST)

  if (!wanted) exit2(`name a subcommand: ${[...families.keys(), 'all'].join(', ')}`)
  fs.mkdirSync(out, { recursive: true })

  if (wanted === 'all') {
    for (const [name, family] of families) {
      const produced = name === RUNTIME_COST.name ? runtimeCostFamily(options) : GENERATORS[name](options)
      writeOne(name, family, produced, options)
    }
    return
  }

  const family = families.get(wanted)
  if (!family) exit2(`no such subcommand: ${wanted}`)
  const produced = wanted === RUNTIME_COST.name ? runtimeCostFamily(options) : GENERATORS[wanted](options)
  writeOne(wanted, family, produced, options)
}

main()