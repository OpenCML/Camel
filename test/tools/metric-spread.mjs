#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// How steady is each performance metric? One program, run again and again, read four ways at once.
//
// A performance gate is only as good as the metric it reads: a figure that moves 40% with the
// machine's load cannot tell a regression from a busy neighbour. This tool runs a few fixed
// programs repeatedly, idle and under induced load, and reads each run as
//
//   counters  what the program itself reports and does not depend on the clock: the nodes the
//             bytecode interpreter executed (`std::fvm stats=`), the allocator's blocks, bytes and
//             collections (`std::profile gc_stats=1`), the graph size an optimiser pass left
//             (`std::stats`);
//   insn      retired user-space instructions (`perf stat -e instructions:u`), where the host lets
//             a process read its own counters; null with the reason otherwise;
//   cpu       the user + system CPU time of the run's process tree (test/tools/child-cpu.mjs);
//   wall      the elapsed time.
//
// and prints, per program and metric, the median, the relative spread (max - min over the median)
// and how far the loaded median moved from the idle one. The design that reads the result is
// docs/design/testing/stable-performance-metrics.cn.md.
//
//   node test/tools/metric-spread.mjs --camel out/latest/bin/camel [--root <tree>] [--runs 7]
//        [--load <workers>] [--only fib,gc,alloc,compile] [--json <file>]
//
// `--root` is the tree whose `test/cases` and `showcase` hold the programs (default: this one); it
// must be the tree the binary was built from. `--load N` starts N busy-loop processes for the loaded
// half (default: one per CPU; 0 skips the loaded half). It runs nothing else and writes only the
// JSON it is asked for. Run it on a machine you may load.

