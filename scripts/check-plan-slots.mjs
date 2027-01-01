// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The slot-row table of the redo (docs/internals/slot-ownership.cn.md), checked over
 * every graph of every case the tree has. The plan computes the table beside
 * the old rows and nothing executes it yet; this sweep is what makes the table a reading.
 *
 * `test::plan_refs` prints, per graph,
 *   PLAN_SLOTS <graph> rows <n> copy <n> move <n> drop <n> make <n> read <n> unpack <n>
 *     spread <n> checked yes|no passed yes|no reason <word|none>
 *   PLAN_SLOTS_REFUSED <graph> reason <word>       the generator refuses the graph by name
 *   PLAN_SLOTS_CLASS <graph> classes <a,b>        the edge reading's classes (`auditSlotTable`)
 * `checked no` is a graph the table was not built for: `reason` is the words that stopped it,
 * or the refusal word. `checked yes passed no` is a table that does not hold the static check (§9);
 * the pass prints its rows under PLAN_SLOTS_ROW for such a graph. The classes are the all-cases
 * reading of the edges the table leaves unanswered, which the check itself does not fail on.
 *
 * `std::nop` follows the reading so the case's own program is not run: this sweep reads tables,
 * not programs, and must not trip over a case that fails on purpose or needs its plan's arguments.
 * One case at a time, without the arguments its own plan gives it: a case whose compilation needs
 * those arguments cannot be read here and is counted as skipped, not as a graph without a table.
 *
 * A graph that reads open -- refused, failed, or with classes -- must be registered in
 * `check-plan-slots.exceptions.txt` next to this file, with the reading the sweep must get for it
 * and the shape that leaves it open. The sweep fails on a graph it reads open that is not in the
 * list (`PLAN_SLOTS_UNLISTED`), on a listed graph whose reading is not the one written there
 * (`PLAN_SLOTS_CHANGED`), and on a listed graph that no longer reads open (`PLAN_SLOTS_FIXED`):
 * the list only shrinks. The reading is `<class>[,<class>...]` with `;table-failed` when the table
 * fails the check too, or `refuse:<word>` for a graph the generator refuses. A line without a
 * reason is refused, so an entry cannot be added just to make the count zero.
 *
 *   PLAN_SLOTS_SWEEP cases=<n> read=<n> graphs=<n> checked=<n> passed=<n> failed=<n> uncovered=<n>
 *     skipped=<n> silent=<n>
 *   PLAN_SLOTS_COVERED <reason> graphs=<n>          one line per refusal word, most graphs first
 *   PLAN_SLOTS_CLASSED <class> graphs=<n>           one line per class, most graphs first
 *   PLAN_SLOTS_GAPS listed=<n> open=<n> class=<n> refused=<n> failed=<n>
 *     unlisted=<n> changed=<n> fixed=<n>
 *   PLAN_SLOTS_BAD <case>: <graph>: <reason>        a table that fails the check
 *   PLAN_SLOTS_UNLISTED <case>: <graph>: <reading>  an open graph not in the list
 *   PLAN_SLOTS_CHANGED <case>: <graph>: listed <reading>, read <reading>
 *   PLAN_SLOTS_FIXED <case>: <graph>: <reading>     a listed graph that no longer reads open
 *   PLAN_SLOTS_SILENT <case>
 * Exit 1 if a graph reads open outside the list, a listed reading changed, a listed graph reads
 * clean, or a compiled case printed no table. A graph the table refuses or leaves open as listed is
 * the sweep's reading of the list, not a failure.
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
const EXCEPTIONS = path.join(HERE, 'check-plan-slots.exceptions.txt')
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

