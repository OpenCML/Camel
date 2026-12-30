#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The two implementations of the standard optimization pipeline read side by side: the C++
// pipeline, under its own name `std::cxx::opt` (what the default name `std::opt` runs), and the
// Camel pipeline `opt::optimize` (`src/stdlib/opt.cml`), on the corpus under `test/cases/opt`.
//
//   node scripts/opt-differential.mjs [--camel PATH] [--cases DIR] [--only SUBSTR] [--limit N]
//                                     [--jobs N] [--timeout-ms N] [--cache-dir DIR] [--json FILE]
//
// Each case is run four times: the canonical graph document (`std::jgir canonical=true`) after
// each optimizer, and the program's own answer (`std::nvm`) after each optimizer. Each reading is
// classified:
//
//   same           both runs succeeded and printed the same bytes;
//   both-refused   both runs exited non-zero (a case whose plan expects a refusal lands here);
//   both-timeout   both runs ran past the timeout;
//   diff           anything else: an exit code on one side only, different bytes, a timeout on
//                  one side only.
//
// This is a reading, not a gate. The script exits 0 when the corpus ran to the end, however many
// cases differ, and 2 when it could not run (usage, missing binary, empty corpus). It is not part
// of `-Check` and no test calls it. A reading names its install -- path, sha256, revision and
// built time -- in the `[OPT-DIFF]` header: numbers from another install are another reading.
//
// Environment: `CAMEL_HOME` (when `--camel` is not given), and `--cache-dir` for the module cache
// the runs share (default: the cache beside each source). A `[DIFF]` line is one differing
// reading; `[OPT-DIFF]` lines are the summary.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { defaultCamelBinary, installInfoOf, installLine, runCamel, ROOT } from './lib/camel-install.mjs'

const TAG = 'OPT-DIFF'
const CPP = 'std::cxx::opt'
const CAMEL = 'opt::optimize'

function usage(message) {
    if (message) console.error(`opt-differential: ${message}`)
    console.error(
        'usage: node scripts/opt-differential.mjs [--camel PATH] [--cases DIR] [--only SUBSTR]\n' +
            '                                         [--limit N] [--jobs N] [--timeout-ms N]\n' +
            '                                         [--cache-dir DIR] [--json FILE]',
    )
    process.exit(2)
}

const argv = process.argv.slice(2)
const options = {
    camel: undefined,
    cases: undefined,
    only: undefined,
    limit: undefined,
    jobs: Math.max(1, Math.min(8, os.cpus().length - 2)),
    timeoutMs: 60000,
    cacheDir: undefined,
    json: undefined,
}
for (let i = 0; i < argv.length; i++) {
    const word = argv[i]
    const value = () => {
        if (i + 1 >= argv.length) usage(`${word} needs a value`)
        return argv[++i]
    }
    if (word === '--camel') options.camel = value()
    else if (word === '--cases') options.cases = value()
    else if (word === '--only') options.only = value()
    else if (word === '--limit') options.limit = Number(value())
    else if (word === '--jobs') options.jobs = Number(value())
    else if (word === '--timeout-ms') options.timeoutMs = Number(value())
    else if (word === '--cache-dir') options.cacheDir = value()
    else if (word === '--json') options.json = value()
    else if (word === '--help' || word === '-h') usage()
    else usage(`unknown argument "${word}"`)
}
if (!Number.isInteger(options.limit ?? 0) || (options.limit ?? 0) < 0) usage('--limit needs a non-negative integer')
if (!Number.isInteger(options.jobs) || options.jobs < 1) usage('--jobs needs a positive integer')
if (!Number.isInteger(options.timeoutMs) || options.timeoutMs < 1) usage('--timeout-ms needs a positive integer')