import { spawn, spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const WRAPPER = path.join(HERE, 'child-cpu.mjs')

function parseArgs(argv) {
    const options = { camel: null, root: path.resolve(HERE, '..', '..'), runs: 7, load: os.cpus().length, only: null, json: null }
    for (let i = 0; i < argv.length; i += 1) {
        const flag = argv[i]
        const value = () => argv[++i]
        if (flag === '--camel') options.camel = path.resolve(value())
        else if (flag === '--root') options.root = path.resolve(value())
        else if (flag === '--runs') options.runs = Number(value())
        else if (flag === '--load') options.load = Number(value())
        else if (flag === '--only') options.only = value().split(',')
        else if (flag === '--json') options.json = path.resolve(value())
        else throw new Error(`unknown argument '${flag}'`)
    }
    if (!options.camel) throw new Error('--camel <binary> is required')
    return options
}

const sum = (list) => list.reduce((a, b) => a + b, 0)

/** The programs: how to run one, and how to read its own counters out of what it printed. */
function programs(root, scratch) {
    const cases = path.join(root, 'test', 'cases', 'perf')
    const statsFile = path.join(scratch, 'fvm-stats.json')
    const gcCounters = (text) => {
        const out = {}
        const gc = text.match(/\[camel\] gc: .*requested=(\d+).*alloc_young_mb=([\d.]+)/)
        if (gc) {
            out.gc_requested = Number(gc[1])
            out.alloc_young_mb = Number(gc[2])
        }
        const blocks = text.match(/\[camel\] blocks: live=(\d+) bytes=(\d+) peak=(\d+) created=(\d+)/)
        if (blocks) out.blocks_created = Number(blocks[4])
        const bytecodes = text.match(/fvm_code_bytecodes=(\d+)/)
        if (bytecodes) out.bytecodes = Number(bytecodes[1])
        return out
    }
    const executed = () => {
        try {
            const doc = JSON.parse(fs.readFileSync(statsFile, 'utf8'))
            return { nodes_executed: sum(doc.graphs.map((graph) => graph.executed)) }
        } catch {
            return {}
        }
    }
    return {
        fib: {
            what: 'interpreter-bound: recursive fib(30) on the bytecode interpreter',
            argv: [path.join(cases, 'fib_recursive.cml'), `std::fvm stats=${statsFile}`],
            before: () => fs.rmSync(statsFile, { force: true }),
            counters: () => executed(),
        },
        gc: {
            what: 'collector-bound: a 2^10-leaf tree built 200 times under the generational collector',
            argv: ['--gc', 'kind=generational', path.join(cases, 'gc', 'build_tree.cml'), 'std::profile gc_stats=1 report=false hints=false', '--arg', 'depth=10', '--arg', 'reps=200', `std::fvm stats=${statsFile}`],
            before: () => fs.rmSync(statsFile, { force: true }),
            counters: (text) => ({ ...gcCounters(text), ...executed() }),
        },
        alloc: {
            what: 'allocator-bound: many small blocks, mark-sweep collector',
            argv: ['--gc', 'kind=mark-sweep', path.join(cases, 'gc', 'alloc_small.cml'), 'std::profile gc_stats=1 report=false hints=false', '--arg', 'reps=300000', `std::fvm stats=${statsFile}`],
            before: () => fs.rmSync(statsFile, { force: true }),
            counters: (text) => ({ ...gcCounters(text), ...executed() }),
        },
        compile: {
            what: 'compile-bound: the optimiser pipeline over the MCTS showcase, five fresh passes',
            argv: ['--timeit', 'std::opt/5', path.join(root, 'showcase', 'd4-mcts', 'search.cml'), '--arg', 'seed=42', '--arg', 'playouts=10', '--arg', 'position=XX.OO....'],
            before: () => {},
            counters: () => ({}),
            // One more, untimed run of the same program through the passes, for the graph the passes leave.
            sizeArgv: [path.join(root, 'showcase', 'd4-mcts', 'search.cml'), 'std::macro', 'std::opt', 'std::stats', 'std::fvm', '--arg', 'seed=42', '--arg', 'playouts=10', '--arg', 'position=XX.OO....'],
        },
    }
}

function run(camel, argv, env) {
    const started = process.hrtime.bigint()
    const result = spawnSync(process.execPath, [WRAPPER, '--', camel, ...argv], { encoding: 'utf8', env, maxBuffer: 1 << 28 })
    const wallMs = Number(process.hrtime.bigint() - started) / 1e6
    const reading = (result.stderr.match(/child-cpu: (\{.*\})/) || [])[1]
    let cpuMs = null
    try {
        cpuMs = reading ? JSON.parse(reading).cpu_ms : null
    } catch {
        cpuMs = null
    }
    return { wallMs, cpuMs, text: `${result.stdout}\n${result.stderr}`, status: result.status }
}

let perfProblem = null
function instructions(camel, argv, env) {
    if (perfProblem) return null
    const result = spawnSync('perf', ['stat', '-x,', '-e', 'instructions:u', '--', camel, ...argv], { encoding: 'utf8', env, maxBuffer: 1 << 28 })
    const line = (result.stderr || '').split('\n').find((text) => /instructions/.test(text) && /^\d/.test(text))
    if (!line) {
        perfProblem = (result.stderr || result.error?.message || 'perf printed no instructions line').split('\n').find(Boolean) || 'no reading'
        return null
    }
    return Number(line.split(',')[0])
}

function median(values) {
    const sorted = [...values].sort((a, b) => a - b)
    const mid = sorted.length >> 1
    return sorted.length % 2 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2
}

const spread = (values) => (median(values) === 0 ? 0 : (Math.max(...values) - Math.min(...values)) / median(values))

function startLoad(workers) {
    const children = []
    for (let i = 0; i < workers; i += 1) {
        children.push(spawn(process.execPath, ['-e', 'for(;;){}'], { stdio: 'ignore' }))
    }
    return () => children.forEach((child) => child.kill('SIGKILL'))
}

function measure(options, programTable, name, condition) {
    const program = programTable[name]
    const env = { ...process.env, CAMEL_HOME: process.env.CAMEL_HOME || path.resolve(path.dirname(options.camel), '..') }
    const rows = []
    for (let i = 0; i < options.runs; i += 1) {
        program.before()
        const ran = run(options.camel, program.argv, env)
        if (ran.status !== 0) throw new Error(`${name}: the program exited ${ran.status}: ${ran.text.slice(0, 400)}`)
        const row = { wall_ms: ran.wallMs, cpu_ms: ran.cpuMs, load1: os.loadavg()[0], ...program.counters(ran.text) }
        if (program.sizeArgv && i === 0) {
            const sized = run(options.camel, program.sizeArgv, env)
            const nodes = [...sized.text.matchAll(/GRAPH_STATS (\{.*\})/g)].map((match) => JSON.parse(match[1]))
            if (nodes.length > 0) {
                row.graph_nodes_after = nodes[nodes.length - 1].nodes
                row.graph_bytes_after = nodes[nodes.length - 1].bytes
            }
        } else if (program.sizeArgv) {
            row.graph_nodes_after = rows[0].graph_nodes_after
            row.graph_bytes_after = rows[0].graph_bytes_after
        }
        row.insn = instructions(options.camel, program.argv, env)
        rows.push(row)
    }
    return { condition, rows }
}

function summarise(results) {
    const lines = []
    for (const [name, byCondition] of Object.entries(results)) {
        const idle = byCondition.find((entry) => entry.condition === 'idle')
        const loaded = byCondition.find((entry) => entry.condition === 'loaded')
        const metrics = [...new Set(byCondition.flatMap((entry) => entry.rows.flatMap((row) => Object.keys(row))))].filter((key) => key !== 'load1')
        lines.push(`${name}`)
        lines.push(`  ${'metric'.padEnd(20)} ${'idle median'.padStart(14)} ${'idle spread'.padStart(12)} ${'loaded spread'.padStart(14)} ${'loaded/idle'.padStart(12)}`)
        for (const metric of metrics) {
            const series = (entry) => (entry ? entry.rows.map((row) => row[metric]).filter((value) => typeof value === 'number') : [])
            const a = series(idle)
            const b = series(loaded)
            if (a.length === 0) {
                lines.push(`  ${metric.padEnd(20)} ${'(no reading)'.padStart(14)}`)
                continue
            }
            const ratio = b.length ? (median(b) / median(a)).toFixed(3) : '-'
            lines.push(
                `  ${metric.padEnd(20)} ${median(a).toPrecision(8).padStart(14)} ${(spread(a) * 100).toFixed(2).padStart(11)}% ` +
                    `${(b.length ? `${(spread(b) * 100).toFixed(2)}%` : '-').padStart(14)} ${ratio.padStart(12)}`,
            )
        }
    }
    return lines.join('\n')
}

function main() {
    const options = parseArgs(process.argv.slice(2))
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'metric-spread-'))
    const table = programs(options.root, scratch)
    const names = options.only || Object.keys(table)
    const results = {}
    const conditions = options.load > 0 ? ['idle', 'loaded'] : ['idle']
    for (const name of names) results[name] = []
    for (const condition of conditions) {
        const stop = condition === 'loaded' ? startLoad(options.load) : () => {}
        try {
            for (const name of names) {
                console.log(`[metric-spread] ${condition}: ${name} (${table[name].what}) x${options.runs}`)
                results[name].push(measure(options, table, name, condition))
            }
        } finally {
            stop()
        }
    }
    fs.rmSync(scratch, { recursive: true, force: true })
    const report = {
        host: { cpus: os.cpus().length, platform: process.platform, release: os.release(), load_workers: options.load },
        instructions: perfProblem ? `not read: ${perfProblem}` : 'read with perf stat -e instructions:u',
        results,
    }
    if (options.json) fs.writeFileSync(options.json, JSON.stringify(report, null, 2) + '\n')
    console.log('')
    console.log(`host: ${report.host.cpus} cpus, ${report.host.release}, ${options.load} busy workers in the loaded half`)
    console.log(`instructions:u: ${report.instructions}`)
    console.log(summarise(results))
}

main()
