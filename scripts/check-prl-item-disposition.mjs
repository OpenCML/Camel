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
 * The answer has to be code the walk can reach. A body is read twice: once as it is written, and once
 * with comments, literals and the statements a literal-false condition guards blanked out. Only the
 * second reading decides. A body whose answer appears only in a comment, in a string, or under
 * `if (false)` says nothing about the region, and nothing written in a comment can make it say
 * something: the words are what the guard counts, so counting them where the walk cannot reach them
 * would be counting a note about the answer instead of the answer.
 *
 * The count is the number of kinds with no answer in code. It is zero, and zero is the whole
 * invariant: a kind added without one raises the count above its baseline, which `scripts/guards.mjs`
 * reports as a new finding. That is the point of the guard -- not today's tree, which has the five
 * answers, but the next kind somebody adds.
 *
 * The answer is read out of the case body rather than out of a table beside the switch so that the
 * two cannot drift: a table would say one thing while the code did another, and the guard would be
 * satisfied by an edit to the table alone. Deleting the `Call` case's `region.safepoint(...)` line --
 * the gap this guard was written after -- moves the count to 1 and the guard is red.
 *
 * One file pair is read: `taskflow.h` for the kinds (`ItemKind` is where a kind is declared) and
 * `taskflow.cpp` for the switch (where a kind is answered). Both are read as text, so the check needs
 * no build and runs in the same second as the guards beside it. `--sample <header> <source>` points
 * the same reading at another pair, which is how the self-test drives it over fixtures.
 */

import fs from 'node:fs'
import path from 'node:path'
import { parseOptions } from './lib/args.mjs'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..')

const NAME = 'check-prl-item-disposition'
const HEADER = path.join(ROOT, 'src/stdlib/std/prl/taskflow.h')
const SOURCE = path.join(ROOT, 'src/stdlib/std/prl/taskflow.cpp')

