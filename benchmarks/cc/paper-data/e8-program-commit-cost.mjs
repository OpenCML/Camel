// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The commit cost of a program-level commit, read on one binary in one window: the program generated
// by `e8-program-commit-gen.mjs` times two spans per repetition, `E8P-A` (open -> edit every graph ->
// commit) and `E8P-B` (open -> edit every graph -> abandon). The cost of the commit's own work is
// `A - B`: the draft and the edits are in both spans, so what the difference holds is checking and
// encoding a commit whose object is the whole program.
//
// The same binary is run twice per size, because the cost depends on which checks a commit asks:
//
//   - `--commit-check tiered` (the default) asks the graphs the commit re-encoded, and only the
//     questions their edits owe;
//   - `--commit-check all` asks every graph of the published program all six questions.
//
// So per size there are two lines, one per tier, and each line is a median: `A` and `B` are medians of
// the repetitions after the first (the first pays for code and caches), and the cost is the difference
// of the two medians. A line with no readings is printed with empty cells, never a guess (the rule of
// this directory: `README.md`).
//
// Each line also carries what the commit's object was, read from the program's own counts: `graphs`,
// `nodes` (their nodes together), `functions` and `calls` the program was written from, and `edits`
// (the graphs one commit edited). Those are the numbers that say the object was the program.
//
// The CSV keeps the readings a median was taken from beside it, so the median can be checked by hand:
// `costs_ns` is one `A_i - B_i` per repetition after the warm-up, and `a_raw` / `b_raw` are the two
// spans those came from. `cost_ns` stays `median(A) - median(B)` -- it is not the mean of `costs_ns`,
// and a reader who wants a per-pair median takes it from `costs_ns`.
//
//   node benchmarks/cc/paper-data/e8-program-commit-cost.mjs --camel <camel.exe> --sizes 100,1000
//   node benchmarks/cc/paper-data/e8-program-commit-cost.mjs --smoke          # one size, two repetitions
//
// The window is the caller's: this driver records the load it saw before each run beside the numbers,
// and reads no clock around the child for the reading (the spans are the program's own).

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))

function parseArgs(argv) {
    const args = {
        camel: '',
        sizes: '100,1000,10000,100000,1000000',
        reps: 5,
        pass: 'std::nvm',
        out: '',
        smoke: false,
    }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--camel') args.camel = argv[++i]
        else if (arg === '--sizes') args.sizes = argv[++i]
        else if (arg === '--reps') args.reps = Number(argv[++i])
        else if (arg === '--pass') args.pass = argv[++i]
        else if (arg === '--out') args.out = argv[++i]
        else if (arg === '--smoke') args.smoke = true
        else throw new Error(`e8-program-commit-cost: unknown argument ${arg}`)
    }
    if (args.smoke) {
        args.sizes = '100'
        args.reps = Math.min(args.reps, 2)
    }
    args.sizeList = args.sizes
        .split(',')
        .map((s) => Number(s.trim()))
        .filter((n) => Number.isInteger(n) && n >= 2)
    if (args.sizeList.length === 0) throw new Error('e8-program-commit-cost: --sizes names no size')
    if (!Number.isInteger(args.reps) || args.reps < 2) {
        throw new Error('e8-program-commit-cost: --reps must be at least 2 (the first repetition is the warm-up)')
    }
    return args
}

