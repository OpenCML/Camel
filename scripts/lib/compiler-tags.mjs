// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The tags the compiler knows, read from the compiler.
 *
 * A tool that reads a declaration file and meets a `#name` line must not keep its own list of the
 * tags a declaration may carry: the compiler registers them (`declareStandardTags`, and the `tag`
 * declarations of the modules a program imports), and a second list drifts from it. The tool asks
 * `camel inspect --tags <program>` instead, which prints
 *
 *     standard tags:
 *       nondeterministic on nodes
 *       impl on func<kernel: string>
 *     tags of <module>:
 *       <module>::<name> on <position>, <position>
 *
 * one line per tag with the positions it allows. A tag written on a function is allowed when the
 * table lists `func` for it, or `nodes`: a `nodes` tag written on a function holds for the nodes of
 * its body (design principles 6.2).
 */

import { spawnSync as defaultSpawnSync } from './child-process.mjs'

const TAG_LINE = /^ {2}(\S+) on ([a-z, ]*?)(?: = \[.*\])?(?:<.*>)?$/

/** The table in `text` (the output of `camel inspect --tags`): tag name -> Set of position names. */
export function parseTagTable(text) {
    const table = new Map()
    for (const line of text.split(/\r?\n/)) {
        const m = line.match(TAG_LINE)
        if (!m) continue
        const positions = new Set(m[2].split(',').map((p) => p.trim()).filter(Boolean))
        table.set(m[1], positions)
    }
    return table
}

/**
 * Runs `<exe> inspect --tags <probe>` and returns the table. Throws, saying why, when the compiler
 * cannot be started, exits non-zero, or prints no tag at all; there is no other source to fall back
 * to.
 */
export function loadCompilerTags({ exe, probe, env, spawnSync = defaultSpawnSync }) {
    const run = spawnSync(exe, ['inspect', '--tags', probe], {
        encoding: 'utf8',
        maxBuffer: 1 << 26,
        env,
    })
    if (run.error) {
        throw new Error(`could not read the compiler's tag table: ${exe} inspect --tags failed to start: ${run.error.message}`)
    }
    if (run.status !== 0) {
        throw new Error(
            `could not read the compiler's tag table: camel inspect --tags failed (exit ${run.status}): ${run.stderr || run.stdout}`,
        )
    }
    const table = parseTagTable(run.stdout || '')
    if (table.size === 0) {
        throw new Error(`could not read the compiler's tag table: camel inspect --tags printed no tag (${exe})`)
    }
    return table
}

/** The names written by a tag line (`#a`, `#a(1)`, `#[a, b(2)]`), in order. */
export function writtenTagNames(line) {
    let text = line.trim().replace(/^#/, '')
    if (text.startsWith('[')) text = text.slice(1)
    const names = []
    let depth = 0
    let start = 0
    const take = (end) => {
        const m = text.slice(start, end).trim().match(/^[A-Za-z_][\w:]*/)
        if (m) names.push(m[0])
    }
    for (let i = 0; i < text.length; i++) {
        const c = text[i]
        if ('(['.includes(c)) depth++
        else if (')'.includes(c)) depth--
        else if (c === ']' && depth === 0) {
            take(i)
            return names
        } else if (c === ']') depth--
        else if (c === ',' && depth === 0) {
            take(i)
            start = i + 1
        }
    }
    take(text.length)
    return names
}

/**
 * The tags of `line` the table does not allow on a function: `{ name, reason }` for each, where
 * the reason says whether the compiler has no such tag or has it for other positions only.
 */
export function refusedOnFunction(table, line) {
    const refused = []
    for (const name of writtenTagNames(line)) {
        let positions = table.get(name)
        if (positions === undefined) {
            for (const [qualified, found] of table) {
                if (qualified.endsWith(`::${name}`)) positions = found
            }
        }
        if (positions === undefined) {
            refused.push({ name, reason: `'${name}' is not in the compiler's tag table` })
        } else if (!positions.has('func') && !positions.has('nodes')) {
            refused.push({ name, reason: `the compiler's tag table lists '${name}' on ${[...positions].join(', ') || 'no position'}, not on a function` })
        }
    }
    return refused
}