/** The three ways a case body answers the question; `item.leaveAfter` is `Leaf`'s condition. */
const ANSWERS = [/region\.leave\(\)/, /region\.safepoint\(/, /item\.leaveAfter/]

/**
 * `source` with comments, string literals, character literals and raw-string literals replaced by
 * spaces, every newline kept, so byte offsets and line breaks survive and the rest is code.
 */
export function codeOnly(source) {
    const out = source.split('')
    const n = source.length
    const blank = (from, to) => {
        for (let k = from; k < to; k += 1) if (out[k] !== '\n') out[k] = ' '
    }
    let i = 0
    while (i < n) {
        const ch = source[i]
        const next = source[i + 1]
        const previous = i > 0 ? source[i - 1] : ''
        if (ch === '/' && next === '/') {
            let j = i
            while (j < n && source[j] !== '\n') j += 1
            blank(i, j)
            i = j
            continue
        }
        if (ch === '/' && next === '*') {
            let j = source.indexOf('*/', i + 2)
            j = j < 0 ? n : j + 2
            blank(i, j)
            i = j
            continue
        }
        if (ch === 'R' && next === '"' && (i === 0 || !/[A-Za-z0-9_]/.test(previous))) {
            const open = source.indexOf('(', i + 2)
            if (open > 0) {
                const close = ')' + source.slice(i + 2, open) + '"'
                let j = source.indexOf(close, open + 1)
                j = j < 0 ? n : j + close.length
                blank(i, j)
                i = j
                continue
            }
        }
        // A digit separator (`1'000`) is not the start of a character literal.
        const literalStart =
            (ch === '"' || ch === "'") && !(ch === "'" && /[0-9A-Za-z_.]/.test(previous))
        if (literalStart) {
            let j = i + 1
            while (j < n) {
                if (source[j] === '\\') {
                    j += 2
                    continue
                }
                if (source[j] === ch) {
                    j += 1
                    break
                }
                if (source[j] === '\n') break
                j += 1
            }
            blank(i, j)
            i = j
            continue
        }
        i += 1
    }
    return out.join('')
}

/**
 * `code` (already `codeOnly` output) with the statement a literal-false condition guards blanked out:
 * `if (false) ...`, `if constexpr (false) ...`, `while (0) ...`. The `else` arm, when there is one, is
 * left alone -- it runs. A condition false only at run time is past what reading the text can know,
 * and the code under it is counted as the code it is.
 */
export function withoutLiteralFalseBranches(code) {
    const out = code.split('')
    const n = code.length
    const blank = (from, to) => {
        for (let k = from; k < to; k += 1) if (out[k] !== '\n') out[k] = ' '
    }
    const head = /\b(?:if|while)\s*(?:constexpr\s*)?\(\s*(?:false|0|!true)\s*\)/g
    let match = head.exec(code)
    while (match) {
        let j = match.index + match[0].length
        while (j < n && /\s/.test(code[j])) j += 1
        let end = j
        if (code[j] === '{') {
            let depth = 0
            for (; end < n; end += 1) {
                if (code[end] === '{') depth += 1
                else if (code[end] === '}') {
                    depth -= 1
                    if (depth === 0) {
                        end += 1
                        break
                    }
                }
            }
        } else {
            while (end < n && code[end] !== ';' && code[end] !== '}') end += 1
            if (end < n && code[end] === ';') end += 1
        }
        blank(j, Math.min(end, n))
        head.lastIndex = Math.min(end, n)
        match = head.exec(code)
    }
    return out.join('')
}

/** The text the verdict is read from: code, without comments, literals or literal-false branches. */
export function structuralText(source) {
    return withoutLiteralFalseBranches(codeOnly(source))
}

/** The kinds `ItemKind` declares, in the order the header names them. */
export function itemKinds(header) {
    const match = /enum class ItemKind\s*:[^{]*\{([^}]*)\}/.exec(structuralText(header))
    if (!match) return null
    return match[1]
        .split(',')
        .map(name =>
            name
                .trim()
                .replace(/:.*$/, '')
                .replace(/=.*$/, '')
                .trim(),
        )
        .filter(name => name.length > 0)
}

/**
 * The body of each `case ItemKind::<kind>:` in the `runItems` switch: from the case label to the next
 * case label (or `default:`), with the label itself left in, so a body that only breaks is empty of
 * answers and reads as one.
 *
 * `structural` (the default) blanks comments, literals and literal-false branches before the switch is
 * located, so a commented-out case label neither splits a body nor stands for a case of its own.
 * `false` keeps the file as written, which is how a body that names an answer only in a comment is
 * recognised and reported rather than counted.
 *
 * `null` when the switch or a brace cannot be found -- a guard that reads nothing proves nothing, and
 * `scripts/guards.mjs` already fails a guard whose count it cannot read.
 */
export function caseBodies(source, structural = true) {
    const text = structural ? structuralText(source) : source
    const at = text.indexOf('switch (item.kind)')
    if (at < 0) return null
    const open = text.indexOf('{', at)
    if (open < 0) return null
    let depth = 0
    let close = -1
    for (let i = open; i < text.length; i += 1) {
        const ch = text[i]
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
    const body = text.slice(open + 1, close)
    const bodies = new Map()
    const label = /case ItemKind::([A-Za-z_][A-Za-z0-9_]*)\s*:/g
    const labels = []
    for (let m = label.exec(body); m; m = label.exec(body))
        labels.push({ kind: m[1], start: m.index, end: m.index + m[0].length })
    for (let i = 0; i < labels.length; i += 1) {
        const end = i + 1 < labels.length ? labels[i + 1].start : body.length
        bodies.set(labels[i].kind, body.slice(labels[i].end, end))
    }
    return bodies
}

/**
 * The kinds with no answer in code, the kinds whose body answers, and the kinds whose body names an
 * answer only where the walk cannot reach it -- a comment, a string, a literal-false branch. The
 * second reading (`asWritten`) is only used to say which of the missing ones are of that kind; it
 * never turns one into an answer.
 */
export function dispositions(kinds, bodies, asWritten = null) {
    const missing = []
    const answered = []
    const unreachable = []
    for (const kind of kinds) {
        const body = bodies.get(kind)
        if (body === undefined) {
            missing.push(kind)
            continue
        }
        if (ANSWERS.some(pattern => pattern.test(body))) {
            answered.push(kind)
            continue
        }
        missing.push(kind)
        const raw = asWritten?.get(kind)
        if (raw !== undefined && ANSWERS.some(pattern => pattern.test(raw))) unreachable.push(kind)
    }
    return { missing, answered, unreachable }
}

/** The pair of files to read: the tree's own, or the pair `--sample <header> <source>` names. */
function sample() {
    // The declared options, refused here rather than ignored: `parseOptions` cannot hand two values
    // to one option, and `--sample` needs a pair.
    const declared = new Set(['--sample'])
    for (const token of process.argv.slice(2)) {
        if (!token.startsWith('-') || declared.has(token)) continue
        console.error(`${NAME}: ${token} is not an option this check takes`)
        console.error(`usage: node scripts/check-prl-item-disposition.mjs [--sample <header> <source>]`)
        process.exit(2)
    }
    const at = process.argv.indexOf('--sample')
    if (at < 0) return { header: HEADER, source: SOURCE }
    const header = process.argv[at + 1]
    const source = process.argv[at + 2]
    if (!header || !source) {
        console.error('--sample needs a header and a source path')
        process.exit(2)
    }
    return { header: path.resolve(header), source: path.resolve(source) }
}

function main() {
    // This guard takes one option and no scope: `--sample <header> <source>` reads a pair of files
    // instead of the tree's own, and a token it does not know is refused rather than ignored -- a
    // caller who thinks it is choosing a scope learns that there is none to choose. `parseOptions`
    // reads one value per option, so the pair is read in `sample()`, with the same refusal.
    const files = sample()
    const kinds = itemKinds(fs.readFileSync(files.header, 'utf8'))
    if (!kinds || kinds.length === 0) {
        console.error(`no ItemKind enumerators read from ${path.relative(ROOT, files.header)}`)
        process.exit(2)
    }
    const source = fs.readFileSync(files.source, 'utf8')
    const bodies = caseBodies(source)
    if (!bodies) {
        console.error(`no \`switch (item.kind)\` read from ${path.relative(ROOT, files.source)}`)
        process.exit(2)
    }
    const { missing, answered, unreachable } = dispositions(kinds, bodies, caseBodies(source, false))
    for (const kind of answered) console.log(`  ${kind}: says what it does about the region`)
    for (const kind of unreachable) {
        console.log(
            `  ${kind}: no answer in code -- its case body names one only in a comment, a string or a literal-false branch`,
        )
    }
    for (const kind of missing) {
        if (unreachable.includes(kind)) continue
        console.log(
            `  ${kind}: no answer -- its case body names none of \`region.leave()\`, \`region.safepoint(\`, \`item.leaveAfter\``,
        )
    }
    printGuardCount(NAME, missing.length)
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) main()