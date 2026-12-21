#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The architecture guards of section 7, run together, each count against the number recorded for it.
 *
 * Section 7 ("守护") lists the mechanical checks that keep the target architecture from eroding:
 * only the semantic layer enumerates the kinds of an edge, an effect is decided in the fact layer,
 * an operator's URI is spelled in its definition, and a layer includes only the layers below it.
 * Each is a script that prints a last line `guard-count: <name> <n>` -- one script per guard, except the
 * two counts of the internal tree, which one measurement serves so that the pair cannot be taken from
 * two walks of the same tree. This tool runs them, prints the table, and compares each count with the
 * number `scripts/guards-baseline.json` holds for it.
 *
 * **Two kinds of number**, and the file says which is which in `_caps`:
 *
 *   - a **baseline** (the five guards of the architecture): an amount of debt the tree is paying down.
 *     A count **above** its baseline is a NEW FINDING and is printed as one; a count below it is
 *     printed as an improvement, with the line to put in the baseline. `--enforce` makes a count above
 *     a baseline exit 1 -- the mode the gate becomes once the debt is repaid.
 *   - a **cap** (`check-internal-files` and `check-internal-lines`, the two counts of the internal
 *     tree): a **fixed ceiling**, not a ratchet. A count **at or under** the cap passes, whatever the
 *     count was before; a count **above** it is red in every mode, and the sentence says by how much
 *     and what the cleanup is (the retention rules of the internal tree): a finished entry of the work
 *     item's list is deleted after seven days, a finished entry of its history page moves to the archive
 *     repository with a pointer left here, and a dated report is deleted after fourteen days. A reading
 *     never moves a cap: `--update-baseline` does not write one, and the merge batch neither raises nor
 *     lowers one.
 *
 * The caps hold the **whole** internal tree, records included, rather than only the pages that
 * describe code. The reason is the history: the tree reached 1.12 million lines under a baseline that
 * was raised to the reading, and the records -- the work items' own lists and history pages, the dated
 * reports, the reports of individual readings -- are most of what grew it. Excluding the records from
 * the count would put the gate back where it was, so when a cap is reached the tree is lowered by the
 * retention rules, never the number.
 *
 * **Which cap binds first is the file count, not the line count.** The caps were set from readings of
 * 243 of the 300 files and 79 698 of the 85 000 lines: 57 files of headroom (19% of the cap) against
 * 5 302 lines (7%). The line cap is the looser of the two, so the tree runs into the file cap first,
 * and a report of "a few thousand lines still to spare" is not a report of room.
 *
 * A guard that cannot be read (exit 2, no `guard-count` line, no number in the file) is a failure: a
 * guard that reads nothing proves nothing.
 *
 * The exit status is 0 unless a guard could not be read, a number is missing, or a cap is passed -- a
 * cap is a wall in every mode, since it names a size the tree may not pass. A baseline finding is
 * report-only; `--enforce` makes it exit 1 as well, which is the mode the gate becomes once the
 * baselines are at zero, or when a person wants the count to be a wall now. Baselines are updated
 * deliberately, by `--update-baseline` (it writes the current counts, lower or higher, and the diff of
 * the file is the record of the decision); the two caps are never written by it.
 *
 * Two modes, because the wall has two parties to judge:
 *
 *   `--mode baseline` (the default) judges the tree against the numbers: the file names what the tree
 *   is expected to hold, and `--enforce` makes a count above a baseline fail. This is the mode the gate
 *   ends in, once the debt the baselines are above has been repaid. A cap is judged the same way in
 *   both modes: at or under it passes, above it is red.
 *
 *   `--mode batch --before <file|json>` judges **growth against another tree's counts** -- the tip a
 *   merge batch merged onto -- and ignores the baselines: `NEW FINDING: N above the tip it merged
 *   onto`. The debt a tip already carries is not a batch's finding, and a batch that refused on it
 *   would refuse every batch until somebody else repaid it. `--before` takes a file (written by
 *   `--json`) or the counts themselves as JSON. A count that rose, a guard that cannot be read, and a
 *   guard the tip had no count for are red; a count held or lowered is not. A cap is not judged by
 *   growth: growth under a cap is fine, and only passing the cap is red, in this mode too.
 *
 * `--caps <rev>` is the push gate's entry. It runs only the cap guards, and it reads the tree of
 * `<rev>` -- the tip a push sends -- rather than the checkout, so a working tree holding other work
 * cannot answer for the tree being pushed. The caps and the judgment are still the `_caps` of the
 * numbers file, named once here; a caller does not copy the numbers. The pre-push hook asks this mode
 * about `integration` and `fsh-dev`.
 *
 *   node scripts/guards.mjs                    run all, report against the recorded numbers
 *   node scripts/guards.mjs --enforce          exit 1 on a count above its baseline, or above a cap
 *   node scripts/guards.mjs --update-baseline  write the current counts as the baseline (never a cap)
 *   node scripts/guards.mjs --baseline <file>  another file of numbers (a sample)
 *   node scripts/guards.mjs --json             the counts on one line, for a caller to compare with
 *   node scripts/guards.mjs --mode batch --before <file|json>
 *                                              exit 1 only on growth over the counts given, or a cap
 *   node scripts/guards.mjs --caps <rev>       only the caps, on the tree of <rev> (not the checkout)
 */

