// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a run wrote into the install's standard-library caches, and which files it wrote.
 *
 * A run measures an install whose standard library carries pre-generated module caches beside its
 * sources (`out/<tag>/stdlib/__cmc__/`, `out/<tag>/stdlib/rulesets/__cmc__/`), made by
 * `scripts/collect-out.js#precompileStdlibCaches` with the compiler the install carries. The
 * library is installed once, is not written to at run time, and every case of the run reads the
 * same containers: under a `--cache-dir` root the reader checks the root first and then falls back
 * to the container beside the installed source, read-only (`docs/design/modules/cache.cn.md`).
 *
 * A `camel` started without `--cache-dir` writes a container beside the source it compiled. A
 * case that starts `camel` itself -- a node script, an embedded host, a `check` or `inspect`
 * subcommand the runner does not hand a cache root -- therefore writes into the install every
 * later case reads. The containers are keyed by source, imports, format and the compiler's build
 * fingerprint, so a write happens where the beside-source container is missing or answers a key
 * differently; `prelude.cmc` written wrong once poisoned every run that read it (the defect of
 * 895, recorded in internal/work/lines/module-cache/history.md). The install is shared by every
 * case, so the question is asked of the run as a whole, not of one case.
 *
 * So the end of every run answers the question a reader would ask by hand:
 *
 *   [CACHE] clean: the install's standard-library caches are byte for byte what they were before
 *   the run (51 files under 2 __cmc__ directories, 0 changed)
 *
 * **The verdict is two readings of the install's `stdlib` tree -- every `__cmc__` directory under
 * it, with the size, SHA-256 and mtime of each file -- one before the first test and one after the
 * last, and the failure is the difference.** Byte equality is the criterion the card names; a file
 * rewritten with the same bytes is reported too (its mtime moved and the run was writing beside the
 * installed source), as is a `__cmc__` directory that appeared or went. `stdlib` and not the whole
 * install is read because the cache lies beside the installed library sources and nowhere else:
 * `bin`, `libs` and the Python SDK carry no `.cml` source to describe. The pre-generated containers
 * read hit change no byte and no mtime -- a read and a hit are not writes -- so a run that only
 * reads them stays clean; only a write moves one of the three figures.
 *
 * Two answers that would otherwise print as clean:
 *
 *   * a reading that could not be taken is a failure, with `judged: false` and the reason on the
 *     line: `could not ask` is never `there is nothing`;
 *   * an install with no `stdlib` directory at all is nothing to watch, not a clean install, and
 *     says so: the runner's own self-tests start a stand-in install (`bin/camel` only) whose plans
 *     never compile a library, and calling that clean would be a verdict on a cache that does not
 *     exist. The reading is `judged: false, failed: false` and the line reads `not judged`.
 *
 * **One phenomenon has one owner**, the rule the tree guard states for itself: a nested run's
 * window lies inside the outer run's, and the outer run already read the install before and after
 * its whole window. A nested run therefore reads no install cache and defers its verdict to the
 * outer run, using the same `CAMEL_TREE_GUARD=nested` mark the runner sets for every process it
 * starts (test/tools/tree-guard.mjs) -- one mark for "inside an outer run's window", so the two
 * guards could not disagree about which run owns the reading.
 *
 * `atime` is not read: a read hit moves it, and a read hit is exactly what the install is for.
 */
import fs from 'node:fs'
import path from 'node:path'
import { createHash } from 'node:crypto'

/** The directory the compiler writes beside a source, and the only one this guard reads. */
export const CACHE_DIR_NAME = '__cmc__'

/** The one value that means "inside another run's window" (test/tools/tree-guard.mjs). */
const NESTED_ROLE = 'nested'

/**
 * Every `__cmc__` directory under the install's `stdlib` tree, and every file inside one.
 *
 * `files` maps the install-relative path (`stdlib/__cmc__/prelude.cmc`, `/` separators) to the
 * reading a byte change moves: size, SHA-256 and mtime. `dirs` is the set of install-relative
 * `__cmc__` directories seen, so a directory a run creates is a change even while it is empty.
 * A missing `stdlib` directory is `present: false` and not an error; a read that fails is `ok:
 * false` with the reason, which is a failure of the verdict.
 */
