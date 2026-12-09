// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The check that every kind of `PlanItem` says what it does about the GC region while it runs.
 *
 * `runItems` walks a plan item by item with the region held, and each kind has to answer one
 * question: does it leave the region, does it take a safepoint, or does it hold the region across
 * the work on purpose? `Leaf` enters for its node and leaves after it when the plan says the operator
 * can run long, `NativeCall` and `Mark` leave the region for the work, `Branch` takes a safepoint at
 * the arm boundary, and `Call` takes one at the call's boundary. The answer is written in the case
 * body, and this guard reads it there: a kind whose body names none of the three -- `region.leave()`,
 * `region.safepoint(`, or `item.leaveAfter` -- is a kind nobody decided this for.
 *
 * The count is the number of kinds with no answer. It is zero, and zero is the whole invariant: a
 * kind added without one raises the count above its baseline, which `scripts/guards.mjs` reports as
 * a new finding. That is the point of the guard -- not today's tree, which has the five answers, but
 * the next kind somebody adds.
 *
 * The answer is read out of the case body rather than out of a table beside the switch so that the
 * two cannot drift: a table would say one thing while the code did another, and the guard would be
 * satisfied by an edit to the table alone. Deleting the `Call` case's `region.safepoint(...)` line --
 * the gap this guard was written after -- moves the count to 1 and the guard is red.
 *
 * One file pair is read: `taskflow.h` for the kinds (`ItemKind` is where a kind is declared) and
 * `taskflow.cpp` for the switch (where a kind is answered). Both are read as text, so the check needs
 * no build and runs in the same second as the guards beside it.
 */

import fs from 'node:fs'
import path from 'node:path'
import { parseOptions } from './lib/args.mjs'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..')

const NAME = 'check-prl-item-disposition'
const HEADER = path.join(ROOT, 'src/stdlib/std/prl/taskflow.h')
const SOURCE = path.join(ROOT, 'src/stdlib/std/prl/taskflow.cpp')

/** The three ways a case body answers the question; `item.leaveAfter` is `Leaf`'s condition. */
const ANSWERS = [/region\.leave\(\)/, /region\.safepoint\(/, /item\.leaveAfter/]

/** The kinds `ItemKind` declares, in the order the header names them. */
export function itemKinds(header) {
    const match = /enum class ItemKind\s*:[^{]*\{([^}]*)\}/.exec(header)
    if (!match) return null
    return match[1]
        .split(',')
        .map(name => name.trim().replace(/:.*$/, '').replace(/=.*$/, '').trim())
        .filter(name => name.length > 0)
}

/**
 * The body of each `case ItemKind::<kind>:` in the `runItems` switch: from the case label to the next
 * case label (or `default:`), with the label itself left in, so a body that only breaks is empty of
 * answers and reads as one.
 *
 * `null` when the switch or a brace cannot be found -- a guard that reads nothing proves nothing, and
 * `scripts/guards.mjs` already fails a guard whose count it cannot read.
 */
export function caseBodies(source) {
    const at = source.indexOf('switch (item.kind)')
    if (at < 0) return null
    const open = source.indexOf('{', at)
    if (open < 0) return null
    let depth = 0
    let close = -1
    for (let i = open; i < source.length; i += 1) {
        const ch = source[i]
        if (ch === '{') depth += 1
        else if (ch === '}') {
            depth -= 1
            if (depth === 0) {
                close = i
                break
            }
        }
    }
    if (close < 0) return null
    const body = source.slice(open + 1, close)
    const bodies = new Map()
    const label = /case ItemKind::([A-Za-z_][A-Za-z0-9_]*)\s*:/g
    const labels = []
    for (let m = label.exec(body); m; m = label.exec(body)) labels.push({ kind: m[1], start: m.index, end: m.index + m[0].length })
    for (let i = 0; i < labels.length; i += 1) {
        const end = i + 1 < labels.length ? labels[i + 1].start : body.length
        bodies.set(labels[i].kind, body.slice(labels[i].end, end))
    }
    return bodies
}

/** The kinds with no answer, and the kinds whose body answers. */
export function dispositions(kinds, bodies) {
    const missing = []
    const answered = []
    for (const kind of kinds) {
        const body = bodies.get(kind)
        if (body === undefined) {
            missing.push(kind)
            continue
        }
        if (ANSWERS.some(pattern => pattern.test(body))) answered.push(kind)
        else missing.push(kind)
    }
    return { missing, answered }
}

function main() {
    // This guard takes no options: it reads the two files it is about. A token is refused rather than
    // ignored, so a caller who thinks it is choosing a scope learns that there is none to choose.
    parseOptions(process.argv.slice(2), {
        label: NAME,
        usage: 'node scripts/check-prl-item-disposition.mjs',
        options: [],
    })
    const kinds = itemKinds(fs.readFileSync(HEADER, 'utf8'))
    if (!kinds || kinds.length === 0) {
        console.error(`no ItemKind enumerators read from ${path.relative(ROOT, HEADER)}`)
        process.exit(2)
    }
    const bodies = caseBodies(fs.readFileSync(SOURCE, 'utf8'))
    if (!bodies) {
        console.error(`no \`switch (item.kind)\` read from ${path.relative(ROOT, SOURCE)}`)
        process.exit(2)
    }
    const { missing, answered } = dispositions(kinds, bodies)
    for (const kind of answered) console.log(`  ${kind}: says what it does about the region`)
    for (const kind of missing) {
        console.log(
            `  ${kind}: no answer -- its case body names none of \`region.leave()\`, \`region.safepoint(\`, \`item.leaveAfter\``,
        )
    }
    console.log(`guard-count: ${NAME} ${missing.length}`)
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) main()