#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The corpus sweep of `std::cml`: how much of `test/cases/**` it prints, why it refuses the rest,
// and how many of the printed programs come back as the same graph.
//
// The three numbers are deliberately three numbers (`docs/design/testing/checking.cn.md`
// §9): "printed" is not "round trips", and "the printed source compiles" is not "the graph is the
// same". Every program falls in exactly one bucket:
//
//   printed   -- the printer wrote source (and, in the same run, the canonical document);
//   refused   -- it exited non-zero with `CmlUnsupportedConstruct` / `CmlBigConstant`, grouped by
//                the reason the diagnostic gives (names and numbers masked, so 40 programs that
//                name 40 different operators are one family);
//   frontend  -- the program does not compile at all, so the printer was never reached: those are
//                the diagnostic corpus, not a printer gap.
//
// For every printed program the printed source is compiled on its own and both sides are dumped as
// canonical v2 documents (`std::jgir canonical=true`) and compared by `test/tools/cml_roundtrip.py`,
// which is the authority: `equivalent`, `not_equivalent`, or `unfaithful` when the printed source
// cannot be dumped at all (so nothing was compared).
//
// The printer is a translation pass and hands the graph on, so the source and the canonical document
// of the original graph come from one run -- `std::cml std::jgir canonical=true std::nop` -- and only
// the printed source needs a run of its own. The document is the one line-starting object in that
// output that parses and names the format; the source is everything before it.
//
// Nothing here is pinned: this tool reports a reading. A plan entry that pins a number would have
// to be edited every time the printer moves, and the page above is where the numbers are argued.
//
// Every camel run gets its own cache root under the temp scratch directory (`--cache-dir`), beside
// the printed copies that are already written there: a sweep compiles programs from the whole
// corpus, including ones that import a stdlib module the install does not precompile, and those
// caches belong beside this run in the temp directory, not beside the install or the checkout.
//
// Usage: node test/tools/cml-sweep.mjs [--limit N] [--jobs N] [--only <substring>] [--quiet]

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const CASES = path.join(ROOT, 'test', 'cases')
const CHECKER = path.join(ROOT, 'test', 'tools', 'cml_roundtrip.py')
const SCRATCH = fs.mkdtempSync(path.join(os.tmpdir(), 'cml-sweep-'))
const PYTHON = process.env.CAMEL_PYTHON || 'python3'

// The corpus must be driven with absolute paths and `cwd` at the root: a relative case path makes the
// compiler search for its imports under `<cwd>/<case dir>/<case dir>` and answer ModuleNotFound, so
// 192 of the 3377 cases change verdict and the counts stop being comparable with any earlier run
// (one measured run: 559/1814/1004 absolute against 551/1701/1125 relative). A number from the
// wrong invocation is worse than no number, so this refuses to run rather than report one.
if (!path.isAbsolute(ROOT) || !path.isAbsolute(CASES) || !path.isAbsolute(camel)) {
    console.error(
        `cml-sweep: refusing to run: ROOT, CASES and the camel path must be absolute ` +
            `(ROOT=${ROOT}, CASES=${CASES}, camel=${camel}). Run it from the repository, or set ` +
            `CAMEL_HOME to an absolute path.`,
    )
    process.exit(2)
}

const argv = process.argv.slice(2)
function option(name, fallback) {
    const at = argv.indexOf(name)
    return at === -1 ? fallback : argv[at + 1]
}
const LIMIT = Number(option('--limit', '0'))
const JOBS = Number(option('--jobs', '8'))
const ONLY = option('--only', '')
const QUIET = argv.includes('--quiet')

function walk(dir, out = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, out)
        else if (entry.name.endsWith('.cml')) out.push(full)
    }
    return out
}

function run(executable, args, timeout = 60000, cacheDir = null) {
    if (cacheDir) args = ['--cache-dir', cacheDir, ...args]
    return new Promise((resolve) => {
        const child = spawn(executable, args, { cwd: ROOT, env: { ...process.env, CAMEL_HOME: home } })
        let out = ''
        let err = ''
        let settled = false
        const finish = (status, timedOut) => {
            if (settled) return
            settled = true
            resolve({ status, out, err, timedOut })
        }
        const timer = setTimeout(() => {
            try {
                child.kill('SIGKILL')
            } catch {
                // already gone
            }
            finish(null, true)
        }, timeout)
        child.stdout.on('data', (data) => {
            if (out.length < 8 * 1024 * 1024) out += data
        })
        child.stderr.on('data', (data) => {
            if (err.length < 8 * 1024 * 1024) err += data
        })
        child.on('error', () => {
            clearTimeout(timer)
            finish(null, false)
        })
        child.on('close', (code) => {
            clearTimeout(timer)
            finish(code, false)
        })
    })
}