export function readInstallCache(installRoot) {
    const stdlib = path.join(installRoot, 'stdlib')
    let rootStat
    try {
        rootStat = fs.statSync(stdlib)
    } catch (error) {
        if (error && error.code === 'ENOENT') return { ok: true, present: false, files: new Map(), dirs: new Set() }
        return { ok: false, reason: `the install's stdlib directory could not be read: ${error && error.message ? error.message : error}` }
    }
    if (!rootStat.isDirectory()) return { ok: true, present: false, files: new Map(), dirs: new Set() }

    const files = new Map()
    const dirs = new Set()
    let failure = null

    const readCacheDir = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch (error) {
            failure = failure || `${path.relative(installRoot, dir).split(path.sep).join('/')}: ${error && error.message ? error.message : error}`
            return
        }
        for (const entry of entries) {
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) {
                readCacheDir(full)
                continue
            }
            if (!entry.isFile()) continue
            const rel = path.relative(installRoot, full).split(path.sep).join('/')
            let stat
            let bytes
            try {
                stat = fs.statSync(full)
                bytes = fs.readFileSync(full)
            } catch (error) {
                failure = failure || `${rel}: ${error && error.message ? error.message : error}`
                continue
            }
            files.set(rel, {
                size: stat.size,
                mtimeMs: stat.mtimeMs,
                sha256: createHash('sha256').update(bytes).digest('hex')
            })
        }
    }

    const walk = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch (error) {
            failure = failure || `${path.relative(installRoot, dir).split(path.sep).join('/')}: ${error && error.message ? error.message : error}`
            return
        }
        for (const entry of entries) {
            if (!entry.isDirectory()) continue
            const full = path.join(dir, entry.name)
            if (entry.name === CACHE_DIR_NAME) {
                dirs.add(path.relative(installRoot, full).split(path.sep).join('/'))
                readCacheDir(full)
            } else {
                walk(full)
            }
        }
    }
    walk(stdlib)
    if (failure) return { ok: false, reason: `the install's standard-library caches could not be read: ${failure}` }
    return { ok: true, present: true, files, dirs }
}

const sorted = (values) => [...values].sort((left, right) => left.localeCompare(right))

/**
 * The verdict, from the two readings.
 *
 * `appeared`, `removed`, `changed`, `rewritten` and the two directory lists are the difference,
 * and any of them fails; `file` on a changed entry carries both readings so the line can say what
 * the bytes were and what they are. `role` is which run is asking: a nested run answers first,
 * before either reading is looked at, for the reason the header gives.
 *
 * A `before` reading with no `stdlib` directory is `not judged` when the `after` reading also has
 * none -- there was no cache to read at either end -- and is an `appeared` failure when the run
 * created the tree, which is a write into the install by any other name.
 */
export function judgeInstallCache({ before, after, role = 'outer' } = {}) {
    if (role === NESTED_ROLE) {
        return {
            judged: false,
            failed: false,
            deferred: NESTED_ROLE,
            reason:
                'nested: install cache guard deferred to the outer run -- this run started inside ' +
                "another run's window, and the outer run read the install's caches before and after it"
        }
    }
    if (!before || !before.ok) {
        return {
            judged: false,
            failed: true,
            reason: `the install's standard-library caches could not be read before the run: ${before ? before.reason : 'no reading'}`
        }
    }
    if (!after || !after.ok) {
        return {
            judged: false,
            failed: true,
            reason: `the install's standard-library caches could not be read after the run: ${after ? after.reason : 'no reading'}`
        }
    }
    const presentAfter = after.present === true
    if (before.present !== true && !presentAfter) {
        return {
            judged: false,
            failed: false,
            reason:
                'the install has no stdlib directory: a stand-in install keeps no standard-library ' +
                'cache to read'
        }
    }
    const beforeFiles = before.present === true ? before.files : new Map()
    const afterFiles = after.present === true ? after.files : new Map()
    const beforeDirs = before.present === true ? before.dirs : new Set()
    const afterDirs = after.present === true ? after.dirs : new Set()

    const appeared = []
    const removed = []
    const changed = []
    const rewritten = []
    for (const rel of sorted(afterFiles.keys())) {
        if (!beforeFiles.has(rel)) {
            appeared.push({ path: rel, size: afterFiles.get(rel).size, mtimeMs: afterFiles.get(rel).mtimeMs })
            continue
        }
        const old = beforeFiles.get(rel)
        const now = afterFiles.get(rel)
        if (old.sha256 !== now.sha256 || old.size !== now.size) {
            changed.push({
                path: rel,
                beforeSize: old.size,
                afterSize: now.size,
                beforeSha256: old.sha256,
                afterSha256: now.sha256,
                mtimeMs: now.mtimeMs
            })
        } else if (old.mtimeMs !== now.mtimeMs) {
            // Same bytes, new mtime: the file was written with the content it already had. The
            // bytes did not move, and the write still put the run's hand on the install.
            rewritten.push({ path: rel, size: now.size, beforeMtimeMs: old.mtimeMs, mtimeMs: now.mtimeMs })
        }
    }
    for (const rel of sorted(beforeFiles.keys())) {
        if (!afterFiles.has(rel)) removed.push({ path: rel, size: beforeFiles.get(rel).size })
    }
    const appearedDirs = sorted([...afterDirs].filter((rel) => !beforeDirs.has(rel)))
    const removedDirs = sorted([...beforeDirs].filter((rel) => !afterDirs.has(rel)))
    const failed =
        appeared.length > 0 || removed.length > 0 || changed.length > 0 || rewritten.length > 0 || appearedDirs.length > 0 || removedDirs.length > 0
    return {
        judged: true,
        failed,
        beforeCount: beforeFiles.size,
        afterCount: afterFiles.size,
        dirs: sorted(afterDirs),
        appeared,
        removed,
        changed,
        rewritten,
        appearedDirs,
        removedDirs
    }
}
