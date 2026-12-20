#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The front-end rewrite compares the old front end with the new one per case: the canonical graph
// must be the same bytes, and the diagnostics must have the same name and position. This tool
// records one side of that comparison and compares two recordings. It only compiles to the graph
// and drops it (`std::jgir canonical=true`, `std::nop`); it never runs a program.
//
//   node scripts/fe-snapshot.mjs take --out <directory> [--plan <plan>]... [--case <case>]...
//        [--camel <install>] [--jobs <n>] [--timeout-ms <n>]
//   node scripts/fe-snapshot.mjs compare --before <directory> --after <directory> [--json <file>]
//
// `take` records every Camel compile case the named plans reach (or the named cases), once per
// case file. An entry is one when its tool is `camel` and it does not expect a signal: another
// tool's `case` is that tool's input, and an entry expecting a signal is a runtime abort, not a
// compile. With no `--plan` and no `--case` it walks every plan under `test/plans`, so the
// recording includes slow tests as well. Each case is run as
//
//   camel --diag-format json --color never --max-errors 0 <case> "std::jgir canonical=true" std::nop
//
// The graph is the exact standard output; it is compared byte for byte. The diagnostics array is
// read from standard error, normalised to the diagnostic's name and its source position, and sorted
// by that position; that list is compared separately from the graph. A snapshot is a reading, not
// source: write it outside the repository (for example under a temporary readings directory).
//
// A case that reports compile errors is an ordinary snapshot: it has no graph and a non-empty
// diagnostics list. `take` exits 1 only when a case could not be read as a snapshot (a tool failure,
// a timeout, or standard error with no diagnostics array), and `compare` exits 1 when any case
// differs or is present on only one side.

import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawn } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { loadPlanTests, expandSweeps } from '../test/tools/run-tests.mjs'
import { takeCamel } from '../test/tools/camel-arg.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const NAME = 'fe-snapshot'
const SNAPSHOT_FORMAT = 'camel-front-end-snapshot/1'
const COMPARISON_FORMAT = 'camel-front-end-comparison/1'
const DEFAULT_JOBS = 8
const DEFAULT_TIMEOUT_MS = 120000

const usage = (message) => {
    if (message) console.error(`${NAME}: ${message}`)
    console.error(
        `usage: node scripts/fe-snapshot.mjs take --out <directory> [--plan <plan>]... [--case <case>]...`,
    )
    console.error(`                                  [--camel <install>] [--jobs <n>] [--timeout-ms <n>]`)
    console.error(
        `       node scripts/fe-snapshot.mjs compare --before <directory> --after <directory> [--json <file>]`,
    )
    process.exit(2)
}

const takeUsage = (message) => usage(message)
const sha256 = (bytes) => crypto.createHash('sha256').update(bytes).digest('hex')
const forward = (pathText) => pathText.split(path.sep).join('/')

function walkPlans(entry) {
    const found = []
    if (!fs.existsSync(entry)) return found
    const stat = fs.statSync(entry)
    if (stat.isFile()) {
        if (entry.endsWith('.plan.toml')) found.push(path.resolve(entry))
        return found
    }
    for (const item of fs.readdirSync(entry, { withFileTypes: true })) {
        const full = path.join(entry, item.name)
        if (item.isDirectory()) found.push(...walkPlans(full))
        else if (item.name.endsWith('.plan.toml')) found.push(path.resolve(full))
    }
    return found
}

function readPlanList(args) {
    if (args.length === 0) return walkPlans(path.join(ROOT, 'test', 'plans'))
    const plans = []
    for (const arg of args) {
        const target = path.resolve(ROOT, arg)
        const found = walkPlans(target)
        if (found.length === 0) usage(`no plan file at ${arg}`)
        plans.push(...found)
    }
    return plans
}

/**
 * Whether an entry names a Camel compile case: its tool is camel and it does not expect a signal.
 * Another tool's `case` is that tool's input, and an entry expecting a signal is a runtime abort,
 * not a compile snapshot.
 */
function isCamelCompileCase(test) {
    return (test.tool || 'camel') === 'camel' && !test.expect_signal
}

/** A plan's case is relative to the plan file that declares it; a sweep already resolved it. */
function caseOfTest(test, planPath) {
    if (typeof test.case !== 'string' || test.case === '') return null
    if (path.isAbsolute(test.case)) return path.normalize(test.case)
    return path.resolve(ROOT, path.dirname(test.__planPath ? path.resolve(ROOT, test.__planPath) : planPath), test.case)
}