const camel = path.resolve(options.camel ?? defaultCamelBinary())
if (!fs.existsSync(camel)) {
    console.error(`opt-differential: no camel binary at ${camel}`)
    process.exit(2)
}
const install = installInfoOf(camel)
const casesDir = path.resolve(options.cases ?? path.join(ROOT, 'test', 'cases', 'opt'))
if (!fs.existsSync(casesDir)) {
    console.error(`opt-differential: no corpus at ${casesDir}`)
    process.exit(2)
}

function walk(dir, out) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true }).sort((a, b) => a.name.localeCompare(b.name))) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full, out)
        else if (entry.name.endsWith('.cml')) out.push(full)
    }
}
const all = []
walk(casesDir, all)
let cases = all.map((file) => ({ file, rel: path.relative(ROOT, file).split(path.sep).join('/') }))
if (options.only !== undefined) cases = cases.filter((one) => one.rel.includes(options.only))
if (options.limit !== undefined) cases = cases.slice(0, options.limit)
if (cases.length === 0) {
    console.error(`opt-differential: no case under ${casesDir}${options.only ? ` matches "${options.only}"` : ''}`)
    process.exit(2)
}

const cacheArgs = options.cacheDir ? [`--cache-dir=${path.resolve(options.cacheDir)}`] : []
const normalize = (text) => text.replace(/\r\n/g, '\n')

function firstDifferenceLine(a, b) {
    const left = normalize(a).split('\n')
    const right = normalize(b).split('\n')
    const count = Math.max(left.length, right.length)
    for (let i = 0; i < count; i++) {
        if (left[i] !== right[i]) return i + 1
    }
    return 0
}

function classify(cpp, camelRun) {
    if (cpp.timedOut && camelRun.timedOut) {
        return { verdict: 'both-timeout', detail: 'both runs timed out', cpp: { exit: cpp.exit, timedOut: true }, camel: { exit: camelRun.exit, timedOut: true } }
    }
    if (cpp.timedOut || camelRun.timedOut) {
        return {
            verdict: 'diff',
            detail: `timeout: cpp=${cpp.timedOut ? 'timed out' : 'finished'} camel=${camelRun.timedOut ? 'timed out' : 'finished'}`,
            cpp: { exit: cpp.exit, timedOut: cpp.timedOut },
            camel: { exit: camelRun.exit, timedOut: camelRun.timedOut },
        }
    }
    if (cpp.exit !== 0 && camelRun.exit !== 0) {
        return {
            verdict: 'both-refused',
            detail: `both exited non-zero: cpp=${cpp.exit} camel=${camelRun.exit}`,
            cpp: { exit: cpp.exit, stderr: normalize(cpp.stderr).trim().slice(0, 400) },
            camel: { exit: camelRun.exit, stderr: normalize(camelRun.stderr).trim().slice(0, 400) },
        }
    }
    if (cpp.exit !== 0 || camelRun.exit !== 0) {
        return {
            verdict: 'diff',
            detail: `exit differs: cpp=${cpp.exit} camel=${camelRun.exit}`,
            cpp: { exit: cpp.exit },
            camel: { exit: camelRun.exit },
        }
    }
    const left = normalize(cpp.stdout)
    const right = normalize(camelRun.stdout)
    if (left === right) return { verdict: 'same', detail: 'same bytes', cpp: { exit: 0 }, camel: { exit: 0 } }
    const line = firstDifferenceLine(left, right)
    return {
        verdict: 'diff',
        detail: `stdout differs: cpp=${left.length} bytes camel=${right.length} bytes, first difference at line ${line}`,
        line,
        cpp: { exit: 0, bytes: left.length },
        camel: { exit: 0, bytes: right.length },
    }
}

async function readCase(one) {
    const run = (passes) => runCamel(install, [...cacheArgs, one.file, ...passes], { timeoutMs: options.timeoutMs })
    const [graphCpp, graphCamel, outCpp, outCamel] = await Promise.all([
        run([CPP, 'std::jgir canonical=true', 'std::nop']),
        run([CAMEL, 'std::jgir canonical=true', 'std::nop']),
        run([CPP, 'std::nvm']),
        run([CAMEL, 'std::nvm']),
    ])
    return {
        case: one.rel,
        graph: classify(graphCpp, graphCamel),
        output: classify(outCpp, outCamel),
    }
}

