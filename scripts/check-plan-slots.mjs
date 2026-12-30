// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The new slot table of the redo (docs/internals/slot-ownership.cn.md), checked over
 * every graph of every case the tree has. The plan computes the table beside
 * the old rows and nothing executes it yet; this sweep is what makes the table a reading.
 *
 * `test::plan_refs` prints, per graph,
 *   PLAN_SLOTS <graph> rows <n> copy <n> move <n> drop <n> make <n> read <n> unpack <n>
 *     spread <n> checked yes|no passed yes|no reason <word|none>
 * `checked no` is a graph the table was not computed for yet, and `reason` is the construct that
 * stopped it (`loop`, `branch`, `join`, `fork`, `capture`, `fill`, `packed`, ...). `checked yes
 * passed no` is a table that does not hold the static check (§9): the sweep prints its rows under
 * PLAN_SLOTS_ROW (the pass prints them only for a graph that failed).
 *
 * One case at a time, without the arguments its own plan gives it: a case whose compilation needs
 * those arguments cannot be read here and is counted as skipped, not as a graph without a table.
 *
 *   PLAN_SLOTS_SWEEP cases=<n> read=<n> graphs=<n> checked=<n> passed=<n> failed=<n> uncovered=<n>
 *     skipped=<n> silent=<n>
 *   PLAN_SLOTS_COVERED <reason> graphs=<n>          one line per refusal word, most graphs first
 *   PLAN_SLOTS_BAD <case>: <graph>: <reason>
 * Exit 1 if a table was checked and did not pass, or a compiled case printed no table. A graph the
 * table does not answer for yet is the sweep's reading and not a failure (no back end enables the
 * table yet).
 */

import { readdir } from 'node:fs/promises'
import { spawn } from './lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { tempDir } from './lib/temp-dir.mjs'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.dirname(HERE)
const CASES = path.join(REPO, 'test', 'cases')
const CONCURRENCY = Number(process.env.PLAN_SLOTS_JOBS || 8)
const TIMEOUT_MS = Number(process.env.PLAN_SLOTS_TIMEOUT_MS || 20000)
// A directory per case, for the reason check-plan-refs.mjs gives: a case that writes a relative path
// writes it beside its own process, and two cases write the same file name.
const RUN_ROOT = tempDir('camel-plan-slots-')
// The module cache goes under the same scratch, for the reason check-plan-refs.mjs gives: a case
// that imports a module under `test/cases` would otherwise cache it in `__cmc__/` beside the
// module's source, in the checkout.
const CACHE_ROOT = path.join(RUN_ROOT, '__cmc__')

function camelBinary() {
    if (process.env.CAMEL_BIN) return process.env.CAMEL_BIN
    const home = process.env.CAMEL_HOME
    if (!home) {
        console.error('check-plan-slots: CAMEL_HOME is not set and CAMEL_BIN is empty')
        process.exit(2)
    }
    return path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
}

async function casesUnder(directory) {
    const found = []
    for (const entry of (await readdir(directory, { withFileTypes: true })).sort((a, b) =>
        a.name.localeCompare(b.name))) {
        const full = path.join(directory, entry.name)
        if (entry.isDirectory()) {
            found.push(...(await casesUnder(full)))
        } else if (entry.name.endsWith('.cml')) {
            found.push(full)
        }
    }
    return found
}

function run(binary, args, cwd) {
    return new Promise((resolve) => {
        const child = spawn(binary, args, { cwd, stdio: ['ignore', 'pipe', 'pipe'] })
        let stdout = ''
        let stderr = ''
        const timer = setTimeout(() => {
            child.kill('SIGKILL')
            resolve({ timedOut: true, code: null, stdout, stderr })
        }, TIMEOUT_MS)
        child.stdout.on('data', (chunk) => {
            stdout += chunk
        })
        child.stderr.on('data', (chunk) => {
            stderr += chunk
        })
        child.on('error', (error) => {
            clearTimeout(timer)
            resolve({ timedOut: false, code: -1, stdout, stderr: String(error) })
        })
        child.on('close', (code) => {
            clearTimeout(timer)
            resolve({ timedOut: false, code, stdout, stderr })
        })
    })
}

