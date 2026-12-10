#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Where the library's derivative (`src/stdlib/vjp.cml`, laws written in Lang) and the engine's
// (`src/stdlib/autodiff`, the C++ pullback) answer the same program, and where they do not.
//
//   node scripts/autodiff-parity.mjs [--tsv FILE] [--jobs N] [--case SUBSTRING] [--show] [--quiet]
//
// For every case under `test/cases` that imports `grad`, `with_grad` or `vjp` from `autodiff`
// (the engine), the case is run twice with the passes and options its own plan runs it with:
//
//   engine    the case as written;
//   library   a probe beside it whose `import ... from autodiff` moves those names to `vjp`
//             (the rewrite `scripts/autodiff-migration-ledger.mjs` uses, shared in
//             `scripts/lib/autodiff-cases.mjs`), and whose `with_grad(f, has_aux: true)` is spelled
//             `has_aux(f)` -- the library's name for the same operator.
//
// and the two outputs are classified:
//
//   different       both ran and the numbers in the output differ by more than the tolerance below:
//                   a silent wrong answer on one side. Listed first.
//   different-text  both ran and the numbers agree but the words around them differ.
//   same            both ran and print the same, numbers within the tolerance.
//
// The tolerance is by the element type the case computes in. A case that names `f32` is read in
// single precision: two ways of reaching one gradient differ by rounding, so two numbers agree when
// they are within 16 f32 epsilons (2^-23) of the largest number either run printed -- the scale a
// sum of absolute differences is made of -- or of themselves, whichever is larger. Every other case
// is read in double precision: 1e-6 relative, with an absolute floor of 1e-9 for a value that is
// zero on one side.
//   library-refuses the engine ran, the library stopped; the cause is the library's own message.
//   engine-refuses  the library ran, the engine stopped.
//   both-refuse     both stopped, as the case's plan expects of the engine (the cases that guard
//                   a refusal land here).
//   engine-unrunnable
//                   the engine's own run is not the exit its plan wants (the case needs files,
//                   arguments or a device this run does not give it): not comparable here.
//
// A case that expects a non-zero exit is run and classified like the rest: its plan decides what
// the engine is asked to do, and this script only compares the two answers.
//
// The output is a TSV (one row per case) and a summary by class and by refusal cause. Nothing in the
// repository is edited: the probes are written beside their case and removed after the run.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import {
    LIBRARY_NAMES,
    camelBinary,
    commandOf,
    defaultPass,
    loadExpectations,
    rewriteImports,
} from './lib/autodiff-cases.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const CASE_ROOT = path.join(ROOT, 'test', 'cases')
const PLAN_ROOT = path.join(ROOT, 'test', 'plans')
const HOME_PLAN_DIR = path.join(PLAN_ROOT, 'feat', 'modules')
const REL_TOLERANCE = 1e-6
const ABS_FLOOR = 1e-9
const F32_EPSILON = 2 ** -23
const F32_ULPS = 16
const TIMEOUT_MS = 120000

const args = process.argv.slice(2)
const valueOf = (flag) => (args.includes(flag) ? args[args.indexOf(flag) + 1] : undefined)
const tsvPath = valueOf('--tsv')
const jobs = Number(valueOf('--jobs') || Math.max(1, Math.min(8, os.cpus().length - 2)))
const onlyCase = valueOf('--case')
const quiet = args.includes('--quiet')
const show = args.includes('--show')

const rel = (file) => path.relative(ROOT, file).split(path.sep).join('/')

function walk(dir, out) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, out)
        else if (entry.name.endsWith('.cml') && !entry.name.includes('.parity-probe')) out.push(full)
    }
}

// Whether the case differentiates through the engine: it imports a transform the library also owns
// from `autodiff`, under its own name. A name imported `as` something else is the case reading the
// two sides on purpose, and is not rewritten.
function engineImports(source) {
    const line = /^import\s*\{([^}]*)\}\s*from\s*autodiff\s*$/m.exec(source)
    if (!line) return false
    return line[1]
        .split(',')
        .map((n) => n.trim())
        .some((n) => LIBRARY_NAMES.has(n))
}