// A worker pool keeps at most `options.jobs` cases in flight, four runs each (the two optimizers
// on the graph leg and on the output leg), and starts the next case when one worker is free.
const results = new Array(cases.length)
let next = 0
async function worker() {
    while (true) {
        const index = next++
        if (index >= cases.length) return
        results[index] = await readCase(cases[index])
    }
}
await Promise.all(Array.from({ length: Math.min(options.jobs, cases.length) }, () => worker()))

const verdicts = ['same', 'diff', 'both-refused', 'both-timeout']
const legSummary = (leg) => {
    const counts = Object.fromEntries(verdicts.map((v) => [v, 0]))
    for (const result of results) counts[result[leg].verdict]++
    return counts
}
const graph = legSummary('graph')
const output = legSummary('output')
const caseState = (result) => {
    if (result.graph.verdict === 'diff' || result.output.verdict === 'diff') return 'diff'
    if (result.graph.verdict === 'same' && result.output.verdict === 'same') return 'same'
    return 'third'
}
const casesSummary = { same: 0, diff: 0, third: 0 }
for (const result of results) casesSummary[caseState(result)]++
const thirdStates = results.filter((result) => caseState(result) === 'third')
const different = results.filter((result) => caseState(result) === 'diff')

console.log(installLine(TAG, install))
console.log(`[${TAG}] corpus: ${path.relative(ROOT, casesDir).split(path.sep).join('/')} (${cases.length} case(s))`)
console.log(`[${TAG}] graph: same=${graph.same} diff=${graph.diff} both-refused=${graph['both-refused']} both-timeout=${graph['both-timeout']}`)
console.log(`[${TAG}] output: same=${output.same} diff=${output.diff} both-refused=${output['both-refused']} both-timeout=${output['both-timeout']}`)
console.log(`[${TAG}] cases: same=${casesSummary.same} diff=${casesSummary.diff} third=${casesSummary.third} total=${results.length}`)
for (const result of different) {
    const legs = []
    if (result.graph.verdict === 'diff') legs.push('graph')
    if (result.output.verdict === 'diff') legs.push('output')
    console.log(`[${TAG}] diff: ${result.case} (${legs.join(',')})`)
}
for (const result of thirdStates) {
    const legs = []
    if (result.graph.verdict !== 'same') legs.push(`graph=${result.graph.verdict}`)
    if (result.output.verdict !== 'same') legs.push(`output=${result.output.verdict}`)
    console.log(`[${TAG}] third: ${result.case} (${legs.join(' ')})`)
}
for (const result of results) {
    if (result.graph.verdict === 'diff') console.log(`[DIFF] ${result.case} graph: ${result.graph.detail}`)
    if (result.output.verdict === 'diff') console.log(`[DIFF] ${result.case} output: ${result.output.detail}`)
}
console.log(
    `[${TAG}] verdict: ${different.length > 0 ? 'differs on ' + different.length + ' case(s), listed above' : 'no difference on any case'}; this is a report, not a gate (exit 0)`,
)

if (options.json) {
    const payload = {
        schema: 1,
        tool: 'opt-differential',
        generatedAt: new Date().toISOString(),
        host: os.hostname(),
        platform: process.platform,
        install: { path: install.camel, home: install.home, sha256: install.sha256, bytes: install.bytes, build: install.build },
        corpus: { dir: casesDir, cases: cases.length },
        summary: { graph, output, cases: casesSummary },
        results,
    }
    fs.writeFileSync(path.resolve(options.json), JSON.stringify(payload, null, 2) + '\n')
    console.log(`[${TAG}] json: ${path.resolve(options.json)}`)
}
