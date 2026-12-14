#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The experiment that sets the two limits of the performance ratio gate: how steady is a ratio?
//
// For a few target programs and a few baseline programs, it runs target and baseline in pairs and
// records the time of each, under three ways of pairing and in two conditions. A pair gives one
// ratio (target time over baseline time); the spread of the ratios over the pairs says how steady
// that way of taking the ratio is. The gate's limits are then about three times the steadiest
// ratio's spread (docs/design/testing/README.cn.md).
//
//   pairing     alternate   baseline, target, baseline, target, ...: each pair is a baseline run
//                           followed by a target run
//               duet        the two start together, each pinned to its own core
//               sequential  all the baseline runs, then all the target runs; pair i is run i of each
//   baseline    native-compute, native-memory   test/tools/perf-ratio/anchor.c, without and with its
//                           argument (the compute-bound form is the one the gate uses)
//               old-build   the same Camel program on a fixed older build (--old-camel)
//   condition   idle        the machine as it is
//               loaded      one busy-loop process per logical core for the whole condition
//   target      fib, mixsum, jit, compile   test/tools/perf-ratio/ and the cases of test/cases/linear and test/cases/tools/perf
//
//   node test/tools/perf-ratio/ratio-experiment.mjs --camel <install>/bin/camel --anchor <anchor binary>
//        --old-camel <older install>/bin/camel [--root <tree the camel was built from>] [--runs 9]
//        [--cores 2,3] [--only fib,mixsum] [--json <file>]
//
// `--cores` are the two cores the duet pairing pins to (default 2,3; Linux, needs `taskset`). It
// writes the raw pair times as JSON after every step, and prints the table at the end: per target,
// pairing and baseline, the spread of the ratio idle and loaded, the median ratio in each and the
// shift between them, in cpu time and in wall time, beside the spread of the target's own time.

import { spawn } from '../../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { median, spread } from '../../../scripts/lib/perf-ratio.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const WRAPPER = path.join(HERE, '..', 'child-cpu.mjs')

function parseArgs(argv) {
    const options = { camel: null, oldCamel: null, anchor: null, root: path.resolve(HERE, '..', '..', '..'), runs: 9, cores: [2, 3], only: null, json: null }
    for (let i = 0; i < argv.length; i += 1) {
        const flag = argv[i]
        const value = () => argv[++i]
        if (flag === '--camel') options.camel = path.resolve(value())
        else if (flag === '--old-camel') options.oldCamel = path.resolve(value())
        else if (flag === '--anchor') options.anchor = path.resolve(value())
        else if (flag === '--root') options.root = path.resolve(value())
        else if (flag === '--runs') options.runs = Number(value())
        else if (flag === '--cores') options.cores = value().split(',').map(Number)
        else if (flag === '--only') options.only = value().split(',')
        else if (flag === '--json') options.json = path.resolve(value())
        else throw new Error(`unknown argument '${flag}'`)
    }
    if (!options.camel || !options.anchor) throw new Error('--camel and --anchor are required')
    return options
}

const homeOf = (camel) => path.resolve(path.dirname(camel), '..')

function targets(root) {
    const cases = path.join(root, 'test', 'cases')
    const d4 = [path.join(root, 'showcase', 'd4-mcts', 'search.cml'), '--arg', 'seed=42', '--arg', 'playouts=10', '--arg', 'position=XX.OO....']
    return {
        fib: [path.join(cases, 'linear', 'fib_recursive.cml'), 'std::fvm'],
        mixsum: [path.join(HERE, 'mixsum.cml'), 'std::fvm'],
        jit: [path.join(HERE, 'mixsum.cml'), 'std::jit'],
        compile: ['--timeit', 'std::opt/2', ...d4],
    }
}

function run(job, core) {
    return new Promise((resolve) => {
        const prefix = core === null ? [] : ['taskset', '-c', String(core)]
        const argv = [...prefix, process.execPath, WRAPPER, '--', job.cmd, ...job.args]
        const started = process.hrtime.bigint()
        const child = spawn(argv[0], argv.slice(1), { env: job.env, stdio: ['ignore', 'ignore', 'pipe'] })
        let err = ''
        child.stderr.on('data', (chunk) => (err += chunk))
        child.on('close', () => {
            const wall = Number(process.hrtime.bigint() - started) / 1e6
            let cpu = null
            try {
                cpu = JSON.parse(err.match(/child-cpu: (\{.*\})/)[1]).cpu_ms
            } catch {
                cpu = null
            }
            resolve({ wall, cpu })
        })
    })
}