/** The case files the selected plans reach, one entry per file, in a stable order. */
function casesFromPlans(planPaths) {
    const found = new Map()
    for (const planPath of planPaths) {
        let tests
        let sweeps
        try {
            const loaded = loadPlanTests(planPath)
            tests = loaded.tests
            sweeps = expandSweeps(loaded.doc, planPath)
        } catch (error) {
            console.error(`${NAME}: ${forward(path.relative(ROOT, planPath))}: ${error.message}`)
            process.exit(2)
        }
        for (const test of [...tests, ...sweeps]) {
            if (!isCamelCompileCase(test)) continue
            const absolute = caseOfTest(test, planPath)
            if (absolute === null) continue
            found.set(absolute, true)
        }
    }
    return [...found.keys()]
}

function caseKey(absolute) {
    const relative = path.relative(ROOT, absolute)
    if (relative === '' || relative.startsWith('..') || path.isAbsolute(relative)) {
        console.error(`${NAME}: case ${absolute} is outside the repository`)
        process.exit(2)
    }
    return forward(relative)
}

function parsePlanTests(planPaths) {
    const cases = new Map()
    for (const absolute of casesFromPlans(planPaths)) cases.set(caseKey(absolute), absolute)
    return cases
}

function parseIntOption(value, option, { minimum = 1 } = {}) {
    if (!/^\d+$/.test(value || '')) usage(`${option} needs a whole number`)
    const parsed = Number(value)
    if (parsed < minimum) usage(`${option} must be at least ${minimum}`)
    return parsed
}

/**
 * Which build an install is: the revision and source fingerprint its build stamped
 * (`out/<tag>/build-info.json`, written by `scripts/common.js: writeBuildInfo`). A snapshot records
 * it so the reading can be traced to its install and taken again from the same one; null fields
 * when the install carries no stamp.
 */
function installIdentity(install) {
    try {
        const info = JSON.parse(fs.readFileSync(path.join(install, 'build-info.json'), 'utf8'))
        return { revision: info.revision ?? null, dirty: info.dirty ?? null, fingerprint: info.fingerprint ?? null }
    } catch {
        return { revision: null, dirty: null, fingerprint: null }
    }
}

function oneRun(camel, install, caseFile, timeoutMs) {
    return new Promise((resolve) => {
        const child = spawn(
            camel,
            [
                // Every unit is compiled: a snapshot of the front end compares what the front end builds,
                // and a cache hit hands back a body built earlier (by another tree, or another run of this
                // one). It also keeps the run from writing `__cmc__` files into the case directories.
                '--no-cache',
                '--diag-format',
                'json',
                '--color',
                'never',
                '--max-errors',
                '0',
                caseFile,
                'std::jgir canonical=true',
                'std::nop',
            ],
            {
                cwd: ROOT,
                env: { ...process.env, CAMEL_HOME: install },
                stdio: ['ignore', 'pipe', 'pipe'],
                windowsHide: true,
            },
        )
        const out = []
        const err = []
        let settled = false
        let timedOut = false
        const settle = (reading) => {
            if (settled) return
            settled = true
            clearTimeout(timer)
            resolve(reading)
        }
        const timer = setTimeout(() => {
            timedOut = true
            child.kill()
            settle({ code: null, signal: 'timeout', stdout: Buffer.concat(out), stderr: Buffer.concat(err).toString('utf8'), timedOut: true })
        }, timeoutMs)
        child.stdout.on('data', (chunk) => out.push(chunk))
        child.stderr.on('data', (chunk) => err.push(chunk))
        child.on('error', (error) => settle({ code: null, signal: null, error: error.message, stdout: Buffer.alloc(0), stderr: '' }))
        child.on('close', (code, signal) =>
            settle({
                code,
                signal,
                stdout: Buffer.concat(out),
                stderr: Buffer.concat(err).toString('utf8'),
                timedOut,
            }),
        )
    })
}

/** The diagnostics array the JSON form writes last on standard error; null when there is none. */
function diagnosticsArray(stderr) {
    if (stderr.trim() === '') return []
    for (let at = stderr.lastIndexOf('['); at >= 0; ) {
        try {
            const parsed = JSON.parse(stderr.slice(at).trim())
            if (Array.isArray(parsed)) return parsed
        } catch {
            // A bracket in the text before the report is not the report.
        }
        at = at === 0 ? -1 : stderr.lastIndexOf('[', at - 1)
    }
    return null
}

