// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Where a run's numbers came from, on one line next to them.
 *
 * Four rewrites in one night came from a number without its provenance: `refs/remotes` that were one
 * fetch stale ("those four commits are on no branch"), a `build.ninja` read as if it were
 * `build-Release.ninja`, a lane's readings filed as `develop`'s, and a `-NoBuild` run's hollow exit
 * code read as a failure. Every one of them was a correct number attributed to the wrong artifact.
 *
 * So every run states, beside its `[SUMMARY]`:
 *
 *   [provenance] tip 4f1c... | binary built 2026-11-02T11:37:43+08:00 | tree /abs/path | tier fast | jobs 8
 *
 * Three rules that are the whole point:
 *
 * **`tip` is the tested tree's sha, not a branch's.** `git rev-parse HEAD` of the checkout the tests
 * ran in -- never `origin/develop`, which is a different artifact with a different commit on it.
 *
 * **A dirty tree has no tip.** `(dirty: 3 files)` instead of a sha: the sha names the commit, and the
 * code that ran is that commit plus three edits nobody recorded, so printing the sha would be
 * claiming a provenance that does not exist. This is the one field a reader is most likely to trust.
 *
 * **`binary built` is the binary's mtime, not the build's start or finish time.** "I ran the build"
 * is not "the binary is new": a link that failed, a stale `out/latest`, or a copy of another tree's
 * artifacts all leave the log looking right and the executable old. The file's own timestamp is what
 * the process that ran was.
 */

// Module level, like every other script in the repository (scripts/lib/child-process.mjs is where
// a child's console window is hidden on Windows): this is an ES module, and a `require` written
// inside one throws `ReferenceError: require is not defined` at the call -- a failure the `try`
// below answers with `null`, which reads as "this tree has no lease" rather than "this could not
// be read". See `slotLeaseOf` for the two things `null` is allowed to mean.
import { readFileSync } from 'node:fs'
import { basename, isAbsolute, join } from 'node:path'
import { execFileSync } from '../../scripts/lib/child-process.mjs'

export function formatIsoTime(date) {
    if (!(date instanceof Date) || Number.isNaN(date.getTime())) return 'unknown'
    const pad = (value, width = 2) => String(value).padStart(width, '0')
    const offsetMin = -date.getTimezoneOffset()
    const sign = offsetMin >= 0 ? '+' : '-'
    const offset = `${sign}${pad(Math.floor(Math.abs(offsetMin) / 60))}:${pad(Math.abs(offsetMin) % 60)}`
    return (
        `${date.getFullYear()}-${pad(date.getMonth() + 1)}-${pad(date.getDate())}` +
        `T${pad(date.getHours())}:${pad(date.getMinutes())}:${pad(date.getSeconds())}${offset}`
    )
}

/**
 * The line, from what the runner measured. `sha` is what `git rev-parse HEAD` printed (a full 40
 * characters), or null when there is no repository or no commit; `dirty` counts the files
 * `git status --porcelain` lists. A dirty tree prints no sha at all -- see above.
 */
/**
 * The lease the tree's slot is held under, if the pool recorded one.
 *
 * A slot is a lease (internal/tools/new-worktree.ps1): the holder, when it was taken and the commit
 * the tree was left at. A reading taken on a tree that was taken from under the run is void, and
 * without these fields it reads exactly like a reading of this tree -- which is how two lanes came
 * to believe they had measured the same checkout. The file is the one `new-worktree.ps1` writes in
 * the git common directory, so every worktree of the repository sees the same leases.
 *
 * Returns `null` when the tree is not a pool slot, has no lease, or the store cannot be read: a tree
 * outside the pool is not an error, it simply has no slot. `null` means those and nothing else --
 * the imports this uses are the module's, so a call cannot fail the way the `require` it used to
 * call did (`ReferenceError` into the `catch` below, which answered `null` for every tree).
 */
