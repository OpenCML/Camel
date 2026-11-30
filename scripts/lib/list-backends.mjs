// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The back ends a change asks to have read: the answer of the selection file, through
// `scripts/test.js --changed --list-backends` run in the tree being measured. One reading of that
// command's output for every tool that needs it (the merge tool and the promotion tool), so the two
// cannot disagree about what an answer, a missing answer and a failed question are:
//
//   - a list of names: those back ends are read;
//   - null: the selection file sets no limit (the command printed a `(` line), every back end is read;
//   - an Error: the command could not be run, exited non-zero, or printed no name and no `(` line.
//     There is no answer then, and none is made up: a caller that wanted "all" would have to say so.

import { spawnSync } from 'node:child_process'
import path from 'node:path'

/**
 * @param {object} options
 * @param {string} options.tree         the tree whose selection file answers
 * @param {string[]} [options.args]     extra arguments (`--changed-files <file>`)
 * @param {object} [options.env]        extra environment (`CAMEL_TEST_BASE`)
 * @returns {string[] | null}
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
    const names = []
    for (const raw of (run.stdout || '').split(/\r?\n/)) {
        const line = raw.trim()
        if (!line || line.startsWith('[')) continue
        if (line.startsWith('(')) return null
        names.push(line)
    }
    if (names.length === 0) throw new Error('the back ends could not be listed (the command printed no back end and no "no limit" line)')
    return [...new Set(names)]
}