import { spawnSync } from './lib/child-process.mjs'
import { parseGuardCount, raisedByRuling } from './lib/guard-count.mjs'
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
    ['check-layer-includes', 'includes outside the units the component table allows'],
    // The kernels' registration: a pass declared in `src/stdlib/std.cml` is registered by a
    // `CAMEL_PASS_KERNEL` macro and by no object constructed while the library loads (split design,
    // S2). The number is the count of objects still doing the latter, so zero is the whole
    // invariant; a baseline of 0 makes any arrival a new finding.
    [
        'check-pass-kernel-registrations',
        'pass kernels registered by an object constructed while the library loads',
    ],
    // Executor factories: a module's factory was a call in its `load`, naming the protocol where it
    // was written; the macro `CAMEL_EXECUTOR_FACTORY` and the unit's generated table are what replaced
    // that (split design, S2). The number is the count of calls still naming their protocol at the
    // call site, so zero is the whole invariant and a baseline of 0 makes any arrival a new finding.
    [
        'check-executor-factory-registrations',
        'executor factories registered by a call that names its protocol at the call site',
    ],
    // Built-in module factories: the standard library's entry entered each module with a write on
    // the kernel's table, its protocol written there; the macro `CAMEL_BUILTIN_MODULE` and the
    // unit's generated table are what replaced that (split design, S2). The number is the count of
    // writes still naming their protocol at the write, so zero is the whole invariant and a baseline
    // of 0 makes any arrival a new finding.
    [
        'check-builtin-module-registrations',
        'built-in module factories entered by a write that names its protocol at the write',
    ],
    // Pass call operators and the kinds of fact: the kernel's slot for the operator that answers a
    // pass call, and the two registries' kinds, were each filled by a write a reader could not
    // enumerate -- a call in an install entry, a function-local `registerKind` on the first reader's
    // call, and two file-scope objects that forced a kind to exist while the library loaded. The
    // macros `CAMEL_PASS_CALL_OPERATOR` and `CAMEL_FACT_KIND` and the generated tables are what
    // replaced them (split design 3.6). Both numbers are counts of the writes that are left, so zero
    // is the whole invariant and a baseline of 0 makes any arrival a new finding.
    [
        'check-pass-call-operator-registrations',
        'pass call operators handed over by a call outside the macro that names them',
    ],
    [
        'check-fact-kind-registrations',
        'fact kinds registered by a call outside a CAMEL_FACT_KIND',
    ],
    // The kinds of a plan item in the parallel scheduler's walk: each has to say, in its case body,
    // what it does about the GC region -- leave it, take a safepoint, or hold it on purpose. Zero is
    // the whole invariant, so a kind added without an answer is a new finding (the one gap this
    // guard was written after: `Call` neither left nor polled).
    [
        'check-prl-item-disposition',
        'item kinds of `runItems` that do not say what they do about the GC region',
    ],
    // A ruleset module is one family: the pattern a transform reads and the value it is handed,
    // and not the arithmetic the rules state (docs/design/program-transforms/README.cn.md:60,
    // docs/design/release/internals/transforms-tiles.cn.md:16). The number is the exported names that are
    // neither a rule nor one of `rules`, `RuleSet` and `Lift`, so the one recorded is debt and
    // an arrival is a new finding.
    [
        'check-ruleset-module-surface',
        'names a ruleset module exports that are not a rule and not its contract',
    ],
    // The two counts of the internal tree, from one measurement (`check-internal-size`): the third
    // element names the script when it is not the guard's own name. These two are caps, not
    // baselines: `_caps` in the numbers file names them (see the doc above).
    [
        'check-internal-files',
        'files under internal/, a size the retention rules hold under the cap',
        'check-internal-size',
    ],
    ['check-internal-lines', 'lines under internal/, the same tree by its other count', 'check-internal-size'],
    // The child-process door: a script starts its children through `scripts/lib/child-process.mjs`,
    // never through `node:child_process` itself -- the hidden window the module guarantees is that
    // file's to lose, and a call site added later is exactly the one a convention cannot reach. Zero
    // is the whole invariant, so a new direct import is a new finding.
    ['check-child-process-imports', 'direct imports of node:child_process outside scripts/lib/child-process.mjs'],
]

