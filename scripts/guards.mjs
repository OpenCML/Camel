#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The architecture guards of section 7, run together, each count against its recorded baseline.
 *
 * Section 7 ("守护") lists the mechanical checks that keep the target architecture from eroding:
 * only the semantic layer enumerates the kinds of an edge, an effect is decided in the fact layer,
 * an operator's URI is spelled in its definition, and a layer includes only the layers below it.
 * Each is a script of its own that prints a last line `guard-count: <name> <n>`. This tool runs
 * them, prints the table, and compares each count with `scripts/guards-baseline.json` (one number
 * per guard):
 *
 *   - a count **above** its baseline is a NEW FINDING and is printed as one -- the guard has found
 *     something the tree did not have when the baseline was written;
 *   - a count below it is printed as an improvement, with the line to put in the baseline;
 *   - a guard that cannot be read (exit 2, no `guard-count` line, not in the baseline) is a
 *     failure: a guard that reads nothing proves nothing.
 *
 * Report-only: the exit status is 0 unless a guard could not be read, and a new finding does not
 * fail the run. `--enforce` makes a new finding exit 1; that is the mode the gate becomes once the
 * baselines are at zero, or when a person wants the count to be a wall now. The baseline is
 * updated deliberately, by `--update-baseline` (it writes the current counts, lower or higher, and
 * the diff of the file is the record of the decision).
 *
 *   node scripts/guards.mjs                    run all, report
 *   node scripts/guards.mjs --enforce          exit 1 on a count above its baseline
 *   node scripts/guards.mjs --update-baseline  write the current counts as the baseline
 *   node scripts/guards.mjs --baseline <file>  another baseline file (a sample)
 */

import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const NAME = 'guards'
const HERE = path.dirname(fileURLToPath(import.meta.url))

/** The guards: script (in `scripts/`), and the sentence of section 7 it measures. */
export const GUARDS = [
    ['check-edge-kind-layer', 'edge-kind queries outside the semantic layer'],
    ['check-effect-facts', 'statements assembling an effect answer outside the fact layer'],
    ['check-operator-uri-literals', 'operator URI literals outside a definition or a registry'],
    ['check-layer-includes', 'includes that point to a layer above'],
]

/** The number on a `guard-count: <name> <n>` line of `output`, or null. */
export function parseCount(name, output) {
    const match = new RegExp(`^guard-count: ${name} (\\d+)\\s*$`, 'm').exec(output)
    return match ? Number(match[1]) : null
}

/** How `count` stands against `baseline`: 'new' (above), 'same', 'better' (below), 'unbaselined'. */
export function compare(count, baseline) {
    if (baseline === undefined) return 'unbaselined'
    if (count > baseline) return 'new'
    return count < baseline ? 'better' : 'same'
}

function runGuard(name) {
    const run = spawnSync(process.execPath, [path.join(HERE, `${name}.mjs`)], {
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
        timeout: 240000,
    })
    return { status: run.status, output: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

function main(argv) {
    let enforce = false
    let update = false
    let baselineFile = path.join(HERE, 'guards-baseline.json')
    for (let index = 0; index < argv.length; index += 1) {
        const arg = argv[index]
        if (arg === '--enforce') enforce = true
        else if (arg === '--update-baseline') update = true
        else if (arg === '--baseline' && argv[index + 1]) baselineFile = path.resolve(argv[++index])
        else {
            console.error(`${NAME}: unknown argument '${arg}'`)
            return 2
        }
    }
    const baseline = fs.existsSync(baselineFile) ? JSON.parse(fs.readFileSync(baselineFile, 'utf8')) : {}
    const counts = {}
    const unreadable = []
    const rows = []
    for (const [name, measures] of GUARDS) {
        const { status, output } = runGuard(name)
        const count = parseCount(name, output)
        if (status !== 0 || count === null) {
            unreadable.push(name)
            rows.push(`  ${name}: UNREADABLE (exit ${status}); ${measures}`)
            continue
        }
        counts[name] = count
        const standing = compare(count, baseline[name])
        const note =
            standing === 'new'
                ? `NEW FINDING: ${count - baseline[name]} above the baseline ${baseline[name]}`
                : standing === 'better'
                  ? `below the baseline ${baseline[name]} by ${baseline[name] - count}: lower it with --update-baseline`
                  : standing === 'same'
                    ? `at the baseline ${baseline[name]}`
                    : 'not in the baseline: add it with --update-baseline'
        rows.push(`  ${name}: ${count} ${measures} -- ${note}`)
    }
    console.log(`${NAME}: the section-7 guards, report-only unless --enforce`)
    for (const row of rows) console.log(row)
    if (update) {
        const next = { ...baseline, ...counts }
        fs.writeFileSync(baselineFile, `${JSON.stringify(next, null, 4)}\n`)
        console.log(`${NAME}: wrote ${path.relative(process.cwd(), baselineFile) || baselineFile}`)
    }
    const rose = Object.keys(counts).filter((name) => compare(counts[name], baseline[name]) === 'new')
    const unbaselined = Object.keys(counts).filter((name) => baseline[name] === undefined && !update)
    console.log(
        `${NAME}: ${rose.length} guard(s) above the baseline, ${unreadable.length} unreadable, ` +
            `${unbaselined.length} without a baseline`,
    )
    if (unreadable.length > 0 || unbaselined.length > 0) return 1
    if (enforce && rose.length > 0) return 1
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}
