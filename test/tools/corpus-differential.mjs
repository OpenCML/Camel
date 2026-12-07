#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The whole-corpus differential between a reference build and this one: every corpus program is run
// twice and the two runs are compared, so that a change of lowering rests on one reading instead of a
// plan list. `--reference <camel home>` names a build of the lowering being replaced (the one
// the options of which no longer exist here); the candidate is `CAMEL_HOME`.
//
// The point of the two runs is the *program's* output, not the compiler's: both sides execute the
// program (`std::nvm`, deterministic, no timing), stdout is compared byte for byte, and stderr is
// compared as text. `--pass` takes another scheduler for a compile-only reading (`std::nop`).
//
// Every program falls in exactly one bucket, and the four add up to the corpus:
//
//   agree      -- no refusal on either side, the exit codes are the same, and stdout and stderr are
//                 byte-identical;
//   differ     -- no refusal on either side, and something differs: the exit code (a program the
//                 default lowering runs and the SSA lowering does not, or the other way), or the
//                 bytes. The row names the first differing line of stdout and of stderr;
//   refused    -- the SSA side answered the named refusal (`does not handle … yet`, the class the
//                 lowering has no answer for), grouped by class as the corpus shape table groups
//                 them: one row per program, the first refusal it reports;
//   bothFailed -- both sides failed without a refusal: the program does not compile under either
//                 lowering, or the case needs something this sweep does not give it (a variable, a
//                 fixture). Nothing is compared, so it is neither agreement nor disagreement.
//
// Nothing here is pinned. A plan entry that pinned a number would have to be edited every time the
// lowering moves, and this tool is the reading the switch to one lowering is argued from.
//
// Usage:
//   node test/tools/corpus-differential.mjs [--jobs N] [--timeout MS] [--only <substring>]
//                                          [--pass std::nvm] [--out <dir>] [--quiet]
//
// It prints the four counts, checks that they add up to the corpus, and writes `rows.tsv`,
// `mismatches.txt` and `refusals.txt` under `--out` (a temporary directory by default).

import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

// The corpus is the tracked tree, not the directory on disk: a probe file a lane left behind is not
// part of what "the corpus" means, and the count has to be reproducible from the commit alone.
const CORPUS_DIRS = ['test/cases', 'benchmarks', 'src/stdlib']

if (!path.isAbsolute(ROOT) || !path.isAbsolute(camel)) {
    console.error(
        `corpus-differential: refusing to run: ROOT and the camel path must be absolute ` +
            `(ROOT=${ROOT}, camel=${camel})`,
    )
    process.exit(2)
}
if (!fs.existsSync(camel)) {
    console.error(`corpus-differential: no camel at ${camel}; build first or set CAMEL_HOME`)
    process.exit(2)
}

