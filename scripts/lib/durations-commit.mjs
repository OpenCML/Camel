// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A promotion's per-case times, committed on its record branch, without the file ever being written
 * into a checkout.
 *
 * The table is a reading, not a record: it belongs on the record branch, where the comparison reads
 * it through `git show <branch>:<path>`. Copying it into a publish tree and committing it there puts
 * eight thousand lines into whatever checkout that tree is, and any later `git add -A` in that tree
 * carries them into the tree that lands. So the commit is made with plumbing: the text becomes a
 * blob, a temporary index is read from the base commit, the one path is added to it, and the tree is
 * committed on top of the base. Nothing is checked out, and a failure at any step leaves the working
 * tree exactly as it was.
 */

import { spawnSync } from './child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

function gitRun(worktree, args, { input = null, env = null, allowFailure = false } = {}) {
    const run = spawnSync('git', ['-C', worktree, ...args], {
        encoding: 'utf8',
        input,
        env: env ? { ...process.env, ...env } : process.env,
        maxBuffer: 256 * 1024 * 1024,
    })
    if (run.status !== 0) {
        if (allowFailure) return null
        throw new Error(`git ${args.join(' ')} failed: ${(run.stderr || run.error?.message || '').trim()}`)
    }
    return run.stdout.replace(/\n+$/, '')
}

/**
 * Commit `text` at `reportPath` on top of `base`, in the repository `worktree` belongs to.
 *
 * `indexFile` is where the temporary index goes; passing one is how a caller tests the failure path
 * (an index file in a directory that does not exist makes `read-tree` fail). The index is removed
 * afterwards unless the caller named it.
 */
export function commitDurationsOnBranch({ worktree, base, reportPath, text, message, indexFile = null }) {
    const blob = gitRun(worktree, ['hash-object', '-w', '--stdin'], { input: text })
    const index = indexFile || path.join(os.tmpdir(), `camel-durations-${process.pid}-${process.hrtime.bigint()}.index`)
    const env = { GIT_INDEX_FILE: index }
    try {
        gitRun(worktree, ['read-tree', base], { env })
        gitRun(worktree, ['update-index', '--add', '--cacheinfo', `100644,${blob},${reportPath}`], { env })
        const tree = gitRun(worktree, ['write-tree'], { env })
        return gitRun(worktree, ['commit-tree', tree, '-p', base, '-m', message], { env })
    } finally {
        if (!indexFile) fs.rmSync(index, { force: true })
    }
}

/** Whether a ref carries a file, and the text of it: what a reader of the record branch asks. */
export function fileOnRef(worktree, ref, reportPath) {
    return gitRun(worktree, ['show', `${ref}:${reportPath}`], { allowFailure: true })
}