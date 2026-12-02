// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The rewrite reading of the runtime-cost table: `time_greedy`, `time_eqsat` and `time_saturation`
// for one programme, from the two instruments the readings page names.
//
// What each number is (and is not):
//
//   - `time_greedy` and `time_eqsat` are `time::timed` spans *inside* the programme, once per
//     pipeline (`std::opt`, and `std::cxx::saturate` with extraction), over the optimized program's work
//     segment: one differentiated evaluation of the rewritten function. The rewrite itself is in
//     front of the run, so the two numbers compare what the two optimized programs cost to run, not
//     what rewriting them cost.
//   - `time_saturation` (seconds, the paper's `saturation_s`) is the saturation stage's own
//     duration. A programme's `main` runs after the rewrite, so no in-program span can frame it;
//     the number is read from the profile build's phase timing (`--time-phases`) -- the row whose
//     `name` is `pass` and whose `detail` is `std::cxx::saturate`, at depth 0, taken as that row's
//     own `wall_ns`. It is **not** a wall clock this script read around a child, and the row it came
//     from travels in the CSV's `note` column so the number can be checked against the phase file.
//     The profile build carries the same optimisation parameters as the Release build. When the
//     phase file has no such row, the cell is empty -- the rule of this directory: a column with no
//     reading is empty, never guessed.
//
// `eqsat` here means saturation plus extraction: `std::cxx::saturate` leaves every value with its
// several writings, and `rewrite::extract` chooses one per value by a cost. The library's
// `opt::saturate` is the same pair in one call, so "eqsat" and the table's "saturate" are one
// mechanism, not two.
//
//   node benchmarks/cc/paper-data/rewrite-eqsat.mjs --camel <profile-build-camel> --out <csv>
//   node benchmarks/cc/paper-data/rewrite-eqsat.mjs --smoke
//
// The window is the caller's; the CPU% before each run is recorded beside the numbers.

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..', '..')

function parseArgs(argv) {
    const args = { camel: '', out: '', pass: 'std::nvm', timeout: 300, smoke: false }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--camel') args.camel = argv[++i]
        else if (arg === '--out') args.out = argv[++i]
        else if (arg === '--pass') args.pass = argv[++i]
        else if (arg === '--timeout') args.timeout = Number(argv[++i])
        else if (arg === '--smoke') args.smoke = true
        else throw new Error(`rewrite-eqsat: unknown argument ${arg}`)
    }
    return args
}

function camelBinary(given) {
    if (given) return given
    const home = process.env.CAMEL_HOME
    const names = process.platform === 'win32' ? ['camel.exe', 'camel'] : ['camel']
    if (home) for (const n of names) if (fs.existsSync(path.join(home, 'bin', n))) return path.join(home, 'bin', n)
    for (const n of names) if (fs.existsSync(path.join(root, 'out', 'latest', 'bin', n))) return path.join(root, 'out', 'latest', 'bin', n)
    throw new Error('rewrite-eqsat: no binary; pass --camel <path> or set CAMEL_HOME')
}

function loadPercent() {
    // Windows: deliberately empty. The gauge that used to live here was one
    // `Get-CimInstance Win32_Processor` per repetition -- the metric that once made a clean window
    // read 66 % / 94 % by driving WmiPrvSE itself, and 84 spawns of `powershell` slow the sweep by
    // ~1.2 s per row. The window's load is the caller's gate reading; `load_pct` is left blank and
    // the page says so, rather than publishing a number taken with an instrument that perturbs what
    // it measures.
    return ''
}

function runCamel(camel, argv, limitSec) {
    const started = Date.now()
    const r = spawnSync(camel, argv, { encoding: 'utf8', cwd: root, timeout: limitSec * 1000, maxBuffer: 256 * 1024 * 1024 })
    return { exit: r.status ?? 1, wallMs: Date.now() - started, stdout: String(r.stdout || ''), stderr: String(r.stderr || '') }
}

// The saturation stage's own duration, from a `--time-phases` file, in seconds, **and the row it was
// read from** so the number can be checked against the file rather than taken on trust.
//
// The row is named exactly: `name === 'pass'` and `detail === 'std::cxx::saturate'`, at `depth === 0`.
// A looser test ("some phase whose name mentions saturate") would also match the library's
// `opt::saturate`, a nested row of the same pass, or a `compile` row that happens to carry the word,
// and each of those is a different quantity that would land in the same cell and look like the one
// the paper names. When the named row is absent the answer is `''` -- never a guess, and never the
// wall time of the run.
const SATURATING_PASS = 'std::cxx::saturate'