async function pairs(pairing, base, target, runs, cores) {
    const out = []
    if (pairing === 'sequential') {
        const a = []
        const b = []
        for (let i = 0; i < runs; i += 1) a.push(await run(base, null))
        for (let i = 0; i < runs; i += 1) b.push(await run(target, null))
        for (let i = 0; i < runs; i += 1) out.push({ a: a[i], b: b[i] })
    } else if (pairing === 'alternate') {
        for (let i = 0; i < runs; i += 1) {
            const a = await run(base, null)
            const b = await run(target, null)
            out.push({ a, b })
        }
    } else {
        for (let i = 0; i < runs; i += 1) {
            const [a, b] = await Promise.all([run(base, cores[0]), run(target, cores[1])])
            out.push({ a, b })
        }
    }
    return out
}

function startLoad(workers) {
    const children = []
    for (let i = 0; i < workers; i += 1) children.push(spawn(process.execPath, ['-e', 'for(;;){}'], { stdio: 'ignore' }))
    return () => children.forEach((child) => child.kill('SIGKILL'))
}

function report(results) {
    const pct = (value) => `${(value * 100).toFixed(0)}%`.padStart(5)
    for (const metric of ['cpu', 'wall']) {
        console.log(`\nratio of ${metric} time (target / baseline): spread idle, spread loaded, median idle, median loaded, loaded/idle`)
        console.log('baseline         pairing     target    idle   loaded   med-idle med-load  shift')
        const groups = new Map()
        for (const entry of results) {
            const key = `${entry.baseline}|${entry.pairing}|${entry.target}`
            groups.set(key, { ...(groups.get(key) || {}), [entry.condition]: entry })
        }
        for (const [key, group] of groups) {
            if (!group.idle || !group.loaded) continue
            const [baseline, pairing, target] = key.split('|')
            const ratio = (entry) => entry.pairs.map((pair) => pair.b[metric] / pair.a[metric])
            const idle = ratio(group.idle)
            const loaded = ratio(group.loaded)
            console.log(
                `${baseline.padEnd(16)} ${pairing.padEnd(11)} ${target.padEnd(8)} ${pct(spread(idle))} ${pct(spread(loaded))}   ` +
                    `${median(idle).toFixed(2).padStart(7)} ${median(loaded).toFixed(2).padStart(8)} ${(median(loaded) / median(idle)).toFixed(2).padStart(6)}`,
            )
        }
    }
    console.log('\nthe target alone (sequential runs): spread idle, spread loaded, median shift')
    for (const entry of results.filter((item) => item.pairing === 'sequential' && item.baseline === 'native-compute' && item.condition === 'idle')) {
        const loaded = results.find((item) => item.pairing === 'sequential' && item.baseline === 'native-compute' && item.condition === 'loaded' && item.target === entry.target)
        if (!loaded) continue
        for (const metric of ['cpu', 'wall']) {
            const a = entry.pairs.map((pair) => pair.b[metric])
            const b = loaded.pairs.map((pair) => pair.b[metric])
            console.log(`${entry.target.padEnd(8)} ${metric.padEnd(5)} ${pct(spread(a))} ${pct(spread(b))}  shift ${(median(b) / median(a)).toFixed(2)}`)
        }
    }
}

async function main() {
    const options = parseArgs(process.argv.slice(2))
    const table = targets(options.root)
    const names = options.only || Object.keys(table)
    const cameljob = (camel, argv) => ({ cmd: camel, args: argv, env: { ...process.env, CAMEL_HOME: homeOf(camel) } })
    const baselines = {
        'native-compute': () => ({ cmd: options.anchor, args: [], env: process.env }),
        'native-memory': () => ({ cmd: options.anchor, args: ['m'], env: process.env }),
    }
    if (options.oldCamel) baselines['old-build'] = (name) => cameljob(options.oldCamel, table[name])
    const results = []
    for (const condition of ['idle', 'loaded']) {
        const stop = condition === 'loaded' ? startLoad(os.cpus().length) : () => {}
        try {
            for (const baseline of Object.keys(baselines)) {
                for (const pairing of ['alternate', 'duet', 'sequential']) {
                    for (const target of names) {
                        const found = await pairs(pairing, baselines[baseline](target), cameljob(options.camel, table[target]), options.runs, options.cores)
                        results.push({ condition, baseline, pairing, target, pairs: found })
                        console.log(`done ${condition} ${baseline} ${pairing} ${target}`)
                        if (options.json) fs.writeFileSync(options.json, JSON.stringify(results))
                    }
                }
            }
        } finally {
            stop()
        }
    }
    report(results)
}

await main()
