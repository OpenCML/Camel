// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a merge of a batch reads, in one place: the plans `node scripts/test.js --changed --list`
 * names for the change against the integration tip the batch started from, read whole, and the back
 * ends `--changed --list-backends` names, on the two layers of those plans (`MERGE_TIER`). The merge
 * seat (`scripts/merge-batch.mjs`) asks it of the merged tree; `node scripts/test.js --as-merge` asks
 * it of a branch rebased on that tip and reads exactly that, so a branch handed in that way has
 * already been read as the merge would read it. A selector that cannot answer is an error, never an
 * empty selection.
 *
 * Why two layers and not the fast one: a plan's slow entries are the ones the fast layer never
 * starts, so a merge that read only the fast layer could push a slow red nobody had seen -- five of
 * them arrived that way in one night. The layers not read are the ones no merge can stand for: the
 * milestone entries are read at a milestone, and the debug entries need a Debug build.
 */

export const MERGE_TIER = 'fast,slow'

import path from 'node:path'
import { spawnSync } from './child-process.mjs'
import { listBackends } from './list-backends.mjs'

const toSlashes = (text) => text.replace(/\\/g, '/').replace(/^\.\//, '')

function ask(tree, base, flag, changedFiles) {
    const script = path.join(tree, 'scripts', 'test.js')
    const run = spawnSync(process.execPath, [script, '--changed', flag, ...(changedFiles ? ['--changed-files', changedFiles] : [])], {
        cwd: tree,
        encoding: 'utf8',
        env: { ...process.env, CAMEL_TEST_BASE: base },
        maxBuffer: 64 * 1024 * 1024,
    })
    if (run.error || run.status !== 0) {
        throw new Error(run.error ? run.error.message : `exit ${run.status}: ${(run.stdout + run.stderr).trim().split('\n').slice(-3).join(' | ')}`)
    }
    return run.stdout || ''
}

/** The plans the change touches, relative to the tree: the selector's answer, and nothing added here. */
export function selectedPlans(tree, base, changedFiles = null) {
    const plans = []
    for (const raw of ask(tree, base, '--list', changedFiles).split(/\r?\n/)) {
        const line = raw.trim()
        if (!line || line.startsWith('[') || line.startsWith('(no plan')) continue
        const rel = path.isAbsolute(line) ? path.relative(tree, line) : line
        plans.push(toSlashes(rel))
    }
    return [...new Set(plans)]
}

/**
 * The back ends the change is read on, and the line that says why: the default back end alone, or
 * every back end when the change touches one back end's sources (`{ backends, why }`, `backends` null
 * meaning all). The reading of the selector's answer is `lib/list-backends.mjs`, shared with the
 * promotion tool: no answer is an error, and the reason is not invented here.
 */
export function selectedBackends(tree, base, changedFiles = null) {
    return listBackends({ tree, args: changedFiles ? ['--changed-files', changedFiles] : [], env: { CAMEL_TEST_BASE: base } })
}

export function mergeSelection(tree, base, changedFiles = null) {
    return { plans: selectedPlans(tree, base, changedFiles), backends: selectedBackends(tree, base, changedFiles), tier: MERGE_TIER }
}
