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
//     the number is read from the profile build's phase timing (`--time-phases`), and the profile
//     build carries the same optimisation parameters as the Release build. When the phase file has
//     no row for the stage, the cell is empty -- the rule of this directory: a column with no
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
    if (process.platform !== 'win32') {
        try {
            return (Number(fs.readFileSync('/proc/loadavg', 'utf8').split(' ')[0]) * 100).toFixed(1)
        } catch {
            return ''
        }
    }
    const ps = spawnSync('powershell', ['-NoProfile', '-Command', '(Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average'], { encoding: 'utf8' })
    return ps.status === 0 ? Number(String(ps.stdout).trim()).toFixed(1) : ''
}

function runCamel(camel, argv, limitSec) {
    const started = Date.now()
    const r = spawnSync(camel, argv, { encoding: 'utf8', cwd: root, timeout: limitSec * 1000, maxBuffer: 256 * 1024 * 1024 })
    return { exit: r.status ?? 1, wallMs: Date.now() - started, stdout: String(r.stdout || ''), stderr: String(r.stderr || '') }
}

// The stage's own duration from a `--time-phases` file: the phase whose name carries `saturate`,
// in seconds. Unknown shape or no such row answers `''` -- never a guess.
function saturationSeconds(phaseFile) {
    try {
        const text = fs.readFileSync(phaseFile, 'utf8')
        let data
        try {
            data = JSON.parse(text)
        } catch {
            const line = text.split('\n').find((l) => /saturat/i.test(l))
            if (!line) return ''
            const m = /([0-9]+(?:\.[0-9]+)?)\s*(ms|s)\b/.exec(line)
            if (!m) return ''
            return Number(m[1]) / (m[2] === 'ms' ? 1000 : 1)
        }
        const rows = Array.isArray(data) ? data : Array.isArray(data.phases) ? data.phases : []
        // A pass phase carries the pass's name in `detail` and `pass` in `name`, so both are read.
        const row = rows.find((r) => r && /saturat/i.test(`${r.name || ''} ${r.detail || ''} ${r.pass || ''} ${r.stage || ''}`))
        if (!row) return ''
        // The profile build's phase file carries each phase's own wall time in nanoseconds.
        const value =
            row.seconds ?? row.s ??
            (row.wall_ns !== undefined ? Number(row.wall_ns) / 1e9
                : row.ms !== undefined ? Number(row.ms) / 1000
                : row.elapsed_ms !== undefined ? Number(row.elapsed_ms) / 1000
                : undefined)
        return value === undefined ? '' : Number(value)
    } catch {
        return ''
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
const saturation = sat.exit === 0 ? saturationSeconds(phaseFile) : ''
rows.push({ item: 'time_saturation', value: saturation, unit: 's', status: sat.exit === 0 ? 'ok' : 'refused', load: loadPercent(), note: saturation === '' ? 'phase file has no saturation row' : `pipeline std::cxx::saturate` })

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