// The library spells `with_grad(f, has_aux: true)` as `has_aux(f)`; `grad(f, has_aux: true)` has no
// library spelling and is left as it is, so the library's refusal of it is the reading.
function libraryProbe(source) {
    const { source: moved } = rewriteImports(source)
    let usesAux = false
    const spelled = moved.replace(/\bwith_grad\(([^()]*(?:\([^()]*\)[^()]*)*),\s*has_aux:\s*true\s*\)/g, (_, f) => {
        usesAux = true
        return `has_aux(${f})`
    })
    if (!usesAux) return spelled
    return spelled.replace(/^import\s*\{([^}]*)\}\s*from\s*vjp\s*$/m, (_, names) => `import { ${names.trim()}, has_aux } from vjp`)
}

function run(argv, extraEnv) {
    return new Promise((resolve) => {
        const child = spawn(camelBinary(ROOT), argv, {
            cwd: ROOT,
            stdio: ['ignore', 'pipe', 'pipe'],
            env: { ...process.env, ...extraEnv, CAMEL_HOME: process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest') },
        })
        let stdout = ''
        let stderr = ''
        let timedOut = false
        const timer = setTimeout(() => {
            timedOut = true
            child.kill('SIGKILL')
        }, TIMEOUT_MS)
        child.stdout.on('data', (d) => (stdout += d))
        child.stderr.on('data', (d) => (stderr += d))
        child.on('error', (e) => {
            clearTimeout(timer)
            resolve({ exit: -1, stdout, stderr: String(e), timedOut })
        })
        child.on('close', (code) => {
            clearTimeout(timer)
            resolve({ exit: timedOut ? -2 : code === null ? -1 : code, stdout, stderr, timedOut })
        })
    })
}

// --- comparing -----------------------------------------------------------------------------------
const ANSI = /\x1b\[[0-9;]*m/g
const NUMBER = /(?<![\w.])-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?(?![\w.])/g

function normalise(text) {
    return text.replace(ANSI, '').replace(/\r\n/g, '\n').replace(/[ \t]+$/gm, '').trim()
}

// Two outputs are the same when their text outside the numbers is equal and every number is within
// the tolerance (relative, with a small absolute floor for values that are zero on one side).
function compare(engineOut, libraryOut, f32 = false) {
    const a = normalise(engineOut)
    const b = normalise(libraryOut)
    if (a === b) return { same: true }
    const na = a.match(NUMBER) || []
    const nb = b.match(NUMBER) || []
    const skeletonA = a.replace(NUMBER, '#')
    const skeletonB = b.replace(NUMBER, '#')
    const textSame = skeletonA === skeletonB
    const diffs = []
    if (na.length === nb.length) {
        // The scale of the case: the largest number either run printed.
        let caseScale = 0
        for (const text of [...na, ...nb]) caseScale = Math.max(caseScale, Math.abs(Number(text)))
        for (let i = 0; i < na.length; i++) {
            const x = Number(na[i])
            const y = Number(nb[i])
            const scale = Math.max(Math.abs(x), Math.abs(y))
            const allowed = f32 ? F32_ULPS * F32_EPSILON * Math.max(scale, caseScale) : Math.max(REL_TOLERANCE * scale, ABS_FLOOR)
            if (!(Math.abs(x - y) <= allowed)) diffs.push(`${na[i]} vs ${nb[i]}`)
        }
    }
    if (textSame && na.length === nb.length) {
        return diffs.length === 0 ? { same: true } : { same: false, kind: 'different', detail: diffs.slice(0, 4).join('; ') }
    }
    if (na.length === nb.length && diffs.length > 0) {
        return { same: false, kind: 'different', detail: diffs.slice(0, 4).join('; ') }
    }
    // The words differ: the first differing line stands for it.
    const la = a.split('\n')
    const lb = b.split('\n')
    let i = 0
    while (i < la.length && i < lb.length && la[i] === lb[i]) i++
    return { same: false, kind: 'different-text', detail: `engine: ${(la[i] ?? '<end>').slice(0, 80)} | library: ${(lb[i] ?? '<end>').slice(0, 80)}` }
}

// The first diagnostic line, with the digits of positions and node numbers folded so that the same
// refusal at two places is one cause.
function causeOf(run) {
    if (run.timedOut) return 'timeout'
    const err = run.stderr.replace(ANSI, '').split('\n')
    const out = run.stdout.replace(ANSI, '').split('\n')
    const hit =
        err.find((l) => /\[Error\]|error\[|Invariant Violation/.test(l)) ||
        err.find((l) => l.trim()) ||
        out.find((l) => /error|Error/.test(l)) ||
        '(no message)'
    let text = hit.replace(/^.*?(?:error\[[^\]]*\]|\[Error\]):?\s*/, '').trim()
    text = text.replace(/\(node \d+\)/g, '(node N)').replace(/\d+/g, 'N').replace(/\s+/g, ' ')
    return text.slice(0, 140)
}

// --- the run ---------------------------------------------------------------------------------------
async function measure(file, entry) {
    const source = fs.readFileSync(file, 'utf8')
    const probe = file.replace(/.cml$/, '.parity-probe.cml')
    const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'autodiff-parity-'))
    fs.writeFileSync(probe, libraryProbe(source), 'utf8')
    try {
        const commandFor = (target) =>
            entry ? commandOf(entry.test, target, tmp) : { argv: [target, defaultPass()], env: {} }
        const engineCommand = commandFor(file)
        const libraryCommand = commandFor(probe)
        const engine = await run(engineCommand.argv, engineCommand.env)
        const library = await run(libraryCommand.argv, libraryCommand.env)
        // `std::macro` stops on some library derivatives with an internal error before the program
        // runs, which hides what the library would answer. The same case is run once more without
        // that pass, and the answer is kept as a second reading beside the refusal.
        if (library.exit !== 0 && MACRO_DEFECT.test(library.stderr) && libraryCommand.argv.includes('std::macro')) {
            const without = libraryCommand.argv.filter((w) => w !== 'std::macro')
            library.withoutMacro = await run(without, libraryCommand.env)
        }
        return { engine, library, pass: engineCommand.argv.filter((w) => w !== file).join(' ') }
    } finally {
        fs.rmSync(probe, { force: true })
        fs.rmSync(tmp, { recursive: true, force: true })
    }
}