const argv = process.argv.slice(2)
function option(name, fallback) {
    const at = argv.indexOf(name)
    return at === -1 ? fallback : argv[at + 1]
}
const JOBS = Math.max(1, Number(option('--jobs', '8')))
const TIMEOUT = Math.max(1000, Number(option('--timeout', '20000')))
const ONLY = option('--only', '')
const PASS = option('--pass', 'std::nvm')
const QUIET = argv.includes('--quiet')
const REFERENCE = option('--reference', '')
const referenceCamel = REFERENCE
    ? path.join(path.resolve(REFERENCE), 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
    : camel
const OUT = path.resolve(option('--out', fs.mkdtempSync(path.join(os.tmpdir(), 'corpus-diff-'))))
fs.mkdirSync(OUT, { recursive: true })

// The list comes out of git so that the sweep is over the commit, and so that a program added by
// another worktree's checkout cannot arrive in the denominator unnoticed.
function corpus() {
    const listed = spawnSync('git', ['ls-files', '-z', '--', ...CORPUS_DIRS], {
        cwd: ROOT,
        maxBuffer: 256 * 1024 * 1024,
    })
    if (listed.status !== 0) {
        console.error(`corpus-differential: git ls-files failed (${listed.status})`)
        process.exit(2)
    }
    const names = listed.stdout.toString('utf8').split('\0').filter((n) => n.endsWith('.cml'))
    const files = names.map((n) => path.join(ROOT, n)).filter((f) => fs.existsSync(f))
    return ONLY ? files.filter((f) => f.includes(ONLY)) : files
}

function run(args, which = 'candidate') {
    const binary = which === 'reference' ? referenceCamel : camel
    const binaryHome = which === 'reference' && REFERENCE ? path.resolve(REFERENCE) : home
    return new Promise((resolve) => {
        const child = spawn(binary, args, {
            cwd: ROOT,
            env: { ...process.env, CAMEL_HOME: binaryHome },
            stdio: ['ignore', 'pipe', 'pipe'],
        })
        const out = []
        const err = []
        let timer = null
        const finish = (rc, timedOut) => {
            if (timer) clearTimeout(timer)
            timer = null
            resolve({ rc, timedOut, stdout: Buffer.concat(out), stderr: Buffer.concat(err) })
        }
        child.stdout.on('data', (d) => out.push(d))
        child.stderr.on('data', (d) => err.push(d))
        timer = setTimeout(() => {
            child.kill('SIGKILL')
            finish(124, true)
        }, TIMEOUT)
        child.on('error', () => finish(-1, false))
        child.on('close', (code, signal) => {
            if (timer === null) return // the timeout already answered this run
            finish(signal ? 128 : code, false)
        })
    })
}

// The refusal the SSA side answered, if any: the class as the diagnostic prints it (`does not
// handle <class> yet: <construct>`) is what the corpus table groups by.
const REFUSAL = /does not handle (.*?) yet: ([^\n]*)/
function refusalOf(stderr) {
    const text = stderr.toString('utf8')
    if (!text.includes('SemanticDiag::LoweringNotImplemented')) return null
    const found = REFUSAL.exec(text)
    return found ? { cls: found[1], where: found[2] } : { cls: '(unnamed)', where: '' }
}

// The first line that differs, 1-based, with both sides quoted: a byte difference inside one line is
// what a reader has to see, so the line is shown whole rather than diffed further.
function firstDifferingLine(a, b) {
    const la = a.toString('utf8').split('\n')
    const lb = b.toString('utf8').split('\n')
    const n = Math.max(la.length, lb.length)
    for (let i = 0; i < n; ++i) {
        const x = i < la.length ? la[i] : '<absent>'
        const y = i < lb.length ? lb[i] : '<absent>'
        if (x !== y) return { line: i + 1, a: x, b: y }
    }
    return null
}

function oneLine(text) {
    return String(text).replace(/\r/g, '\\r').replace(/\t/g, '\\t')
}

async function main() {
    const files = corpus()
    if (!QUIET) {
        console.log(`corpus-differential: ${files.length} program(s) under ${CORPUS_DIRS.join(', ')}`)
        console.log(`  camel  ${camel}`)
        console.log(`  pass   ${PASS}   jobs ${JOBS}   timeout ${TIMEOUT} ms   out ${OUT}`)
    }
    const rows = new Array(files.length)
    let next = 0
    const started = Date.now()
    async function worker() {
        for (;;) {
            const i = next++
            if (i >= files.length) return
            const file = files[i]
            const rel = path.relative(ROOT, file).split(path.sep).join('/')
            const d = await run([file, PASS], 'reference')
            const s = await run(REFERENCE ? [file, PASS] : ['--lowering', 'ssa', file, PASS])
            const outSame = d.stdout.equals(s.stdout)
            const errSame = d.stderr.equals(s.stderr)
            const refusal = refusalOf(s.stderr)
            let bucket
            if (refusal) bucket = 'refused'
            else if (d.rc !== 0 && s.rc !== 0) bucket = 'bothFailed'
            else if (d.rc === s.rc && outSame && errSame) bucket = 'agree'
            else bucket = 'differ'
            rows[i] = {
                bucket,
                rel,
                rcDefault: d.rc,
                rcSsa: s.rc,
                timedOutDefault: d.timedOut,
                timedOutSsa: s.timedOut,
                outDiff: outSame ? null : firstDifferingLine(d.stdout, s.stdout),
                errDiff: errSame ? null : firstDifferingLine(d.stderr, s.stderr),
                outBytes: [d.stdout.length, s.stdout.length],
                refusal,
            }
            if (!QUIET && (i + 1) % 250 === 0) {
                process.stdout.write(`  ... ${i + 1}/${files.length}\n`)
            }
        }
    }
    await Promise.all(Array.from({ length: JOBS }, () => worker()))
    const seconds = ((Date.now() - started) / 1000).toFixed(1)

    const buckets = { agree: 0, differ: 0, refused: 0, bothFailed: 0 }
    for (const row of rows) buckets[row.bucket]++
    const sum = buckets.agree + buckets.differ + buckets.refused + buckets.bothFailed

    // rows.tsv: one line per program, the buckets in a fixed column order so the file can be counted
    // with cut/awk without reading this tool.
    const tsv = ['bucket\trc_default\trc_ssa\tpath\tstdout_bytes\trefusal_class\tfirst_stdout_diff\tfirst_stderr_diff']
    for (const row of rows) {
        const refused = row.refusal ? row.refusal.cls : ''
        const outDiff = row.outDiff ? `line ${row.outDiff.line}: ${oneLine(row.outDiff.a)} | ${oneLine(row.outDiff.b)}` : ''
        const errDiff = row.errDiff ? `line ${row.errDiff.line}: ${oneLine(row.errDiff.a)} | ${oneLine(row.errDiff.b)}` : ''
        tsv.push(
            [
                row.bucket,
                String(row.rcDefault),
                String(row.rcSsa),
                row.rel,
                `${row.outBytes[0]}/${row.outBytes[1]}`,
                refused,
                outDiff,
                errDiff,
            ].join('\t'),
        )
    }
    fs.writeFileSync(path.join(OUT, 'rows.tsv'), tsv.join('\n') + '\n')

    const mismatches = rows.filter((r) => r.bucket === 'differ' || r.bucket === 'bothFailed')
    const lines = []
    for (const row of mismatches) {
        lines.push(`${row.bucket}  ${row.rel}`)
        lines.push(`  exit: default ${row.rcDefault}${row.timedOutDefault ? ' (timeout)' : ''}  ssa ${row.rcSsa}${row.timedOutSsa ? ' (timeout)' : ''}`)
        if (row.outDiff) {
            lines.push(`  stdout line ${row.outDiff.line}:`)
            lines.push(`    default: ${oneLine(row.outDiff.a)}`)
            lines.push(`    ssa    : ${oneLine(row.outDiff.b)}`)
        } else if (row.bucket === 'differ') {
            lines.push('  stdout identical')
        }
        if (row.errDiff) {
            lines.push(`  stderr line ${row.errDiff.line}:`)
            lines.push(`    default: ${oneLine(row.errDiff.a)}`)
            lines.push(`    ssa    : ${oneLine(row.errDiff.b)}`)
        }
    }
    fs.writeFileSync(path.join(OUT, 'mismatches.txt'), lines.length ? lines.join('\n') + '\n' : '')

    const refused = rows.filter((r) => r.bucket === 'refused')
    const byClass = new Map()
    for (const row of refused) {
        const list = byClass.get(row.refusal.cls) || []
        list.push(row.rel)
        byClass.set(row.refusal.cls, list)
    }
    const refusalLines = [`refused: ${refused.length}`]
    for (const [cls, list] of [...byClass.entries()].sort((a, b) => b[1].length - a[1].length)) {
        refusalLines.push(`${String(list.length).padStart(5)}  ${cls}`)
        for (const rel of list) refusalLines.push(`         ${rel}`)
    }
    fs.writeFileSync(path.join(OUT, 'refusals.txt'), refusalLines.join('\n') + '\n')

    console.log('')
    console.log(`SUMMARY total: ${files.length}, agree: ${buckets.agree}, differ: ${buckets.differ}, refused: ${buckets.refused}, both-failed: ${buckets.bothFailed}`)
    console.log(`SUMMARY sum: ${sum} of ${files.length} (agree + differ + refused + both-failed) ${sum === files.length ? 'consistent' : 'INCONSISTENT'}`)
    console.log(`SUMMARY seconds: ${seconds}, jobs: ${JOBS}, pass: ${PASS}`)
    console.log(`  rows        ${path.join(OUT, 'rows.tsv')}`)
    console.log(`  mismatches  ${path.join(OUT, 'mismatches.txt')}`)
    console.log(`  refusals    ${path.join(OUT, 'refusals.txt')}`)
    if (sum !== files.length) process.exit(1)
}

await main()