function camelBinary(given) {
    if (given) return given
    const home = process.env.CAMEL_HOME
    if (home) {
        for (const candidate of [
            path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel'),
            path.join(home, 'bin', 'camel'),
        ]) {
            if (fs.existsSync(candidate)) return candidate
        }
    }
    const local = path.resolve(here, '..', '..', '..', 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
    if (fs.existsSync(local)) return local
    throw new Error('e8-program-commit-cost: no binary; pass --camel <path> or set CAMEL_HOME')
}

function median(values) {
    const s = [...values].sort((a, b) => a - b)
    const n = s.length
    return n % 2 === 1 ? s[(n - 1) / 2] : (s[n / 2 - 1] + s[n / 2]) / 2
}

function loadPercent() {
    // Windows: deliberately empty, for the reason `e8-commit-cost.mjs` states at length -- the gauge
    // that used to live here drove WmiPrvSE itself and read a clean window as 66 % / 94 %, and one
    // `powershell` per repetition slows the sweep down. The window's load is the caller's gate
    // reading; `load_pct` stays blank and the page says so, rather than publishing a number taken
    // with an instrument that perturbs what it measures.
    return ''
}

function countsOf(stdout) {
    const counts = { steps: '', functions: '', calls: '', graphs: '', nodes: '', edits: '' }
    for (const line of stdout.split('\n')) {
        const size = /^E8P-SIZE steps=(\d+) functions=(\d+) calls=(\d+) graphs=(\d+) nodes=(\d+)/.exec(line)
        if (size) {
            counts.steps = Number(size[1])
            counts.functions = Number(size[2])
            counts.calls = Number(size[3])
            counts.graphs = Number(size[4])
            counts.nodes = Number(size[5])
            continue
        }
        const edited = /^E8P-(?:COMMITTED|NOT-EDITED) edited=(\d+)/.exec(line)
        if (edited) {
            counts.edits = Number(edited[1])
            continue
        }
    }
    return counts
}

function runOnce(camel, program, tier, pass) {
    const args = ['--commit-check', tier, program, pass]
    const load = loadPercent()
    const started = process.hrtime.bigint()
    const run = spawnSync(camel, args, { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
    const wallMs = Number(process.hrtime.bigint() - started) / 1e6
    const spans = { A: [], B: [] }
    const stdout = String(run.stdout || '')
    for (const line of stdout.split('\n')) {
        const m = /^E8P-([AB]) rep=(\d+) ns=([0-9.eE+-]+)/.exec(line)
        if (m) spans[m[1]].push(Math.round(Number(m[3])))
    }
    return { tier, exit: run.status, load, wallMs, spans, counts: countsOf(stdout), stderr: String(run.stderr || '') }
}

const args = parseArgs(process.argv.slice(2))
const camel = camelBinary(args.camel)
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'e8-program-commit-cost-'))
const rows = []
for (const size of args.sizeList) {
    const dir = path.join(scratch, `e8p-${size}`)
    spawnSync(process.execPath, [path.join(here, 'e8-program-commit-gen.mjs'), '--nodes', String(size), '--reps', String(args.reps), '--out', dir], {
        stdio: 'inherit',
    })
    const program = path.join(dir, 'e8_program_commit.cml')
    for (const tier of ['tiered', 'all']) {
        const run = runOnce(camel, program, tier, args.pass)
        const afterFirst = (list) => (list.length > 1 ? list.slice(1) : [])
        const a = afterFirst(run.spans.A)
        const b = afterFirst(run.spans.B)
        const row = {
            size,
            tier,
            status: run.exit === 0 ? 'ok' : 'refused',
            reps: run.spans.A.length,
            graphs: run.counts.graphs,
            nodes: run.counts.nodes,
            functions: run.counts.functions,
            calls: run.counts.calls,
            edits: run.counts.edits,
            a_ns: a.length ? Math.round(median(a)) : '',
            b_ns: b.length ? Math.round(median(b)) : '',
            cost_ns: a.length && b.length ? Math.round(median(a) - median(b)) : '',
            wall_s: (run.wallMs / 1000).toFixed(2),
            load_pct: Number.isFinite(run.load) ? run.load.toFixed(1) : '',
            // The readings the medians were taken from, so the median can be checked by hand: one
            // `A_i - B_i` per repetition after the warm-up, and the two spans they came from. The
            // `cost_ns` column above stays `median(A) - median(B)`; it is not the mean of these.
            costs_ns: (a.length === b.length ? a.map((value, i) => value - b[i]) : []).join('|'),
            a_raw: a.join('|'),
            b_raw: b.join('|'),
        }
        rows.push(row)
        const cells = [
            row.size,
            row.tier,
            row.status,
            row.reps,
            row.graphs,
            row.nodes,
            row.functions,
            row.calls,
            row.edits,
            row.a_ns,
            row.b_ns,
            row.cost_ns,
            row.wall_s,
            row.load_pct,
        ]
        console.log(`E8P-COST ${cells.join(',')}`)
        if (row.status !== 'ok' && run.stderr) console.error(`  (${tier}, size ${size}) ${run.stderr.trim().split('\n').slice(-2).join(' / ')}`)
    }
}

const header =
    'size,tier,status,reps,graphs,nodes,functions,calls,edits,commit_ns,no_edit_ns,commit_cost_ns,wall_s,load_pct,costs_ns,a_raw,b_raw'
const csv = [
    header,
    ...rows.map((r) =>
        [
            r.size,
            r.tier,
            r.status,
            r.reps,
            r.graphs,
            r.nodes,
            r.functions,
            r.calls,
            r.edits,
            r.a_ns,
            r.b_ns,
            r.cost_ns,
            r.wall_s,
            r.load_pct,
            r.costs_ns,
            r.a_raw,
            r.b_raw,
        ].join(','),
    ),
].join('\n')
if (args.out) {
    fs.mkdirSync(path.dirname(path.resolve(args.out)), { recursive: true })
    fs.writeFileSync(path.resolve(args.out), csv + '\n', 'utf8')
    console.log(`e8-program-commit-cost: ${rows.length} row(s) -> ${args.out}`)
} else {
    console.log('e8-program-commit-cost: (no --out; nothing written)')
}