// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The differential check of the E8 commit programme: two ways of reading the same commit's cost,
// run on the same binary, at the same size, in the same window, and compared value by value.
//
// The two programmes are the two forms of one question:
//
//   - `benchmarks/e8-commit/gen_e8_commit.mjs` (the direct form) opens the draft, makes the edit
//     and adds the constant OUTSIDE the span, and times `commit` alone (`E8-COMMIT`);
//   - `benchmarks/cc/paper-data/e8-commit-gen.mjs` (the differential form) puts the whole edit
//     INSIDE two spans that end differently -- `E8-A` commits, `E8-B` aborts -- so the commit's own
//     work is `A - B`: the draft and the edit are in both spans and cancel.
//
// The two forms must agree. That is what this script checks, and it is the reason the differential
// form may be used for the curve: an instrument built by subtraction is only worth its subtraction
// once it has been shown to reproduce the direct reading. What is compared:
//
//   - the target's node count (`E8-SIZE ... nodes=`), which must be equal -- the two programmes must
//     be about the same graph before their clocks mean anything;
//   - the commit's cost: the median `E8-COMMIT` of the direct form against `median(A) - median(B)`
//     of the differential form, on the same binary and the same sizes, after dropping each form's
//     first repetition (it pays for code and caches).
//
// A row is `ok` when the node counts are equal and the two costs differ by no more than the
// tolerance; `structure-mismatch` and `over-tolerance` say which of the two failed, and `refused`
// says a run did not finish. The tolerance is wide on purpose: these are single spans on a shared
// machine, and the check is asking "is it the same quantity", not "is it the same nanosecond".
//
//   node benchmarks/cc/paper-data/e8-commit-diff.mjs --camel <camel.exe> --sizes 100,1000
//   node benchmarks/cc/paper-data/e8-commit-diff.mjs --smoke      # size 100, three repetitions
//
// The clock read is never the process's: each cost is the programme's own `time::timed` span, and
// the wall is recorded beside it only as context.

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const directGen = path.resolve(here, '..', '..', 'e8-commit', 'gen_e8_commit.mjs')
const differentialGen = path.join(here, 'e8-commit-gen.mjs')

function parseArgs(argv) {
    const args = {
        camel: '',
        sizes: '100,1000,10000',
        reps: 5,
        pass: 'std::nvm',
        tier: 'tiered',
        tolerance: 0.25,
        out: '',
        smoke: false,
    }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--camel') args.camel = argv[++i]
        else if (arg === '--sizes') args.sizes = argv[++i]
        else if (arg === '--reps') args.reps = Number(argv[++i])
        else if (arg === '--pass') args.pass = argv[++i]
        else if (arg === '--tier') args.tier = argv[++i]
        else if (arg === '--tolerance') args.tolerance = Number(argv[++i])
        else if (arg === '--out') args.out = argv[++i]
        else if (arg === '--smoke') args.smoke = true
        else throw new Error(`e8-commit-diff: unknown argument ${arg}`)
    }
    if (args.smoke) {
        args.sizes = '100'
        args.reps = Math.min(args.reps, 3)
    }
    args.sizeList = args.sizes
        .split(',')
        .map((s) => Number(s.trim()))
        .filter((n) => Number.isInteger(n) && n >= 2)
    if (args.sizeList.length === 0) throw new Error('e8-commit-diff: --sizes names no size')
    if (!Number.isInteger(args.reps) || args.reps < 3) {
        throw new Error('e8-commit-diff: --reps must be at least 3 (both forms drop the first repetition)')
    }
    if (!(args.tolerance > 0)) throw new Error('e8-commit-diff: --tolerance must be positive')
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
    throw new Error('e8-commit-diff: no binary; pass --camel <path> or set CAMEL_HOME')
}

function median(values) {
    const s = [...values].sort((a, b) => a - b)
    const n = s.length
    return n % 2 === 1 ? s[(n - 1) / 2] : (s[n / 2 - 1] + s[n / 2]) / 2
}