const MACRO_DEFECT = /Pass 'std::macro' failed with an internal error/

function classify(engine, library, want, f32 = false) {
    // The case is run as its plan runs it, so the engine's side is what the plan expects. A case whose
    // engine side is not the exit its own plan wants cannot be compared here (it needs files, arguments
    // or a host this run does not give it), and is said so rather than read as a refusal.
    if (engine.exit !== want) return { cls: 'engine-unrunnable', cause: causeOf(engine), detail: `want exit ${want}, engine exit ${engine.exit}` }
    const engineOk = engine.exit === 0
    const libraryOk = library.exit === 0
    if (engineOk && libraryOk) {
        const c = compare(engine.stdout, library.stdout, f32)
        return c.same ? { cls: 'same', cause: '', detail: '' } : { cls: c.kind, cause: '', detail: c.detail }
    }
    if (engineOk && library.withoutMacro) {
        // The refusal is the pass's; what the library answers without it is the reading.
        const bare = library.withoutMacro
        if (bare.exit !== 0) return { cls: 'library-refuses', cause: causeOf(library), detail: `without std::macro: refuses: ${causeOf(bare)}` }
        const c = compare(engine.stdout, bare.stdout, f32)
        if (c.same) return { cls: 'library-refuses', cause: causeOf(library), detail: 'without std::macro: same' }
        return { cls: c.kind, cause: causeOf(library), detail: `without std::macro: ${c.detail}` }
    }
    if (engineOk) return { cls: 'library-refuses', cause: causeOf(library), detail: '' }
    if (libraryOk) return { cls: 'engine-refuses', cause: causeOf(engine), detail: '' }
    return { cls: 'both-refuse', cause: causeOf(library), detail: `engine: ${causeOf(engine)}` }
}

const binary = camelBinary(ROOT)
if (!fs.existsSync(binary)) {
    console.error(`autodiff-parity: no binary at ${binary}`)
    process.exit(2)
}