function normaliseDiagnostics(items) {
    return items
        .map((item) => {
            const range = item.range || {}
            const start = range.start || {}
            const end = range.end || {}
            const rawPath = (item.data && item.data.modulePath) || ''
            const absolute = rawPath ? path.resolve(ROOT, rawPath) : ''
            const relative = absolute ? forward(path.relative(ROOT, absolute)) : ''
            return {
                name: (item.data && item.data.name) || item.code || '',
                path: relative.startsWith('..') || relative === '' ? rawPath : relative,
                start: { line: Number(start.line ?? 0), character: Number(start.character ?? 0) },
                end: { line: Number(end.line ?? 0), character: Number(end.character ?? 0) },
            }
        })
        .sort((a, b) => {
            for (const part of [
                [a.path, b.path],
                [a.start.line, b.start.line],
                [a.start.character, b.start.character],
                [a.end.line, b.end.line],
                [a.end.character, b.end.character],
                [a.name, b.name],
            ]) {
                if (part[0] < part[1]) return -1
                if (part[0] > part[1]) return 1
            }
            return 0
        })
}

function readSnapshot(directory) {
    const manifestPath = path.join(directory, 'manifest.json')
    if (!fs.existsSync(manifestPath)) usage(`no snapshot manifest at ${manifestPath}`)
    const manifest = JSON.parse(fs.readFileSync(manifestPath, 'utf8'))
    if (manifest.format !== SNAPSHOT_FORMAT) usage(`${manifestPath}: unknown snapshot format`)
    return manifest
}

function graphPath(directory, casePath) {
    return path.join(directory, 'graphs', ...casePath.split('/'))
}

function diagnosticsPath(directory, casePath) {
    return path.join(directory, 'diagnostics', ...`${casePath}.json`.split('/'))
}

async function take(args) {
    const taken = takeCamel(args, ROOT, takeUsage)
    const options = { out: null, plans: [], cases: [], jobs: DEFAULT_JOBS, timeoutMs: DEFAULT_TIMEOUT_MS }
    for (let i = 0; i < taken.rest.length; i++) {
        const arg = taken.rest[i]
        const value = () => {
            if (i + 1 >= taken.rest.length) usage(`${arg} needs a value`)
            return taken.rest[++i]
        }
        if (arg === '--out') options.out = path.resolve(value())
        else if (arg === '--plan') options.plans.push(value())
        else if (arg === '--case') options.cases.push(value())
        else if (arg === '--jobs') options.jobs = parseIntOption(value(), '--jobs')
        else if (arg === '--timeout-ms') options.timeoutMs = parseIntOption(value(), '--timeout-ms')
        else usage(`unknown argument ${arg}`)
    }
    if (options.out === null) usage('take needs --out <directory>')
    const camel = taken.camel
    if (!fs.existsSync(camel)) usage(`no camel binary at ${camel}: --camel names the install to measure, or build this tree once`)
    const install = path.dirname(path.dirname(camel))

    const selected = new Map()
    if (options.plans.length > 0) {
        for (const [key, absolute] of parsePlanTests(readPlanList(options.plans))) selected.set(key, absolute)
    }
    if (options.cases.length > 0) {
        for (const arg of options.cases) {
            const absolute = path.resolve(ROOT, arg)
            if (!fs.existsSync(absolute)) usage(`no case at ${arg}`)
            selected.set(caseKey(absolute), absolute)
        }
    }
    if (options.plans.length === 0 && options.cases.length === 0) {
        for (const [key, absolute] of parsePlanTests(readPlanList([]))) selected.set(key, absolute)
    }
    if (selected.size === 0) usage('the selected plans reach no case')

    const cases = [...selected.keys()].sort()
    fs.mkdirSync(options.out, { recursive: true })
    fs.mkdirSync(path.join(options.out, 'graphs'), { recursive: true })
    fs.mkdirSync(path.join(options.out, 'diagnostics'), { recursive: true })

    const entries = new Map()
    const failures = []
    let next = 0
    const worker = async () => {
        while (next < cases.length) {
            const key = cases[next++]
            const reading = await oneRun(camel, install, selected.get(key), options.timeoutMs)
            const diagnostics = diagnosticsArray(reading.stderr)
            const parsed = diagnostics !== null
            const normalised = parsed ? normaliseDiagnostics(diagnostics) : []
            const graph = reading.stdout.length > 0 ? reading.stdout : null
            const diagnosticsFile = {
                diagnostics: normalised,
                stderr: parsed ? null : reading.stderr,
            }
            const graphFile = graphPath(options.out, key)
            const diagnosticsOut = diagnosticsPath(options.out, key)
            fs.mkdirSync(path.dirname(graphFile), { recursive: true })
            fs.mkdirSync(path.dirname(diagnosticsOut), { recursive: true })
            if (graph !== null) fs.writeFileSync(graphFile, graph)
            else if (fs.existsSync(graphFile)) fs.unlinkSync(graphFile)
            fs.writeFileSync(diagnosticsOut, `${JSON.stringify(diagnosticsFile, null, 2)}\n`)

            const entry = {
                case: key,
                graph: graph !== null,
                exit: reading.code,
                signal: reading.signal || null,
                diagnostics: normalised.length,
                parsed,
            }
            if (graph !== null) entry.graphSha256 = sha256(graph)
            entry.diagnosticsSha256 = sha256(JSON.stringify(normalised))
            entries.set(key, entry)

            if (!parsed || reading.error || reading.timedOut) {
                const why = reading.error || (reading.timedOut ? `timed out after ${options.timeoutMs} ms` : 'standard error had no diagnostics array')
                failures.push({ case: key, why })
            }
        }
    }
    await Promise.all(Array.from({ length: Math.min(options.jobs, cases.length) }, () => worker()))

    const manifest = {
        format: SNAPSHOT_FORMAT,
        install: installIdentity(install),
        cases: cases.map((key) => entries.get(key)),
    }
    fs.writeFileSync(path.join(options.out, 'manifest.json'), `${JSON.stringify(manifest, null, 2)}\n`)

    const graphs = manifest.cases.filter((entry) => entry.graph).length
    const empty = manifest.cases.filter((entry) => entry.diagnostics === 0 && entry.parsed).length
    console.log(
        `${NAME}: recorded ${cases.length} case(s): ${graphs} graph(s), ${cases.length - graphs} without a graph, ${empty} with no diagnostic`,
    )
    for (const failure of failures) console.error(`${NAME}: ${failure.case}: ${failure.why}`)
    if (failures.length > 0) {
        console.error(`${NAME}: ${failures.length} case(s) did not produce a snapshot`)
        process.exit(1)
    }
}