/** The names the recorded numbers call caps: a fixed ceiling, not an amount of debt. */
export function capsOf(numbers) {
    return new Set(Array.isArray(numbers?._caps) ? numbers._caps : [])
}

/** The number on a `guard-count: <name> <n>` line of `output`, or null. */
export function parseCount(name, output) {
    return parseGuardCount(name, output)
}

/** How `count` stands against `baseline`: 'new' (above), 'same', 'better' (below), 'unbaselined'. */
export function compare(count, baseline) {
    if (baseline === undefined) return 'unbaselined'
    if (count > baseline) return 'new'
    return count < baseline ? 'better' : 'same'
}

/** How `count` stands against a cap: 'over' (above), 'at' (equal, the wall itself), 'under'. */
export function compareCap(count, cap) {
    if (count > cap) return 'over'
    return count === cap ? 'at' : 'under'
}

/** How `count` stands against the same guard's count on the tree it is compared with. */
export function compareToTip(count, before, baseline) {
    // A guard the tree brings: its own baseline row is the first number, as in the batch ratchet.
    if (before === undefined) return typeof baseline === 'number' && count <= baseline ? 'introduced' : 'not-at-the-tip'
    if (count > before) return 'rose'
    return count < before ? 'fell' : 'same'
}

function runGuard(script, args = []) {
    const run = spawnSync(process.execPath, [path.join(HERE, `${script}.mjs`), ...args], {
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
    let capsAt = ''
    let baselineFile = path.join(HERE, 'guards-baseline.json')
    for (let index = 0; index < argv.length; index += 1) {
        const arg = argv[index]
        if (arg === '--enforce') enforce = true
        else if (arg === '--update-baseline') update = true
        else if (arg === '--json') json = true
        else if (arg === '--mode' && argv[index + 1]) mode = argv[++index]
        else if (arg === '--before' && argv[index + 1]) beforeArg = argv[++index]
        else if (arg === '--baseline' && argv[index + 1]) baselineFile = path.resolve(argv[++index])
        else if (arg === '--caps' && argv[index + 1]) capsAt = argv[++index]
        else {
            console.error(`${NAME}: unknown argument '${arg}'`)
            return 2
        }
    }
    if (mode !== 'baseline' && mode !== 'batch') {
        console.error(`${NAME}: --mode takes 'baseline' or 'batch', not '${mode}'`)
        return 2
    }
    const capsOnly = Boolean(capsAt)
    if (capsOnly && (mode !== 'baseline' || update || beforeArg)) {
        console.error(`${NAME}: --caps <rev> is its own mode; it takes no --mode, --before or --update-baseline`)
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
    const caps = capsOf(baseline)
    if (capsOnly) {
        const capNames = GUARDS.filter(([name]) => caps.has(name))
        if (capNames.length === 0) {
            console.error(`${NAME}: --caps found no cap guard in ${baselineFile}; a reading with no cap to judge is not a pass`)
            return 2
        }
    }
    const counts = {}
    const unreadable = []
    const rows = []
    let rose = []
    const overCap = []
    for (const [name, measures, script] of GUARDS) {
        if (capsOnly && !caps.has(name)) continue
        const { status, output } = runGuard(script ?? name, capsOnly ? ['--rev', capsAt] : [])
        const count = parseCount(name, output)
        if (status !== 0 || count === null) {
            unreadable.push(name)
            rows.push(`  ${name}: UNREADABLE (exit ${status}); ${measures}`)
            continue
        }
        counts[name] = count
        if (caps.has(name) && typeof baseline[name] === 'number') {
            // A cap is a fixed ceiling: at or under it passes whatever the count was before, and the
            // number is not a measure of debt to be improved on. Above it is the wall, in every mode.
            const cap = baseline[name]
            const standing = compareCap(count, cap)
            if (standing === 'over') overCap.push(name)
            const note =
                standing === 'over'
                    ? `OVER THE CAP ${cap} by ${count - cap}: clean up per internal/collab/dead-tree-criteria.md -- a finished backlog entry after seven days, a finished history.md entry to the archive repository with a pointer left here, a dated report after fourteen days. Raising the cap is not the cleanup`
                    : standing === 'at'
                      ? `at the cap ${cap}: the next line the internal tree gains passes it`
                      : `under the cap ${cap} by ${cap - count}, a fixed ceiling (a reading does not move it)`
            rows.push(`  ${name}: ${count} ${measures} -- ${note}`)
            continue
        }
        if (mode === 'batch') {
            const ruled = tip[name] !== undefined && count > tip[name] && raisedByRuling(baseline, name, tip[name], count)
            const standing = ruled ? 'same' : compareToTip(count, tip[name], baseline[name])
            if (standing === 'rose' || standing === 'not-at-the-tip') rose.push(name)
            const note =
                standing === 'rose'
                    ? `NEW FINDING: ${count - tip[name]} above the tip it merged onto (${tip[name]})`
                    : standing === 'fell'
                      ? `below ${tip[name]}, the count of the tip it merged onto`
                      : standing === 'same'
                        ? `at ${tip[name]}, where the tip it merged onto was`
                        : standing === 'introduced'
                          ? `new on this tree, at or under ${baseline[name]}, the baseline row it brings`
                          : 'the tip it merged onto has no count for it and the tree brings no baseline row at or above it: it cannot be compared, so it is a finding'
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
    const banner = capsOnly
        ? `${NAME}: the internal caps on ${capsAt} (the tree a push sends, not the checkout)`
        : mode === 'batch'
          ? `${NAME}: the section-7 guards, mode batch (growth over the tip it merged onto)`
          : `${NAME}: the section-7 guards, report-only unless --enforce`
    console.log(banner)
    for (const row of rows) console.log(row)
    if (update) {
        // A cap is not a reading's business: writing one back would turn the ceiling into a number
        // that follows the tree, which is the road the internal tree grew to 1.12 million lines on.
        const written = { ...baseline }
        const capsNotWritten = []
        for (const [name, count] of Object.entries(counts)) {
            if (caps.has(name)) {
                capsNotWritten.push(name)
                continue
            }
            written[name] = count
        }
        fs.writeFileSync(baselineFile, `${JSON.stringify(written, null, 4)}\n`)
        console.log(`${NAME}: wrote ${path.relative(process.cwd(), baselineFile) || baselineFile}`)
        if (capsNotWritten.length > 0) {
            console.log(
                `${NAME}: ${capsNotWritten.join(', ')} is a cap, not a baseline: a reading does not move it, ` +
                    'so it was not written -- reaching it lowers the tree (internal/collab/dead-tree-criteria.md), never the number',
            )
        }
    }
    const unbaselined = Object.keys(counts).filter((name) => baseline[name] === undefined && !update)
    if (capsOnly) {
        console.log(`${NAME}: ${overCap.length} over a cap, ${unreadable.length} unreadable`)
    } else if (mode === 'batch') {
        console.log(
            `${NAME}: ${rose.length} guard(s) above the tip it merged onto, ${overCap.length} over a cap, ` +
                `${unreadable.length} unreadable, ${unbaselined.length} without a baseline`,
        )
    } else {
        console.log(
            `${NAME}: ${rose.length} guard(s) above the baseline, ${overCap.length} over a cap, ` +
                `${unreadable.length} unreadable, ${unbaselined.length} without a baseline`,
        )
    }
    if (json) {
        console.log(
            JSON.stringify({
                mode: capsOnly ? 'caps' : mode,
                tree: capsOnly ? capsAt : null,
                counts,
                caps: [...caps],
                overCap,
                unreadable,
                unbaselined,
                baseline,
                tip: tip ?? {},
                rose,
            }),
        )
    }
    if (unreadable.length > 0 || unbaselined.length > 0) return 1
    // A cap is a wall in every mode: it names a size the tree may not pass.
    if (overCap.length > 0) return 1
    if (mode === 'batch') return rose.length > 0 ? 1 : 0
    if (enforce && rose.length > 0) return 1
    return 0
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main(process.argv.slice(2)))
}