function runProgram(camel, program, tier, pass) {
    const started = process.hrtime.bigint()
    const run = spawnSync(camel, ['--commit-check', tier, program, pass], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
    const wallMs = Number(process.hrtime.bigint() - started) / 1e6
    const spans = { A: [], B: [], COMMIT: [], SIZE: null, DONE: null }
    for (const line of String(run.stdout || '').split('\n')) {
        const ab = /^E8-([AB]) rep=(\d+) ns=([0-9.eE+-]+)/.exec(line)
        if (ab) {
            spans[ab[1]].push(Math.round(Number(ab[3])))
            continue
        }
        const commit = /^E8-COMMIT rep=(\d+) seconds=([0-9.eE+-]+)/.exec(line)
        if (commit) {
            spans.COMMIT.push(Math.round(Number(commit[2]) * 1e9))
            continue
        }
        const size = /^E8-SIZE\b.*\bnodes=(\d+)/.exec(line)
        if (size) spans.SIZE = Number(size[1])
        if (/^E8-DONE/.test(line)) spans.DONE = line.trim()
    }
    return { exit: run.status, wallMs, spans, stderr: String(run.stderr || '') }
}

function generate(script, size, reps, out) {
    const run = spawnSync(process.execPath, [script, '--nodes', String(size), '--reps', String(reps), '--out', out], {
        encoding: 'utf8',
    })
    if (run.status !== 0) {
        throw new Error(`e8-commit-diff: generator ${path.basename(script)} failed at size ${size}: ${String(run.stderr || '').trim()}`)
    }
}

const args = parseArgs(process.argv.slice(2))
const camel = camelBinary(args.camel)
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'e8-commit-diff-'))
const rows = []

for (const size of args.sizeList) {
    const directDir = path.join(scratch, `direct-${size}`)
    const diffDir = path.join(scratch, `differential-${size}`)
    generate(directGen, size, args.reps, directDir)
    generate(differentialGen, size, args.reps, diffDir)

    const direct = runProgram(camel, path.join(directDir, 'e8_commit.cml'), args.tier, args.pass)
    const differential = runProgram(camel, path.join(diffDir, 'e8_commit.cml'), args.tier, args.pass)

    const afterFirst = (list) => (list.length > 1 ? list.slice(1) : [])
    const directCost = afterFirst(direct.spans.COMMIT)
    const a = afterFirst(differential.spans.A)
    const b = afterFirst(differential.spans.B)

    const row = {
        size,
        status: 'ok',
        nodes_direct: direct.spans.SIZE === null ? '' : direct.spans.SIZE,
        nodes_differential: differential.spans.SIZE === null ? '' : differential.spans.SIZE,
        reps: Math.min(direct.spans.COMMIT.length, differential.spans.A.length),
        direct_ns: directCost.length ? Math.round(median(directCost)) : '',
        a_median_ns: a.length ? Math.round(median(a)) : '',
        b_median_ns: b.length ? Math.round(median(b)) : '',
        differential_ns: a.length && b.length ? Math.round(median(a) - median(b)) : '',
        rel: '',
        wall_s: (direct.wallMs / 1000).toFixed(2) + '/' + (differential.wallMs / 1000).toFixed(2),
    }

    if (direct.exit !== 0 || differential.exit !== 0) {
        row.status = 'refused'
    } else if (row.nodes_direct === '' || row.nodes_differential === '' || row.nodes_direct !== row.nodes_differential) {
        row.status = 'structure-mismatch'
    } else if (row.direct_ns === '' || row.differential_ns === '') {
        row.status = 'refused'
    } else {
        const rel = (row.differential_ns - row.direct_ns) / row.direct_ns
        row.rel = rel.toFixed(4)
        if (Math.abs(rel) > args.tolerance) row.status = 'over-tolerance'
    }

    rows.push(row)
    const cells = [row.size, row.status, row.nodes_direct, row.nodes_differential, row.reps, row.direct_ns, row.a_median_ns, row.b_median_ns, row.differential_ns, row.rel, row.wall_s]
    console.log(`E8-DIFF ${cells.join(',')}`)
    if (row.status === 'refused') {
        const why = direct.exit !== 0 ? direct.stderr : differential.stderr
        if (why) console.error(`  (size ${size}) ${String(why).trim().split('\n').slice(-2).join(' / ')}`)
    }
}

const header = 'size,status,nodes_direct,nodes_differential,reps,direct_ns,a_median_ns,b_median_ns,differential_ns,rel,wall_s'
const csv = [header, ...rows.map((r) => [r.size, r.status, r.nodes_direct, r.nodes_differential, r.reps, r.direct_ns, r.a_median_ns, r.b_median_ns, r.differential_ns, r.rel, r.wall_s].join(','))].join('\n')
if (args.out) {
    fs.mkdirSync(path.dirname(path.resolve(args.out)), { recursive: true })
    fs.writeFileSync(args.out, csv + '\n', 'utf8')
    console.log(`e8-commit-diff: ${rows.length} row(s) -> ${args.out}`)
} else {
    console.log('e8-commit-diff: (no --out; nothing written)')
}

const bad = rows.filter((r) => r.status !== 'ok')
if (bad.length) {
    console.error(`e8-commit-diff: ${bad.length} row(s) not ok: ${bad.map((r) => `${r.size}:${r.status}`).join(', ')}`)
    process.exit(1)
}
console.log('e8-commit-diff: the two forms agree on every size')