async function pool(items, width, worker) {
    const results = new Array(items.length)
    let next = 0
    const lanes = Array.from({ length: Math.max(1, Math.min(width, items.length)) }, async () => {
        for (;;) {
            const index = next++
            if (index >= items.length) return
            results[index] = await worker(items[index], index)
        }
    })
    await Promise.all(lanes)
    return results
}

// The reason a program was refused, with the names and numbers masked: `std::cml cannot print
// main: the operator 'std:io/println'` and the same sentence about `:op/add_d` are one family, and so
// are `128 bytes, over max_literal_bytes (64)` and its siblings.
function reasonOf(text) {
    const match = text.match(/error\[[^\]]*(CmlUnsupportedConstruct|CmlBigConstant)\]:\s*(.+)/)
    // The same diagnostic is written two ways, and which one a program meets is the renderer's
    // choice, not this tool's: `error[CmlUnsupportedConstruct]: <reason>` and the text a program
    // actually sees, `…: [Error]: <reason> (name=SemanticDiag::CmlUnsupportedConstruct, code=…)`.
    // Reading only the first marked every refusal of the second kind `unclassified` (measured
    // 2224 refusals, `families=1`), which is a reading of this tool and not of the
    // printer. The second branch is added beside the first, so a reason the first one already
    // classified keeps its family; the reason itself is the first line, the rest of the rendered
    // message being the sentence every refusal of the printer carries.
    const rendered =
        match === null
            ? text.match(/\[Error\]:\s*([^\n]*?)\s*\(name=SemanticDiag::(?:CmlUnsupportedConstruct|CmlBigConstant)\b/)
            : null
    if (match === null && rendered === null) return 'unclassified'
    return (match === null ? rendered[1] : match[2])
        .replace(/std::cml cannot print [^']*?: /, 'std::cml cannot print <graph>: ')
        .replace(/'[^']*'/g, "'<name>'")
        .replace(/`[^`]*`/g, '`<name>`')
        .replace(/\b\d+\b/g, '<n>')
        .trim()
}

const files = walk(CASES)
    .filter((file) => ONLY === '' || file.includes(ONLY))
    .sort()
const selected = LIMIT > 0 ? files.slice(0, LIMIT) : files

const tally = { printed: 0, refused: 0, frontend: 0, timeout: 0 }
const reasons = new Map()
const printed = []

/// The printer writes the source, then `std::jgir` writes the canonical document of the graph it
/// handed on. The document starts on a line of its own and is the rest of the output; it is found by
/// being the one object that parses and names the format, not by where the two writes meet.
///
/// A program the printer did not print still has the document in the output but no source in front
/// of it. That is not a printed program: the split needs a source, so the document alone is left to
/// the buckets below, which read the printer's diagnostics exactly as they did before the two writes
/// shared a run.
function splitPrinted(out) {
    for (let at = out.indexOf('{'); at !== -1; at = out.indexOf('{', at + 1)) {
        if (at > 0 && out[at - 1] !== '\n') continue
        const rest = out.slice(at)
        if (!rest.trimEnd().endsWith('}')) continue
        try {
            const document = JSON.parse(rest)
            const source = out.slice(0, at)
            if (document && document.format === 'camel.gir' && source.trim() !== '') {
                return { source, before: rest }
            }
        } catch {
            /* not the document: keep looking */
        }
    }
    return null
}

await pool(selected, JOBS, async (file, index) => {
    const cache = path.join(SCRATCH, 'cache', `case-${index}`)
    fs.mkdirSync(cache, { recursive: true })
    const result = await run(camel, [file, 'std::cml', 'std::jgir', 'canonical=true', 'std::nop'], 60000, cache)
    const text = `${result.out}${result.err}`
    if (result.timedOut) {
        tally.timeout += 1
        return
    }
    const split = splitPrinted(result.out)
    if (split) {
        tally.printed += 1
        printed.push({ file, source: split.source, before: split.before })
        return
    }
    // The document with no source in front of it: the printer wrote nothing, so this is not a
    // printed program and the document is not a diagnostic to read a refusal out of.
    const documentOnly = result.out.trimStart().startsWith('{')
    if (result.out.trim() !== '' && !documentOnly) {
        // The source came out and no document did: the round trip below counts it unfaithful,
        // as it does when the original graph cannot be dumped.
        tally.printed += 1
        printed.push({ file, source: result.out, before: null })
        return
    }
    if (/CmlUnsupportedConstruct|CmlBigConstant/.test(documentOnly ? result.err : text)) {
        tally.refused += 1
        const reason = reasonOf(text)
        reasons.set(reason, (reasons.get(reason) ?? 0) + 1)
        return
    }
    tally.frontend += 1
})

const roundtrip = { checked: 0, equivalent: 0, not_equivalent: 0, over_budget: 0, unfaithful: 0 }
const bad = []
const printedDir = path.join(SCRATCH, 'printed')
fs.mkdirSync(printedDir, { recursive: true })

await pool(printed, JOBS, async (entry, index) => {
    const left = path.join(SCRATCH, `left-${index}.json`)
    const right = path.join(SCRATCH, `right-${index}.json`)
    const copy = path.join(printedDir, `printed-${index}.cml`)
    fs.writeFileSync(copy, entry.source)
    const cache = path.join(SCRATCH, 'cache', `roundtrip-${index}`)
    fs.mkdirSync(cache, { recursive: true })
    const after = await run(camel, [copy, 'std::jgir', 'canonical=true', 'std::nop'], 60000, cache)
    // A canonical document is one JSON object and nothing else; anything else is not a document.
    if (entry.before === null || after.status !== 0) {
        roundtrip.unfaithful += 1
        bad.push({ file: entry.file, why: 'the printed source does not produce a canonical document' })
        return
    }
    fs.writeFileSync(left, entry.before)
    fs.writeFileSync(right, after.out)
    const verdict = await run(PYTHON, [CHECKER, left, right], 120000)
    roundtrip.checked += 1
    if (verdict.status === 0) {
        roundtrip.equivalent += 1
        return
    }
    // The checker's exit code is part of the reading: 1 is "the documents differ", 2 is "the
    // budget ran out", and a check that ran out of budget is neither equal nor different
    // (`cml_roundtrip.py#main`). Reading 2 as "different" would inflate the gap; reading it as
    // "equal" is what the checker refuses to say.
    const first = (verdict.out || verdict.err).split('\n').find((line) => line.trim() !== '') ?? ''
    if (verdict.status === 2) {
        roundtrip.over_budget += 1
        bad.push({ file: entry.file, why: `over budget (exit 2): ${first.trim()}` })
        return
    }
    roundtrip.not_equivalent += 1
    bad.push({ file: entry.file, why: `exit ${verdict.status}: ${first.trim()}` })
})

const relative = (file) => path.relative(ROOT, file).split(path.sep).join('/')
console.log(
    `SWEEP files=${selected.length} printed=${tally.printed} refused=${tally.refused} ` +
        `frontend=${tally.frontend} timeout=${tally.timeout}`,
)
const sorted = [...reasons.entries()].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0]))
console.log(`REFUSALS families=${sorted.length}`)
for (const [reason, count] of sorted) console.log(`REFUSAL ${count} ${reason}`)
console.log(
    `ROUNDTRIP checked=${roundtrip.checked} equivalent=${roundtrip.equivalent} ` +
        `not_equivalent=${roundtrip.not_equivalent} over_budget=${roundtrip.over_budget} ` +
        `unfaithful=${roundtrip.unfaithful}`,
)
if (!QUIET) {
    for (const entry of bad) console.log(`DIFFERENT ${relative(entry.file)} ${entry.why}`)
}
// Which programs printed, one path each: a printer change is argued by the set that moved, not
// only by how many moved (one count can hide a program gained and another lost).
if (argv.includes('--printed')) {
    for (const entry of printed) console.log(`PRINTED ${relative(entry.file)}`)
}
if (fs.existsSync(SCRATCH)) fs.rmSync(SCRATCH, { recursive: true, force: true })
process.exit(0)