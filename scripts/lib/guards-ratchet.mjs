// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The section-7 guard counts as a wall in the merge batch: the batch may not raise one.
 *
 * `scripts/guards.mjs` reads every guard's count against `scripts/guards-baseline.json` and, report-only
 * by default, exits 1 for a count above its baseline only with `--enforce`. A batch that lands without
 * asking lets a lane raise a count and nobody learns until the promotion, which is the same shape the
 * batch already refuses for a tip that does not build.
 *
 * What is judged is growth **this batch** makes, not the debt the tip already carries: the baselines
 * name numbers the tree has been above for a while, and a batch that refused on them would refuse
 * every batch until somebody repaid them -- the gate would be a wall on the wrong party, and honest
 * only while the debt is also being repaid. So, on the counts before the batch and the counts of the tree that would be pushed:
 *
 *   - a count **above where the batch started** is red, and the sentence says so by naming the tip:
 *     `NEW FINDING: N above the tip it merged onto`. A count already above its baseline and not moved
 *     by this batch is not a finding of this batch;
 *   - a count **at or below where the batch started** is fine, lowered or held;
 *   - a count **below its baseline** lowers the baseline to it in the same push, and no batch raises
 *     one: raising a baseline is a decision with a reason and a page, not a batch's accident;
 *   - a count that **cannot be read**, or that the tip had no count for, is red. A guard that reads
 *     nothing proves nothing, and growth cannot hide behind a missing number.
 *
 * A **cap** -- the two counts of the internal tree, named by `_caps` in the numbers file -- is not
 * judged by growth. It is a fixed ceiling: a batch may grow the internal tree as long as the count
 * stays at or under the cap, and passing the cap is red here as it is in `guards.mjs`. A batch never
 * moves a cap in either direction: not up (a cap is not written from a reading) and not down (a cap
 * that followed the reading would be a baseline again, the shape the internal tree reached 1.12
 * million lines under). The cleanup lowers the tree; the number stays.
 *
 * `--enforce` keeps its own meaning (a count above its baseline is red) and is red while the debt
 * stands; that is the mode the gate becomes once the debt is repaid and the counts are at or under
 * the baseline, and the batch only lowers baselines so it walks that way by itself.
 *
 * The counts are read by running the tree's own `scripts/guards.mjs` (its `GUARDS` list and its
 * baseline are the tree's), so a batch that changes the guard tooling is measured by the tooling it
 * brings.
 */
import { spawnSync } from './child-process.mjs'
import { raisedByRuling } from './guard-count.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

/** Where the baseline lives, relative to the tree. */
export const BASELINE = path.join('scripts', 'guards-baseline.json')

/** Where the tool lives, relative to the tree. */
export const TOOL = path.join('scripts', 'guards.mjs')

/**
 * The counts and the baseline a tree's `guards.mjs` reports.
 *
 * The rows are `guards.mjs`'s own: `  <guard>: <count> <what it measures> -- <note>`, and
 * `  <guard>: UNREADABLE (exit <n>); <what it measures>` for a guard that could not be read. Parsing the
 * rows rather than re-running the guards keeps this file from having a second copy of the guard list.
 *
 * Answers `{ skipped }` when the tree has no tool to run -- the batch then says so and goes on, the shape
 * the thread-trace check already has -- or `{ counts, unreadable, baseline, exit }`.
 */
export function snapshot({ root, node = process.execPath, timeout = 240000 }) {
    const tool = path.join(root, TOOL)
    if (!fs.existsSync(tool)) return { skipped: `the tree has no ${TOOL.split(path.sep).join('/')}` }
    const run = spawnSync(node, [tool], { cwd: root, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024, timeout })
    const output = `${run.stdout ?? ''}${run.stderr ?? ''}`
    if (run.error) return { skipped: `the guards could not run: ${run.error.message}` }
    const counts = {}
    const unreadable = []
    for (const line of output.split(/\r?\n/)) {
        const row = /^ {2}(\S+): (\d+) .*$/.exec(line)
        if (row) {
            counts[row[1]] = Number(row[2])
            continue
        }
        const bad = /^ {2}(\S+): UNREADABLE\b/.exec(line)
        if (bad) unreadable.push(bad[1])
    }
    if (Object.keys(counts).length === 0 && unreadable.length === 0) return { skipped: `the guards printed no counts (exit ${run.status})` }
    const baselinePath = path.join(root, BASELINE)
    let baseline = {}
    try {
        baseline = JSON.parse(fs.readFileSync(baselinePath, 'utf8'))
    } catch {
        baseline = {}
    }
    return { counts, unreadable, baseline, exit: run.status }
}