function sameDiagnostic(a, b) {
    return JSON.stringify(a) === JSON.stringify(b)
}

function diagnosticDifference(before, after) {
    const remaining = after.slice()
    const removed = []
    for (const item of before) {
        const at = remaining.findIndex((candidate) => sameDiagnostic(item, candidate))
        if (at >= 0) remaining.splice(at, 1)
        else removed.push(item)
    }
    return { added: remaining, removed }
}

function firstDifference(before, after) {
    const length = Math.min(before.length, after.length)
    for (let i = 0; i < length; i++) {
        if (before[i] !== after[i]) return i
    }
    return before.length === after.length ? -1 : length
}

function readGraph(directory, entry) {
    const file = graphPath(directory, entry.case)
    if (!entry.graph) return null
    if (!fs.existsSync(file)) usage(`${entry.case}: the manifest names a graph at ${file}, which is missing`)
    return fs.readFileSync(file)
}

function readDiagnostics(directory, entry) {
    const file = diagnosticsPath(directory, entry.case)
    if (!fs.existsSync(file)) usage(`${entry.case}: the diagnostics file ${file} is missing`)
    return JSON.parse(fs.readFileSync(file, 'utf8'))
}

function compare(args) {
    let beforeDir = null
    let afterDir = null
    let reportPath = null
    for (let i = 0; i < args.length; i++) {
        const arg = args[i]
        const value = () => {
            if (i + 1 >= args.length) usage(`${arg} needs a value`)
            return args[++i]
        }
        if (arg === '--before') beforeDir = path.resolve(value())
        else if (arg === '--after') afterDir = path.resolve(value())
        else if (arg === '--json') reportPath = path.resolve(value())
        else usage(`unknown argument ${arg}`)
    }
    if (beforeDir === null || afterDir === null) usage('compare needs --before <directory> and --after <directory>')

    const before = readSnapshot(beforeDir)
    const after = readSnapshot(afterDir)
    // The two installs, by what their builds stamped. One install on both sides compares a reading
    // with itself, and no difference then says nothing about a change.
    const named = (identity) =>
        identity && (identity.revision || identity.fingerprint)
            ? `${identity.revision ?? 'no revision'}${identity.dirty ? ' (dirty)' : ''}, fingerprint ${identity.fingerprint ?? 'none'}`
            : 'not recorded'
    console.log(`fe-snapshot: before install ${named(before.install)}`)
    console.log(`fe-snapshot: after install ${named(after.install)}`)
    if (before.install?.fingerprint && before.install.fingerprint === after.install?.fingerprint) {
        console.log('fe-snapshot: WARNING: both snapshots were taken from builds of the same sources; no difference here says nothing about a change')
    }
    const beforeByCase = new Map(before.cases.map((entry) => [entry.case, entry]))
    const afterByCase = new Map(after.cases.map((entry) => [entry.case, entry]))
    const cases = [...new Set([...beforeByCase.keys(), ...afterByCase.keys()])].sort()

    const differences = []
    for (const key of cases) {
        const beforeEntry = beforeByCase.get(key)
        const afterEntry = afterByCase.get(key)
        const changes = []
        const detail = { case: key }

        if (!beforeEntry || !afterEntry) {
            changes.push(!beforeEntry ? 'only after' : 'only before')
            detail.changes = changes
            differences.push(detail)
            continue
        }

        const beforeGraph = readGraph(beforeDir, beforeEntry)
        const afterGraph = readGraph(afterDir, afterEntry)
        if ((beforeGraph === null) !== (afterGraph === null)) {
            changes.push(beforeGraph === null ? 'graph appeared' : 'graph gone')
            detail.graph = beforeGraph === null ? 'appeared' : 'gone'
        } else if (beforeGraph !== null) {
            const at = firstDifference(beforeGraph, afterGraph)
            if (at >= 0) {
                changes.push('graph changed')
                detail.graph = 'changed'
                detail.graphFirstDifference = at
            }
        }

        const beforeDiagnostics = readDiagnostics(beforeDir, beforeEntry)
        const afterDiagnostics = readDiagnostics(afterDir, afterEntry)
        const beforeItems = beforeDiagnostics.diagnostics || []
        const afterItems = afterDiagnostics.diagnostics || []
        if (JSON.stringify(beforeDiagnostics) !== JSON.stringify(afterDiagnostics)) {
            const diff = diagnosticDifference(beforeItems, afterItems)
            const stderrChanged = (beforeDiagnostics.stderr || null) !== (afterDiagnostics.stderr || null)
            const parts = []
            if (diff.added.length > 0) parts.push(`+${diff.added.length}`)
            if (diff.removed.length > 0) parts.push(`-${diff.removed.length}`)
            if (parts.length === 0 && stderrChanged) parts.push('unparsed stderr changed')
            changes.push(`diagnostics changed (${parts.join(' ') || 'order'})`)
            detail.diagnostics = {
                before: beforeItems.length,
                after: afterItems.length,
                added: diff.added,
                removed: diff.removed,
                ...(stderrChanged ? { stderrChanged: true } : {}),
            }
        }

        if (changes.length > 0) {
            detail.changes = changes
            differences.push(detail)
        }
    }

    if (reportPath !== null) {
        fs.mkdirSync(path.dirname(reportPath), { recursive: true })
        fs.writeFileSync(
            reportPath,
            `${JSON.stringify(
                {
                    format: COMPARISON_FORMAT,
                    before: beforeDir,
                    after: afterDir,
                    cases: cases.length,
                    same: cases.length - differences.length,
                    different: differences.length,
                    differences,
                },
                null,
                2,
            )}\n`,
        )
    }

    console.log(
        `${NAME}: ${cases.length} case(s): ${cases.length - differences.length} same, ${differences.length} different`,
    )
    for (const difference of differences) {
        console.log(`DIFFERENT ${difference.case}: ${difference.changes.join('; ')}`)
    }
    if (reportPath !== null) console.log(`${NAME}: report ${reportPath}`)
    if (differences.length > 0) process.exit(1)
}

async function main() {
    const [command, ...rest] = process.argv.slice(2)
    if (command === 'take') await take(rest)
    else if (command === 'compare') compare(rest)
    else if (command === '--help' || command === '-h' || command === 'help') usage()
    else usage(command ? `unknown command ${command}` : 'missing command')
}

await main()