const expectations = loadExpectations(PLAN_ROOT, HOME_PLAN_DIR)
const all = []
walk(CASE_ROOT, all)
all.sort()
const targets = all.filter((file) => {
    if (onlyCase && !rel(file).includes(onlyCase)) return false
    const source = fs.readFileSync(file, 'utf8')
    // A file with no `main` is a module another case imports; run alone it only reports the missing
    // entry, unless its plan expects a refusal (`err_*` cases fail before any main is looked for).
    const entry = expectations.get(file)
    const runnable = /^func\s+main\s*\(/m.test(source) || (entry ? entry.test.expectExit !== 0 : false)
    return engineImports(source) && runnable
})

// Differences that are understood and are not the library's: the case, and why the two answers differ.
// A row of class `different` that is listed here is printed with its reason, and any other is a
// silent wrong answer to be read first.
const KNOWN_DIFFERENCES = new Map([
    ['test/cases/trans/macro/grad_wrapper_graph.cml', 'the case counts the nodes of the graph, not a derivative'],
    ['test/cases/mm/gc/gc_training_peak.cml', 'the case measures the allocator peak of the run: the loss is the same, the memory is what each leg holds'],
])

const rows = new Array(targets.length)
let next = 0
async function worker() {
    while (next < targets.length) {
        const index = next++
        const file = targets[index]
        const entry = expectations.get(file)
        const { engine, library, pass } = await measure(file, entry)
        const verdict = classify(engine, library, entry ? entry.test.expectExit : 0, /\bf32\b/.test(fs.readFileSync(file, 'utf8')))
        if (show) {
            for (const [side, r] of [['engine', engine], ['library', library]])
                console.log(`--- ${rel(file)} ${side} exit=${r.exit}
${normalise(r.stdout).slice(0, 600)}
${normalise(r.stderr).slice(0, 600)}`)
        }
        rows[index] = { case: rel(file), pass, engine: engine.exit, library: library.exit, ...verdict, planned: entry ? rel(entry.plan) : '' }
        if (!quiet) process.stderr.write(`${index + 1}/${targets.length} ${rows[index].cls} ${rows[index].case}\n`)
    }
}
await Promise.all(Array.from({ length: jobs }, worker))

const ORDER = ['different', 'different-text', 'library-refuses', 'engine-refuses', 'both-refuse', 'engine-unrunnable', 'same']
rows.sort((x, y) => ORDER.indexOf(x.cls) - ORDER.indexOf(y.cls) || x.case.localeCompare(y.case))

const tsv = [
    ['case', 'pass', 'class', 'engine_exit', 'library_exit', 'cause', 'detail'].join('\t'),
    ...rows.map((r) => [r.case, r.pass, r.cls, r.engine, r.library, r.cause, r.detail].map((c) => String(c).replace(/[\t\n]/g, ' ')).join('\t')),
].join('\n')
if (tsvPath) fs.writeFileSync(tsvPath, `${tsv}\n`, 'utf8')

const counts = new Map()
for (const r of rows) counts.set(r.cls, (counts.get(r.cls) || 0) + 1)
console.log(`[PARITY] cases=${rows.length} ` + ORDER.map((c) => `${c}=${counts.get(c) || 0}`).join(' '))
// The one number this reading is watched for: the cases the engine and the library answer
// differently, in the shape `scripts/guards.mjs` and the gate parse. `[PARITY]` above carries the
// whole population and every class it was split into; this line is the debt alone.
printGuardCount('autodiff-parity', counts.get('different') || 0)
for (const r of rows.filter((x) => x.cls === 'different' || x.cls === 'different-text')) {
    const known = KNOWN_DIFFERENCES.get(r.case)
    console.log(`${r.cls}\t${r.case}\t${r.detail}${known ? `\tknown: ${known}` : ''}`)
}
const causes = new Map()
for (const r of rows.filter((x) => x.cls === 'library-refuses')) causes.set(r.cause, (causes.get(r.cause) || 0) + 1)
console.log('library refusal causes:')
for (const [cause, n] of [...causes].sort((p, q) => q[1] - p[1])) console.log(`${String(n).padStart(4)}  ${cause}`)