/**
 * How the tree that would be pushed stands against where the batch started.
 *
 * Answers `{ red, lower }`: `red` entries name the guard, its count, the number it is measured against
 * (`before`) and `by`, which is the growth this batch made -- or, for a cap, `cap` and the amount it is
 * over by; `lower` entries are the baselines the batch lowers. The baseline a `red` entry carries is
 * the tip's own, for the reader, not the measure.
 */
export function ratchet({ before, after }) {
    const red = []
    const lower = []
    const was = before?.counts
    const caps = new Set(Array.isArray(after.baseline?._caps) ? after.baseline._caps : [])
    for (const name of Object.keys(after.counts).sort()) {
        const now = after.counts[name]
        const base = after.baseline[name]
        if (caps.has(name) && typeof base === 'number') {
            // A fixed ceiling, not a ratchet: growth under it is not this batch's finding, and the
            // number is neither raised nor lowered by a batch -- the cleanup lowers the tree.
            if (now > base) red.push({ name, count: now, cap: base, by: now - base, phase: 'over-cap' })
            continue
        }
        if (!was) {
            red.push({ name, count: now, phase: 'unmeasured' })
            continue
        }
        if (was[name] === undefined) {
            // A guard the batch brings: the tip has no count to hold it to, so the tree it pushes
            // states the first one -- its own baseline row -- and the count stands at or under it.
            // Without that row, or above it, there is nothing the count is measured against.
            if (typeof base === 'number' && now <= base) {
                if (now < base) lower.push({ name, from: base, to: now })
                continue
            }
            red.push({ name, count: now, baseline: base, phase: 'not-at-the-tip' })
            continue
        }
        if (now > was[name] && raisedByRuling(after.baseline, name, was[name], now)) continue
        if (now > was[name]) {
            red.push({ name, count: now, before: was[name], baseline: base, by: now - was[name], phase: 'rose' })
            continue
        }
        if (base !== undefined && now < base) lower.push({ name, from: base, to: now })
    }
    for (const name of after.unreadable ?? []) red.push({ name, by: 0, phase: 'unreadable' })
    return { red, lower }
}

/** The red entries as the one sentence a batch prints; each entry keeps its own numbers. */
export function sentence({ red }) {
    return red
        .map((one) =>
            one.phase === 'rose'
                ? `${one.name} rose from ${one.before} to ${one.count} -- NEW FINDING: ${one.by} above the tip it merged onto`
                : one.phase === 'over-cap'
                  ? `${one.name} is ${one.count}, over the cap ${one.cap} by ${one.by} -- clean up per internal/collab/references/dead-and-live-trees.md (the cap does not move)`
                  : one.phase === 'unreadable'
                  ? `${one.name} could not be read, and a guard that reads nothing proves nothing`
                  : one.phase === 'not-at-the-tip'
                    ? one.baseline === undefined
                      ? `${one.name} is ${one.count}, the tip it merged onto has no count for it, and the tree carries no baseline row for it`
                      : `${one.name} is ${one.count}, above ${one.baseline}, the baseline row the tree brings for it (the tip it merged onto has no count)`
                    : `${one.name} cannot be compared: the batch did not read the counts it started with`,
        )
        .join('; ')
}

/** Writes the lowered baseline into `root`, keeping every other entry as it was. Answers the new table. */
export function writeBaseline({ root, baseline, lower }) {
    const next = { ...baseline }
    for (const one of lower) next[one.name] = one.to
    const file = path.join(root, BASELINE)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, `${JSON.stringify(next, null, 4)}\n`)
    return next
}

/**
 * `node scripts/guards.mjs --mode batch --before <counts>` in `root`: every count is judged against the
 * counts of the tree the batch started from, so the debt the tip already carries is not a finding of the
 * batch. Answers `{ code, output }` like `enforced`.
 */
export function enforcedAgainst({ root, before, node = process.execPath }) {
    const tool = path.join(root, TOOL)
    const file = path.join(os.tmpdir(), `guards-before-${process.pid}.json`)
    try {
        fs.writeFileSync(file, `${JSON.stringify(before ?? {})}\n`)
        const run = spawnSync(node, [tool, '--mode', 'batch', '--before', file], {
            cwd: root,
            encoding: 'utf8',
            maxBuffer: 256 * 1024 * 1024,
            timeout: 240000,
        })
        const output = `${run.stdout ?? ''}${run.stderr ?? ''}`.trim()
        return { code: run.status ?? -1, output }
    } finally {
        fs.rmSync(file, { force: true })
    }
}

/** `node scripts/guards.mjs --enforce` in `root`: the mode the gate becomes once the debt is repaid. */
export function enforced({ root, node = process.execPath }) {
    const tool = path.join(root, TOOL)
    const run = spawnSync(node, [tool, '--enforce'], { cwd: root, encoding: 'utf8', maxBuffer: 256 * 1024 * 1024, timeout: 240000 })
    const output = `${run.stdout ?? ''}${run.stderr ?? ''}`.trim()
    return { code: run.status ?? -1, output }
}