function saturationReading(phaseFile) {
    try {
        const data = JSON.parse(fs.readFileSync(phaseFile, 'utf8'))
        const rows = Array.isArray(data) ? data : Array.isArray(data.phases) ? data.phases : []
        const row = rows.find(
            (r) => r && r.name === 'pass' && r.detail === SATURATING_PASS && (r.depth === undefined || r.depth === 0)
        )
        if (!row) return { seconds: '', line: `no row name=pass detail=${SATURATING_PASS} depth=0 in ${path.basename(phaseFile)}` }
        // The phase file carries each phase's own wall time in nanoseconds; anything else in that
        // field would be a different quantity and is refused rather than converted.
        if (row.wall_ns === undefined) {
            return { seconds: '', line: `row name=pass detail=${SATURATING_PASS} carries no wall_ns` }
        }
        return {
            seconds: Number(row.wall_ns) / 1e9,
            line: `name=pass detail=${SATURATING_PASS} depth=${row.depth ?? 0} wall_ns=${row.wall_ns}`,
        }
    } catch {
        return { seconds: '', line: `no readable phase file at ${path.basename(phaseFile)}` }
    }
}

const args = parseArgs(process.argv.slice(2))
const camel = camelBinary(args.camel)
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'rewrite-eqsat-'))
const rows = []

function spanLine(stdout, pattern) {
    const m = new RegExp(`${pattern} seconds=([0-9.eE+-]+)`).exec(stdout)
    return m ? Number(m[1]) : ''
}

// The same programme, two pipelines: the rewrite in front of the run is what the two readings
// differ in, and the span inside the programme is the same work segment in both.
const program = path.join(here, 'rewrite-timed.cml')
// The eqsat pipeline is saturation *and* extraction: a runner refuses a program whose values have
// several writings, and `rewrite::extract` is the pass that chooses one writing per value.
for (const [item, pipeline] of [
    ['time_greedy', ['std::opt']],
    ['time_eqsat', ['std::cxx::saturate', 'rewrite::extract', 'cost=rules::nodes']],
]) {
    const load = loadPercent()
    const pass = pipeline.join(' ')
    const r = runCamel(camel, [program, ...pipeline, args.pass], args.timeout)
    const seconds = r.exit === 0 ? spanLine(r.stdout, 'REWRITE-WORK') : ''
    rows.push({ item, value: seconds, unit: 's', status: r.exit === 0 ? 'ok' : 'refused', load, note: r.exit === 0 ? `pipeline ${pass}` : `exit ${r.exit}` })
    if (r.exit !== 0) console.error(`  ${item}: ${String(r.stderr).trim().split('\n').slice(-2).join(' / ')}`)
}

// The saturation's own duration, from the profile build's phase timing: the same rewrite the eqsat
// pipeline runs, with the phase file turned on. The phase flag is a run option, so it stands before
// the target file; the extraction and the drop after the passes are there because a runner refuses a
// program whose values have several writings.
const phaseFile = path.join(scratch, 'saturate-phases.json')
const sat = runCamel(camel, [`--time-phases=${phaseFile}`, program, 'std::cxx::saturate', 'rewrite::extract', 'cost=rules::nodes', 'std::nop'], args.timeout)
if (sat.exit !== 0) console.error(`  time_saturation (exit ${sat.exit}): ${String(sat.stderr).trim().split('\n').slice(-2).join(' / ')}`)
if (args.smoke) {
    const size = fs.existsSync(phaseFile) ? fs.statSync(phaseFile).size : -1
    const text = size > 0 ? fs.readFileSync(phaseFile, 'utf8') : ''
    let names = []
    try {
        const data = JSON.parse(text)
        names = (data.phases || []).map((p) => `${p.name}/${p.detail || '-'}`)
    } catch {
        names = text.split('\n').filter((l) => /saturat/i.test(l)).slice(0, 4)
    }
    console.log(`PHASE-FILE ${size}B n=${names.length} passes=${names.filter((n) => n.includes('::')).join(' ')}`)
}
const saturation = sat.exit === 0 ? saturationReading(phaseFile) : { seconds: '', line: `the saturating run exited ${sat.exit}, so no phase file was written` }
rows.push({
    item: 'time_saturation',
    value: saturation.seconds,
    unit: 's',
    status: sat.exit === 0 ? 'ok' : 'refused',
    load: loadPercent(),
    // The provenance travels in the row, in this order: where the number comes from (the profile
    // build's phase timeline, not a wall clock), then the row it was read from, verbatim.
    note:
        'profile phase, not a wall clock (取 profile 相位、非墙钟): ' +
        (saturation.seconds === '' ? saturation.line : `${saturation.line} (from --time-phases of the saturating run)`),
})

for (const row of rows) {
    const value = row.value === '' ? '' : Number(row.value).toPrecision(6)
    console.log(`REWRITE ${row.item},${value},${row.unit},${row.status},${row.load},${row.note}`)
}

const header = 'item,value,unit,status,load_pct,note'
const csv = [header, ...rows.map((r) => [r.item, r.value === '' ? '' : Number(r.value).toPrecision(6), r.unit, r.status, r.load, r.note].join(','))].join('\n')
if (args.out) {
    fs.mkdirSync(path.dirname(path.resolve(args.out)), { recursive: true })
    fs.writeFileSync(args.out, csv + '\n', 'utf8')
    console.log(`rewrite-eqsat: ${rows.length} row(s) -> ${args.out}`)
} else {
    console.log('rewrite-eqsat: (no --out; nothing written)')
}