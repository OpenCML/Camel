// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The back ends a change asks to have read: the answer of the selection file, through
// `scripts/test.js --changed --list-backends` run in the tree being measured. One reading of that
// command's output for every tool that needs it (the merge tool and the promotion tool), so the two
// cannot disagree about what an answer, a missing answer and a failed question are:
//
//   - `{ backends: [names], why }`: those back ends are read;
//   - `{ backends: null, why }`: every back end is read (the command printed a `(` line), and `why`
//     is the sentence the runner printed about the change that asked for it;
//   - an Error: the command could not be run, exited non-zero, or printed no name and no `(` line.
//     There is no answer then, and none is made up: a caller that wanted "all" would have to say so.
//
// `why` is the runner's own header line, `backends: <reason>` on standard error: `default (<name>)`
// when the change touches no back end, `all (because <path> (<name>) changed)` when it does. The names
// stay on standard output, so the answer a caller parses is unchanged; the line is read from standard
// error because a reading's "why these back ends" belongs beside the answer, not inside it. A runner
// too old to print the line gives `why: null`, and the caller says so rather than inventing a reason.

import { spawnSync } from './child-process.mjs'
import path from 'node:path'

/**
 * @param {object} options
 * @param {string} options.tree         the tree whose selection file answers
 * @param {string[]} [options.args]     extra arguments (`--changed-files <file>`)
 * @param {object} [options.env]        extra environment (`CAMEL_TEST_BASE`)
 * @returns {{ backends: string[] | null, why: string | null }}
 */
export function listBackends({ tree, args = [], env = {} }) {
    const script = path.join(tree, 'scripts', 'test.js')
    const run = spawnSync(process.execPath, [script, '--changed', ...args, '--list-backends'], {
        cwd: tree,
        encoding: 'utf8',
        env: { ...process.env, ...env },
        maxBuffer: 64 * 1024 * 1024,
    })
    if (run.error || run.status !== 0) {
        const why = run.error ? run.error.message : `exit ${run.status}: ${`${run.stdout || ''}${run.stderr || ''}`.trim().split('\n').slice(-3).join(' | ')}`
        throw new Error(`the back ends could not be listed (${why})`)
    }
    let line = null
    for (const raw of (run.stderr || '').split(/\r?\n/)) {
        const text = raw.trim()
        if (text.startsWith('backends: ')) line = text.slice('backends: '.length).trim()
    }
    const names = []
    let noLimit = false
    for (const raw of (run.stdout || '').split(/\r?\n/)) {
        const text = raw.trim()
        if (!text || text.startsWith('[')) continue
        if (text.startsWith('(')) {
            noLimit = true
            continue
        }
        names.push(text)
    }
    if (noLimit) return { backends: null, why: line }
    if (names.length === 0) throw new Error('the back ends could not be listed (the command printed no back end and no "no limit" line)')
    return { backends: [...new Set(names)], why: line }
}