/// The list beside this file: one open graph per line, `case <tab> graph <tab> reading <tab> why`.
function readExceptions() {
    if (!fs.existsSync(EXCEPTIONS)) {
        console.error(`check-plan-slots: ${path.relative(REPO, EXCEPTIONS)} is missing`)
        process.exit(2)
    }
    const listed = new Map()
    const lines = fs.readFileSync(EXCEPTIONS, 'utf8').split('\n')
    for (let i = 0; i < lines.length; ++i) {
        const line = lines[i].replace(/\r$/, '')
        if (line === '' || line.startsWith('#')) continue
        const fields = line.split('\t')
        if (fields.length !== 4 || fields.some((field) => field === '')) {
            console.error(
                `check-plan-slots: ${path.relative(REPO, EXCEPTIONS)}:${i + 1}: ` +
                    'an entry needs the case, the graph, the reading and the reason, tab separated')
            process.exit(2)
        }
        const [file, graph, reading, why] = fields
        if (!fs.existsSync(path.join(REPO, file))) {
            console.error(
                `check-plan-slots: ${path.relative(REPO, EXCEPTIONS)}:${i + 1}: ` +
                    `${file} is no such case`)
            process.exit(2)
        }
        const key = `${file}\t${graph}`
        if (listed.has(key)) {
            console.error(
                `check-plan-slots: ${path.relative(REPO, EXCEPTIONS)}:${i + 1}: ` +
                    `${graph} of ${file} is listed twice`)
            process.exit(2)
        }
        listed.set(key, reading)
    }
    return listed
}

/// The tables of one case: the summary line, the refusal word and the audit classes of each graph.
function tablesOf(stdout) {
    const graphs = new Map()
    const uncovered = []
    // A graph's name can hold spaces, even the word `reason` or `classes` (a closure or function
    // named so), so the fields are read from the fixed shape of the line and the name is what
    // precedes them.
    const shape =
        /^PLAN_SLOTS (?<graph>.*) rows \d+ copy \d+ move \d+ drop \d+ make \d+ read \d+ unpack \d+ spread \d+ checked (?<checked>yes|no) passed (?<passed>yes|no) reason (?<reason>.*)$/
    const refused = /^PLAN_SLOTS_REFUSED (?<graph>.*) reason (?<reason>.*)$/
    const classified =
        /^PLAN_SLOTS_CLASS (?<graph>.*) classes (?<classes>[A-Za-z0-9_:,+-]+)(?: reason (?<reason>.*))?$/
    const entry = (graph) => {
        if (!graphs.has(graph)) {
            graphs.set(graph, { graph, checked: '', passed: '', reason: '', refusal: '', classes: [] })
        }
        return graphs.get(graph)
    }
    let unparsed = 0
    let summaries = 0
    for (const line of stdout.split('\n')) {
        if (line.startsWith('PLAN_SLOTS_REFUSED ')) {
            const fields = line.match(refused)
            if (fields === null) {
                ++unparsed
                continue
            }
            entry(fields.groups.graph).refusal = fields.groups.reason
        } else if (line.startsWith('PLAN_SLOTS_CLASS ')) {
            const fields = line.match(classified)
            if (fields === null) {
                ++unparsed
                continue
            }
            const classes = fields.groups.classes.split(',').filter((word) => word !== '')
            entry(fields.groups.graph).classes = classes
        } else if (line.startsWith('PLAN_SLOTS ')) {
            if (!line.includes(' checked ')) continue
            const fields = line.match(shape)
            if (fields === null) {
                ++unparsed
                continue
            }
            const graph = entry(fields.groups.graph)
            graph.checked = fields.groups.checked
            graph.passed = fields.groups.passed
            graph.reason = fields.groups.reason === 'none' ? '' : fields.groups.reason
            ++summaries
            if (graph.checked === 'no') uncovered.push(graph.refusal || graph.reason || 'unknown')
        }
    }
    return { graphs, summaries, uncovered, unparsed }
}

/// What the sweep read of one graph: clean, or the reading an exception line must name.
function readingOf(graph) {
    if (graph.checked !== 'yes') {
        return `refuse:${graph.refusal || graph.reason || 'unknown'}`
    }
    const classes = [...graph.classes].sort().join(',')
    if (graph.passed === 'no') {
        return classes === '' ? 'table-failed' : `${classes};table-failed`
    }
    return classes
}

