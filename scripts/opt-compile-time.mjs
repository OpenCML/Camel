#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The compilation cost of the two implementations of the standard optimization pipeline, read
// from `--time-phases`: the `cpu_ns` (user + system) of the pass phase of `opt::optimize`
// (`src/stdlib/opt.cml`) and of `std::cxx::opt` (the C++ pipeline), on three programs of growing
// graph size (`empty`, `medium`, `large` -- about 0, 100 and 10,000 nodes), with a cold and a
// warm module cache.
//
//   node scripts/opt-compile-time.mjs [--camel PATH] [--work-dir DIR] [--only NAME]
//                                     [--runs N] [--timeout-ms N] [--json FILE]
//
// Cold is one fresh empty `--cache-dir` per run (`--cache-root-only`: no cache is read anywhere,
// not even beside the sources); warm is one `--cache-dir` warmed by a throwaway run and then
// reused. Each combination is run `--runs` times (3 unless told otherwise); the report gives the
// median and every run, with the host's 1-minute load beside it. CPU time is what a busy host
// does not stretch; the wall time in the JSON is there to show how much the host stretched it.
// The numbers are a reading of one install on one host, **reference only**: this is not a gate
// and nothing compares them with a bound.
//
// The phase named `pass` with detail equal to the optimizer word is the whole pass (the stages
// inside it are child phases, so summing only that phase counts them once). A run whose pass
// phase is missing, or whose exit is not zero, fails the reading (exit 2): a failed run is not a
// compile time.
//
// The worker of `medium` and `large` is called twice: `large` is past the growth budget of both
// inliners (the C++ one counts (call sites - 1) x size), so both work on the callee itself;
// `medium` fits and both copy it into its caller.
//
// Environment: `CAMEL_HOME` (when `--camel` is not given). The programs and caches are written
// under a fresh directory in the system temp dir, or under `--work-dir` when given; the
// directory is named in the report so a reader can rerun or inspect it.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { defaultCamelBinary, installInfoOf, installLine, runCamel } from './lib/camel-install.mjs'

const TAG = 'OPT-TIME'
const OPTIMIZERS = [
    { name: 'opt::optimize', camel: 'opt::optimize' },
    { name: 'std::cxx::opt', camel: 'std::cxx::opt' },
]
const PROGRAMS = [
    { name: 'empty', steps: 0, target: 'empty (no operations)' },
    { name: 'medium', steps: 50, target: 'about 100 nodes' },
    { name: 'large', steps: 5000, target: 'about 10,000 nodes' },
]

function usage(message) {
    if (message) console.error(`opt-compile-time: ${message}`)
    console.error(
        'usage: node scripts/opt-compile-time.mjs [--camel PATH] [--work-dir DIR] [--only NAME]\n' +
            '                                        [--runs N] [--timeout-ms N] [--json FILE]',
    )
    process.exit(2)
}

const argv = process.argv.slice(2)
const options = { camel: undefined, workDir: undefined, only: undefined, runs: 3, timeoutMs: 600000, json: undefined }
for (let i = 0; i < argv.length; i++) {
    const word = argv[i]
    const value = () => {
        if (i + 1 >= argv.length) usage(`${word} needs a value`)
        return argv[++i]
    }
    if (word === '--camel') options.camel = value()
    else if (word === '--work-dir') options.workDir = value()
    else if (word === '--only') options.only = value()
    else if (word === '--runs') options.runs = Number(value())
    else if (word === '--timeout-ms') options.timeoutMs = Number(value())
    else if (word === '--json') options.json = value()
    else if (word === '--help' || word === '-h') usage()
    else usage(`unknown argument "${word}"`)
}
if (!Number.isInteger(options.runs) || options.runs < 1) usage('--runs needs a positive integer')
if (!Number.isInteger(options.timeoutMs) || options.timeoutMs < 1) usage('--timeout-ms needs a positive integer')

const camel = path.resolve(options.camel ?? defaultCamelBinary())
if (!fs.existsSync(camel)) {
    console.error(`opt-compile-time: no camel binary at ${camel}`)
    process.exit(2)
}
const install = installInfoOf(camel)

const workDir = options.workDir
    ? path.resolve(options.workDir)
    : fs.mkdtempSync(path.join(os.tmpdir(), 'camel-opt-time-'))
fs.mkdirSync(workDir, { recursive: true })
const programDir = path.join(workDir, 'programs')
fs.mkdirSync(programDir, { recursive: true })

