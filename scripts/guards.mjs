#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The architecture guards of section 7, run together, each count against its recorded baseline.
 *
 * Section 7 ("守护") lists the mechanical checks that keep the target architecture from eroding:
 * only the semantic layer enumerates the kinds of an edge, an effect is decided in the fact layer,
 * an operator's URI is spelled in its definition, and a layer includes only the layers below it.
 * Each is a script that prints a last line `guard-count: <name> <n>` -- one script per guard, except the
 * two counts of the internal tree, which one measurement serves so that the pair cannot be taken from
 * two walks of the same tree. This tool runs them, prints the table, and compares each count with
 * `scripts/guards-baseline.json` (one number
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
 * Two modes, because the wall has two parties to judge:
 *
 *   `--mode baseline` (the default) judges the tree against the baseline: the baselines name what the
 *   tree is expected to hold, and `--enforce` makes a count above one fail. This is the mode the gate
 *   ends in, once the debt the baselines are above has been repaid.
 *
 *   `--mode batch --before <file|json>` judges **growth against another tree's counts** -- the tip a
 *   merge batch merged onto -- and ignores the baseline: `NEW FINDING: N above the tip it merged onto`.
 *   The debt a tip already carries is not a batch's finding, and a batch that refused on it would
 *   refuse every batch until somebody else repaid it. `--before` takes a file (written by `--json`) or
 *   the counts themselves as JSON. A count that rose, a guard that cannot be read, and a guard the tip
 *   had no count for are red; a count held or lowered is not.
 *
 *   node scripts/guards.mjs                    run all, report against the baseline
 *   node scripts/guards.mjs --enforce          exit 1 on a count above its baseline
 *   node scripts/guards.mjs --update-baseline  write the current counts as the baseline
 *   node scripts/guards.mjs --baseline <file>  another baseline file (a sample)
 *   node scripts/guards.mjs --json             the counts on one line, for a caller to compare with
 *   node scripts/guards.mjs --mode batch --before <file|json>
 *                                              exit 1 only on growth over the counts given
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
    // The two counts of the internal tree, from one measurement (`check-internal-size`): the third
    // element names the script when it is not the guard's own name.
    ['check-internal-files', 'files under internal/, the size the retention rules hold down', 'check-internal-size'],
    ['check-internal-lines', 'lines under internal/, the same tree by its other count', 'check-internal-size'],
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

/** How `count` stands against the same guard's count on the tree it is compared with. */
export function compareToTip(count, before) {
    if (before === undefined) return 'not-at-the-tip'
    if (count > before) return 'rose'
    return count < before ? 'fell' : 'same'
}

function runGuard(script) {
    const run = spawnSync(process.execPath, [path.join(HERE, `${script}.mjs`)], {
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
        timeout: 240000,
    })
    return { status: run.status, output: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

function main(argv) {
    let enforce = false
    let update = false
    let json = false
    let mode = 'baseline'
    let beforeArg = ''
    let baselineFile = path.join(HERE, 'guards-baseline.json')
    for (let index = 0; index < argv.length; index += 1) {
        const arg = argv[index]
        if (arg === '--enforce') enforce = true
        else if (arg === '--update-baseline') update = true
        else if (arg === '--json') json = true
        else if (arg === '--mode' && argv[index + 1]) mode = argv[++index]
        else if (arg === '--before' && argv[index + 1]) beforeArg = argv[++index]
        else if (arg === '--baseline' && argv[index + 1]) baselineFile = path.resolve(argv[++index])
        else {
            console.error(`${NAME}: unknown argument '${arg}'`)
            return 2
        }
    }
    if (mode !== 'baseline' && mode !== 'batch') {
        console.error(`${NAME}: --mode takes 'baseline' or 'batch', not '${mode}'`)
        return 2
    }
    let tip = null
    if (mode === 'batch') {
        if (!beforeArg) {
            console.error(`${NAME}: --mode batch needs --before <file|json>, the counts of the tree it is compared with`)
            return 2
        }
        try {
            tip = beforeArg.trim().startsWith('{')
                ? JSON.parse(beforeArg)
                : JSON.parse(fs.readFileSync(path.resolve(beforeArg), 'utf8'))
        } catch (error) {
            console.error(`${NAME}: cannot read the counts to compare with (${error.message})`)
            return 2
        }
    }
    const baseline = fs.existsSync(baselineFile) ? JSON.parse(fs.readFileSync(baselineFile, 'utf8')) : {}
    const counts = {}
    const unreadable = []
    const rows = []
    let rose = []
    for (const [name, measures, script] of GUARDS) {
        const { status, output } = runGuard(script ?? name)
        const count = parseCount(name, output)
        if (status !== 0 || count === null) {
            unreadable.push(name)
            rows.push(`  ${name}: UNREADABLE (exit ${status}); ${measures}`)
            continue
        }
        counts[name] = count
        if (mode === 'batch') {
            const standing = compareToTip(count, tip[name])
            if (standing === 'rose') rose.push(name)
            const note =
                standing === 'rose'
                    ? `NEW FINDING: ${count - tip[name]} above the tip it merged onto (${tip[name]})`
                    : standing === 'fell'
                      ? `below ${tip[name]}, the count of the tip it merged onto`
                      : standing === 'same'
                        ? `at ${tip[name]}, where the tip it merged onto was`
                        : 'the tip it merged onto has no count for it: it cannot be compared, so it is a finding'
            rows.push(`  ${name}: ${count} ${measures} -- ${note}`)
            continue
        }
        const standing = compare(count, baseline[name])
        if (standing === 'new') rose.push(name)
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
    const banner = mode === 'batch' ? `${NAME}: the section-7 guards, mode batch (growth over the tip it merged onto)` : `${NAME}: the section-7 guards, report-only unless --enforce`
    console.log(banner)
    for (const row of rows) console.log(row)
    if (update) {
        const next = { ...baseline, ...counts }
        fs.writeFileSync(baselineFile, `${JSON.stringify(next, null, 4)}\n`)
        console.log(`${NAME}: wrote ${path.relative(process.cwd(), baselineFile) || baselineFile}`)
    }
    const unbaselined = mode === 'baseline' ? Object.keys(counts).filter((name) => baseline[name] === undefined && !update) : []
    if (mode === 'batch') {
        console.log(`${NAME}: ${rose.length} guard(s) above the tip it merged onto, ${unreadable.length} unreadable`)
    } else {
        console.log(
            `${NAME}: ${rose.length} guard(s) above the baseline, ${unreadable.length} unreadable, ` +
                `${unbaselined.length} without a baseline`,
        )
    }
    if (json) {
        console.log(JSON.stringify({ mode, counts, unreadable, baseline, tip: tip ?? {}, rose }))
    }
    if (unreadable.length > 0 || unbaselined.length > 0) return 1
    if (mode === 'batch') return rose.length > 0 ? 1 : 0
    if (enforce && rose.length > 0) return 1
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}