function dropTree(dir) {
    try {
        fs.rmSync(dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
    } catch (error) {
        if (!['EBUSY', 'EPERM', 'ENOTEMPTY'].includes(error?.code)) throw error
    }
}

/// The tables of one case: its summary lines, the graphs the table refused, and the checked graphs
/// that failed.
function tablesOf(stdout) {
    const summaries = []
    const uncovered = []
    const failed = []
    // A graph's name can hold spaces and even the word `reason` (a closure or function named so),
    // so the fields are read from the fixed shape of the line and the name is what precedes them.
    const shape =
        /^PLAN_SLOTS (?<graph>.*) rows \d+ copy \d+ move \d+ drop \d+ make \d+ read \d+ unpack \d+ spread \d+ checked (?<checked>yes|no) passed (?<passed>yes|no) reason (?<reason>.*)$/
    for (const line of stdout.split('\n')) {
        if (!line.startsWith('PLAN_SLOTS ')) continue
        if (!line.includes(' checked ')) continue
        summaries.push(line)
        const fields = line.match(shape)
        if (fields === null) {
            uncovered.push('unknown')
            continue
        }
        const graph = fields.groups.graph
        const reason = fields.groups.reason === 'none' ? '' : fields.groups.reason
        if (fields.groups.checked === 'no') {
            uncovered.push(reason || 'unknown')
        } else if (fields.groups.passed === 'no') {
            failed.push(`${graph}: ${reason || 'unknown'}`)
        }
    }
    return { summaries, uncovered, failed }
}

async function main() {
    const binary = camelBinary()
    const files = (await casesUnder(CASES)).sort()
    const bad = []
    const silent = []
    const uncoveredByReason = new Map()
    let read = 0
    let graphs = 0
    let checked = 0
    let passed = 0
    let skipped = 0

    let next = 0
    async function worker() {
        for (;;) {
            const index = next++
            if (index >= files.length) return
            const file = files[index]
            const cwd = path.join(RUN_ROOT, path.relative(CASES, file).replace(/[\\/]/g, '__'))
            fs.mkdirSync(cwd, { recursive: true })
            const result = await run(binary, ['--cache-dir', CACHE_ROOT, file, 'test::plan_refs'], cwd)
            dropTree(cwd)
            const { summaries, uncovered, failed } = tablesOf(result.stdout)
            if (summaries.length === 0) {
                if (result.code === 0) {
                    silent.push(path.relative(REPO, file))
                } else {
                    skipped += 1
                }
                continue
            }
            read += 1
            graphs += summaries.length
            for (const reason of uncovered) {
                uncoveredByReason.set(reason, (uncoveredByReason.get(reason) || 0) + 1)
            }
            checked += summaries.length - uncovered.length
            passed += summaries.length - uncovered.length - failed.length
            for (const line of failed) {
                bad.push(`${path.relative(REPO, file)}: ${line}`)
            }
        }
    }
    await Promise.all(Array.from({ length: Math.min(CONCURRENCY, files.length) }, worker))
    if (!process.env.CAMEL_TEST_TMPDIR) dropTree(RUN_ROOT)

    const uncovered = [...uncoveredByReason.values()].reduce((a, b) => a + b, 0)
    console.log(
        `PLAN_SLOTS_SWEEP cases=${files.length} read=${read} graphs=${graphs} checked=${checked} ` +
            `passed=${passed} failed=${bad.length} uncovered=${uncovered} skipped=${skipped} ` +
            `silent=${silent.length}`)
    const reasons = [...uncoveredByReason.entries()].sort((a, b) => b[1] - a[1])
    for (const [reason, count] of reasons) console.log(`PLAN_SLOTS_COVERED ${reason} graphs=${count}`)
    for (const line of bad) console.log(`PLAN_SLOTS_BAD ${line}`)
    for (const file of silent) console.log(`PLAN_SLOTS_SILENT ${file}`)
    if (bad.length === 0 && silent.length === 0 && read > 0) {
        console.log('every graph of every case that compiles has a checked table')
        process.exit(0)
    }
    process.exit(1)
}

main().catch((error) => {
    console.error(`check-plan-slots: ${error?.stack || error}`)
    process.exit(2)
})