async function main() {
    const binary = camelBinary()
    const files = (await casesUnder(CASES)).sort()
    const listed = readExceptions()
    const bad = []
    const silent = []
    const open = []
    const unparsedCases = []
    const uncoveredByReason = new Map()
    const classedByClass = new Map()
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
            const rel = path.relative(REPO, file).replace(/\\/g, '/')
            const cwd = path.join(RUN_ROOT, path.relative(CASES, file).replace(/[\\/]/g, '__'))
            fs.mkdirSync(cwd, { recursive: true })
            const result = await run(
                binary,
                ['--cache-dir', CACHE_ROOT, file, 'test::plan_refs', 'std::nop'],
                cwd)
            dropTree(cwd)
            const { graphs: ofCase, summaries, uncovered, unparsed } = tablesOf(result.stdout)
            if (summaries === 0) {
                if (result.code === 0) {
                    silent.push(rel)
                } else {
                    skipped += 1
                }
                continue
            }
            read += 1
            graphs += summaries
            for (const reason of uncovered) {
                uncoveredByReason.set(reason, (uncoveredByReason.get(reason) || 0) + 1)
            }
            if (unparsed !== 0) unparsedCases.push(`${rel}: ${unparsed} line(s)`)
            for (const graph of ofCase.values()) {
                if (graph.checked === 'yes') {
                    checked += 1
                    if (graph.passed === 'yes') passed += 1
                    else bad.push(`${rel}: ${graph.graph}: ${graph.reason || 'unknown'}`)
                }
                for (const word of graph.classes) {
                    classedByClass.set(word, (classedByClass.get(word) || 0) + 1)
                }
                const reading = readingOf(graph)
                if (reading !== '') open.push({ key: `${rel}\t${graph.graph}`, rel, graph: graph.graph, reading })
            }
        }
    }
    await Promise.all(Array.from({ length: Math.min(CONCURRENCY, files.length) }, worker))
    if (!process.env.CAMEL_TEST_TMPDIR) dropTree(RUN_ROOT)

    const seen = new Set()
    const unlisted = []
    const changed = []
    for (const gap of open) {
        seen.add(gap.key)
        if (!listed.has(gap.key)) {
            unlisted.push(`${gap.rel}: ${gap.graph}: ${gap.reading}`)
            continue
        }
        if (listed.get(gap.key) !== gap.reading) {
            changed.push(`${gap.rel}: ${gap.graph}: listed ${listed.get(gap.key)}, read ${gap.reading}`)
        }
    }
    const fixed = []
    for (const [key, reading] of listed) {
        if (!seen.has(key)) {
            const [file, graph] = key.split('\t')
            fixed.push(`${file}: ${graph}: ${reading}`)
        }
    }

    const uncovered = [...uncoveredByReason.values()].reduce((a, b) => a + b, 0)
    const refused = open.filter((gap) => gap.reading.startsWith('refuse:')).length
    console.log(
        `PLAN_SLOTS_SWEEP cases=${files.length} read=${read} graphs=${graphs} checked=${checked} ` +
            `passed=${passed} failed=${bad.length} uncovered=${uncovered} skipped=${skipped} ` +
            `silent=${silent.length}`)
    const reasons = [...uncoveredByReason.entries()].sort((a, b) => b[1] - a[1])
    for (const [reason, count] of reasons) console.log(`PLAN_SLOTS_COVERED ${reason} graphs=${count}`)
    const classed = [...classedByClass.entries()].sort((a, b) => b[1] - a[1])
    for (const [word, count] of classed) console.log(`PLAN_SLOTS_CLASSED ${word} graphs=${count}`)
    console.log(
        `PLAN_SLOTS_GAPS listed=${listed.size} open=${open.length} class=${open.length - refused} ` +
            `refused=${refused} failed=${bad.length} unlisted=${unlisted.length} ` +
            `changed=${changed.length} fixed=${fixed.length}`)
    for (const line of bad) console.log(`PLAN_SLOTS_BAD ${line}`)
    for (const line of unlisted) console.log(`PLAN_SLOTS_UNLISTED ${line}`)
    for (const line of changed) console.log(`PLAN_SLOTS_CHANGED ${line}`)
    for (const line of fixed) console.log(`PLAN_SLOTS_FIXED ${line}`)
    for (const line of unparsedCases) console.log(`PLAN_SLOTS_UNPARSED ${line}`)
    for (const file of silent) console.log(`PLAN_SLOTS_SILENT ${file}`)
    const clean =
        unlisted.length === 0 &&
        changed.length === 0 &&
        fixed.length === 0 &&
        unparsedCases.length === 0 &&
        silent.length === 0 &&
        read > 0
    if (clean) {
        console.log('every open graph is the one on the list, and every other graph reads clean')
        process.exit(0)
    }
    process.exit(1)
}

main().catch((error) => {
    console.error(`check-plan-slots: ${error?.stack || error}`)
    process.exit(2)
})