function programOf(steps) {
    if (steps === 0) {
        return ['func main() => int {', '    return 0', '}', ''].join('\n')
    }
    const lines = ['func work(x: int) => int {']
    let prev = 'x'
    for (let i = 1; i <= steps; i++) {
        lines.push(`    let v${i} = ${prev} + ${i}`)
        prev = `v${i}`
    }
    lines.push(
        `    return ${prev}`,
        '}',
        '',
        'func main() => int {',
        '    let a = work(3)',
        '    let b = work(5)',
        '    return a + b',
        '}',
        '',
    )
    return lines.join('\n')
}

function loadAverage() {
    try {
        return Number(fs.readFileSync('/proc/loadavg', 'utf8').split(' ')[0])
    } catch {
        const load = os.loadavg()
        return load && load[0] ? load[0] : null
    }
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

function median(values) {
    const sorted = values.slice().sort((a, b) => a - b)
    const middle = Math.floor(sorted.length / 2)
    return sorted.length % 2 === 1 ? sorted[middle] : (sorted[middle - 1] + sorted[middle]) / 2
}

const programs = PROGRAMS.filter((one) => !options.only || one.name.includes(options.only))
if (programs.length === 0) usage(`--only "${options.only}" matches no program`)

console.log(installLine(TAG, install))
console.log(`[${TAG}] work: ${workDir}`)
console.log(
    `[${TAG}] note: CPU is the \`--time-phases\` cpu_ns (user+sys) of the pass phase named after the optimizer; ` +
        'cold = fresh empty --cache-dir per run (--cache-root-only), hot = one warmed --cache-dir; reference only.',
)

const rows = []
const runRecords = []
for (const program of programs) {
    const file = path.join(programDir, `${program.name}.cml`)
    fs.writeFileSync(file, programOf(program.steps))

    // The size of the program the pass is put to, from the compiler's own count: one run of
    // `std::stats` on the graph before any optimizer, so "about 10,000 nodes" is a reading.
    const stats = await runCamel(install, [file, 'std::stats', 'std::nop'], { timeoutMs: options.timeoutMs })
    const statsLine = stats.stdout.split(/\r?\n/).find((line) => line.startsWith('GRAPH_STATS '))
    if (stats.exit !== 0 || !statsLine) {
        console.error(`opt-compile-time: std::stats failed on ${program.name} (exit ${stats.exit}): ${stats.stderr.trim()}`)
        process.exit(2)
    }
    const statsDoc = JSON.parse(statsLine.slice('GRAPH_STATS '.length))
    if (!Number.isInteger(statsDoc.nodes)) {
        console.error(`opt-compile-time: std::stats printed no node count on ${program.name}: ${statsLine}`)
        process.exit(2)
    }
    program.nodes = statsDoc.nodes
    console.log(`[${TAG}] program: ${program.name} file=${file} nodes=${program.nodes} (${program.target})`)

    for (const optimizer of OPTIMIZERS) {
        for (const cache of ['cold', 'hot']) {
            const key = `${program.name}-${optimizer.name.replace(/[:]/g, '_')}-${cache}`
            const runs = []
            if (cache === 'hot') {
                const dir = path.join(workDir, 'cache', key)
                fs.rmSync(dir, { recursive: true, force: true })
                fs.mkdirSync(dir, { recursive: true })
                const warm = await runCamel(
                    install,
                    ['--cache-root-only', `--cache-dir=${dir}`, file, optimizer.camel, 'std::nop'],
                    { timeoutMs: options.timeoutMs },
                )
                if (warm.exit !== 0) {
                    console.error(`opt-compile-time: warm-up run failed for ${program.name} ${optimizer.name} (exit ${warm.exit}): ${warm.stderr.trim()}`)
                    process.exit(2)
                }
            }
            for (let run = 1; run <= options.runs; run++) {
                const dir =
                    cache === 'cold'
                        ? path.join(workDir, 'cache', `${key}-${run}`)
                        : path.join(workDir, 'cache', key)
                if (cache === 'cold') {
                    fs.rmSync(dir, { recursive: true, force: true })
                    fs.mkdirSync(dir, { recursive: true })
                }
                const phaseFile = path.join(workDir, `${key}-run${run}.phases.json`)
                fs.rmSync(phaseFile, { force: true })
                const before = loadAverage()
                const result = await runCamel(
                    install,
                    ['--cache-root-only', `--cache-dir=${dir}`, `--time-phases=${phaseFile}`, file, optimizer.camel, 'std::nop'],
                    { timeoutMs: options.timeoutMs },
                )
                if (result.exit !== 0) {
                    console.error(
                        `opt-compile-time: ${program.name} ${optimizer.name} ${cache} run ${run} exited ${result.exit}: ` +
                            result.stderr.trim().slice(0, 400),
                    )
                    process.exit(2)
                }
                let report
                try {
                    report = JSON.parse(fs.readFileSync(phaseFile, 'utf8'))
                } catch (error) {
                    console.error(`opt-compile-time: no phase report for ${program.name} ${optimizer.name} ${cache} run ${run}: ${error}`)
                    process.exit(2)
                }
                const phase = (report.phases ?? []).find((one) => one.name === 'pass' && one.detail === optimizer.camel)
                if (!phase) {
                    console.error(
                        `opt-compile-time: no pass phase "${optimizer.camel}" for ${program.name} ${cache} run ${run}: ` +
                            (report.phases ?? []).map((one) => `${one.name}:${one.detail}`).join(' '),
                    )
                    process.exit(2)
                }
                const record = {
                    program: program.name,
                    optimizer: optimizer.name,
                    cache,
                    run,
                    cpuNs: phase.cpu_ns,
                    wallNs: phase.wall_ns,
                    totalNs: report.total_ns,
                    peakRssKb: report.peak_rss_kb,
                    load: loadAverage() ?? before,
                }
                runs.push(record)
                runRecords.push(record)
                console.log(
                    `[${TAG}] run: ${program.name} ${optimizer.name} ${cache} #${run} cpu_ms=${(record.cpuNs / 1e6).toFixed(3)} ` +
                        `wall_ms=${(record.wallNs / 1e6).toFixed(3)} load=${record.load ?? 'n/a'}`,
                )
                // A short pause keeps one run's teardown from overlapping the next run's start.
                await sleep(100)
            }
            const cpu = runs.map((one) => one.cpuNs)
            const row = {
                program: program.name,
                nodes: program.nodes,
                optimizer: optimizer.name,
                cache,
                medianCpuNs: median(cpu),
                runsCpuNs: cpu,
                loads: runs.map((one) => one.load),
            }
            rows.push(row)
            console.log(
                `[${TAG}] row: ${program.name} ${optimizer.name} ${cache} median_cpu_ms=${(row.medianCpuNs / 1e6).toFixed(3)} ` +
                    `runs_ms=[${cpu.map((ns) => (ns / 1e6).toFixed(3)).join(', ')}] load=[${row.loads.map((l) => (l ?? 'n/a')).join(', ')}]`,
            )
        }
    }
}

console.log(`[${TAG}] summary (median CPU ms of the pass phase; cold/hot):`)
for (const program of programs) {
    const get = (optimizer, cache) => rows.find((row) => row.program === program.name && row.optimizer === optimizer && row.cache === cache)
    const optCold = get('opt::optimize', 'cold')
    const optHot = get('opt::optimize', 'hot')
    const cppCold = get('std::cxx::opt', 'cold')
    const cppHot = get('std::cxx::opt', 'hot')
    const ratio = (a, b) => (b && b.medianCpuNs > 0 ? (a.medianCpuNs / b.medianCpuNs).toFixed(2) : 'n/a')
    console.log(
        `[${TAG}] ${program.name} nodes=${program.nodes} opt::optimize(cold=${(optCold.medianCpuNs / 1e6).toFixed(3)}, hot=${(optHot.medianCpuNs / 1e6).toFixed(3)}) ` +
            `std::cxx::opt(cold=${(cppCold.medianCpuNs / 1e6).toFixed(3)}, hot=${(cppHot.medianCpuNs / 1e6).toFixed(3)}) ` +
            `ratio camel/cpp(cold=${ratio(optCold, cppCold)}, hot=${ratio(optHot, cppHot)})`,
    )
}

if (options.json) {
    const payload = {
        schema: 1,
        tool: 'opt-compile-time',
        generatedAt: new Date().toISOString(),
        host: os.hostname(),
        platform: process.platform,
        install: { path: install.camel, home: install.home, sha256: install.sha256, bytes: install.bytes, build: install.build },
        workDir,
        runsPerCombination: options.runs,
        metric: 'cpu_ns (user+sys) of the pass phase of the named optimizer, from --time-phases',
        programs: programs.map((one) => ({ name: one.name, file: path.join(programDir, `${one.name}.cml`), nodes: one.nodes, steps: one.steps })),
        rows,
        runs: runRecords,
    }
    fs.writeFileSync(path.resolve(options.json), JSON.stringify(payload, null, 2) + '\n')
    console.log(`[${TAG}] json: ${path.resolve(options.json)}`)
}