export function slotLeaseOf(tree) {
    try {
        if (!tree) return null
        const common = execFileSync('git', ['-C', tree, 'rev-parse', '--git-common-dir'], {
            encoding: 'utf8',
            windowsHide: true,
            stdio: ['ignore', 'pipe', 'ignore'],
            // The tree this asks about is the one it names: a `GIT_DIR` inherited from a hook would
            // answer for the checkout the hook runs in instead (test/tools/git-env.mjs).
            env: (() => {
                const env = { ...process.env }
                for (const key of ['GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE', 'GIT_COMMON_DIR']) delete env[key]
                return env
            })(),
        }).trim()
        if (!common) return null
        const dir = isAbsolute(common) ? common : join(tree, common)
        const store = join(dir, 'camel-slot-leases.json')
        const doc = JSON.parse(readFileSync(store, 'utf8'))
        const name = basename(tree.replace(/[\\/]+$/, ''))
        const lease = doc && doc[name]
        if (!lease || !lease.holder) return null
        return { slot: name, lease: lease.claimedAt || 'unknown', slotSha: lease.sha || 'unknown' }
    } catch {
        return null
    }
}

export function provenanceLine({
    sha,
    dirty,
    binaryBuilt,
    binaryArtefact,
    tree,
    tier,
    jobs,
    slot,
    lease,
    slotSha,
}) {
    const count = Number.isFinite(dirty) && dirty > 0 ? dirty : 0
    const tip = count > 0 ? `(dirty: ${count} files)` : sha || 'unknown'
    const built = binaryBuilt || 'unknown'
    const place = tree || 'unknown'
    const layer = tier || 'fast'
    const width = Number.isFinite(jobs) ? jobs : 'unknown'
    // What the binary IS, beside when it was made: a build stamp and a file's mtime can both agree
    // with a tree while the file below them is another build's (two runs share one checkout). The
    // hash is the field a reader can compare between two lines and settle that themselves.
    const artefact = binaryArtefact
        ? ` | artefact ${binaryArtefact.name} mtime ${binaryArtefact.mtime || 'unknown'} sha256 ${binaryArtefact.hash || 'unknown'}`
        : ''
    // The slot the tree belongs to, when it is a pool slot with a lease: a reader can then tell a
    // reading of this lease from one taken after the tree was taken over. Both fields or neither --
    // a line with only one of them is treated as having no slot information at all.
    const leaseOf = slot && lease && slotSha ? { slot, lease, slotSha } : slotLeaseOf(place)
    const slotField = leaseOf
        ? ` | slot ${leaseOf.slot} lease ${leaseOf.lease} slot_sha ${leaseOf.slotSha}`
        : ''
    return `tip ${tip} | binary built ${built}${artefact} | tree ${place} | tier ${layer} | jobs ${width}${slotField}`
}

/**
 * The mark a run carries when it was allowed past the `-NoBuild` guard.
 *
 * `-AllowStale` hands the plan an install the guard refused, so the numbers below it belong to
 * another artifact -- and without a mark they read exactly like a run of this tree. `camel-remote.ps1`
 * takes the `[STALE-ALLOWED ...]` line `scripts/build-info.js check` prints (both hashes: what
 * answered, and what this tree would have built) and exports it; the runner appends it to the plan
 * line, the provenance line and the `[SUMMARY]`. Empty on every other run, so a correct run's shape
 * does not change.
 */
export const STALE_ALLOWED_ENV = 'CAMEL_GATE_STALE_ALLOWED'

/**
 * What the wrapper discarded to put the host checkout back on the commit this run reads.
 *
 * `camel-remote.ps1` restores its checkout to the commit before every run; when that removed a
 * modified or an untracked file it exports the sentence it printed (`restoring <tree> to <sha>:
 * discarding N change(s): <paths>`), and the provenance line carries it as ` | restored <sentence>`.
 * Empty when nothing was discarded, so a run on a tree that already was the commit reads as before.
 */
export const TREE_RESTORED_ENV = 'CAMEL_TREE_RESTORED'

export function treeRestoredMark(env = process.env) {
    const raw = (env[TREE_RESTORED_ENV] || '').trim()
    return raw === '' ? '' : ` | restored ${raw}`
}

export function staleAllowedMark(env = process.env) {
    const raw = (env[STALE_ALLOWED_ENV] || '').trim()
    return raw === '' ? '' : ` ${raw}`
}
