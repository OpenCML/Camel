#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `[CACHE]` verdict, proved without a run: the install-cache guard can be shown to go red on
 * demand and to name the files that moved.
 *
 * The install's standard-library caches are read by every case of a run and written by any `camel`
 * started without `--cache-dir` (test/tools/install-cache-guard.mjs has the why). The verdict is a
 * pure function of two readings of the install's `stdlib` tree, so this case pins what a reader
 * would want of it: a pair of identical readings passes; a file that appeared, changed its bytes,
 * changed only its mtime, or went fails and is named with both readings; a `__cmc__` directory
 * that appeared or went fails; an install with no `stdlib` directory is `not judged` and not a
 * clean one; an unreadable reading is a failure; and a run inside another run's window defers to
 * the outer run rather than giving one phenomenon two verdicts.
 *
 * Everything is written under the system temporary directory and removed again, so the case
 * leaves nothing in the checkout.
 *
 * Run: node install_cache_guard.mjs
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { judgeInstallCache, readInstallCache } from '../../../../test/tools/install-cache-guard.mjs'

let failed = false
function check(label, ok, detail) {
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
    if (!ok) failed = true
}

const roots = []
function install(files = {}) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-cache-guard-'))
    roots.push(root)
    if (files === null) return root
    for (const [rel, text] of Object.entries(files)) {
        const full = path.join(root, rel)
        fs.mkdirSync(path.dirname(full), { recursive: true })
        fs.writeFileSync(full, text)
    }
    return root
}
const cache = (name, text) => ({ [`stdlib/__cmc__/${name}`]: text })

// ---- an identical pair passes -------------------------------------------------------------------
{
    const root = install(cache('prelude.cmc', 'prelude bytes'))
    const before = readInstallCache(root)
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('an identical pair is judged and passes', verdict.judged === true && verdict.failed === false, JSON.stringify(verdict))
    check('and counts the files and the __cmc__ directory it read', verdict.beforeCount === 1 && verdict.afterCount === 1 && verdict.dirs[0] === 'stdlib/__cmc__', JSON.stringify(verdict))
}

// ---- a file that appeared fails, and the verdict names it ---------------------------------------
{
    const root = install(cache('prelude.cmc', 'prelude bytes'))
    const before = readInstallCache(root)
    fs.writeFileSync(path.join(root, 'stdlib', '__cmc__', 'tensor.cmc'), 'tensor bytes')
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('a file that appeared fails the run', verdict.failed === true, JSON.stringify(verdict))
    check('and the verdict names the file with its size', verdict.appeared.length === 1 && verdict.appeared[0].path === 'stdlib/__cmc__/tensor.cmc' && verdict.appeared[0].size === 12, JSON.stringify(verdict.appeared))
}

// ---- a file whose bytes changed fails and carries both readings ---------------------------------
{
    const root = install(cache('prelude.cmc', 'old bytes'))
    const before = readInstallCache(root)
    fs.writeFileSync(path.join(root, 'stdlib', '__cmc__', 'prelude.cmc'), 'new, longer bytes')
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('a file whose bytes changed fails the run', verdict.failed === true, JSON.stringify(verdict))
    const one = verdict.changed[0]
    check('and the verdict names it', verdict.changed.length === 1 && one.path === 'stdlib/__cmc__/prelude.cmc', JSON.stringify(verdict.changed))
    check('with the size before and after', one.beforeSize === 9 && one.afterSize === 17, JSON.stringify(one))
    check('and both SHA-256 readings', one.beforeSha256 !== one.afterSha256 && one.beforeSha256.length === 64 && one.afterSha256.length === 64, JSON.stringify(one))
}

// ---- a file written with the bytes it already had is still a write ------------------------------
{
    const root = install(cache('prelude.cmc', 'same bytes'))
    const before = readInstallCache(root)
    const file = path.join(root, 'stdlib', '__cmc__', 'prelude.cmc')
    // Put the old mtime back for one moment so the write cannot be told apart by time alone, then
    // write again: the content is equal and the mtime moved, which is what a rewrite looks like.
    const old = fs.statSync(file)
    fs.writeFileSync(file, 'same bytes')
    fs.utimesSync(file, old.atime, new Date(old.mtimeMs + 5000))
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('same bytes with a new mtime fails the run', verdict.failed === true, JSON.stringify(verdict))
    check('and is reported as rewritten, not changed', verdict.changed.length === 0 && verdict.rewritten.length === 1 && verdict.rewritten[0].path === 'stdlib/__cmc__/prelude.cmc', JSON.stringify(verdict))
}

// ---- a file that went fails ---------------------------------------------------------------------
{
    const root = install({ ...cache('prelude.cmc', 'prelude bytes'), ...cache('tensor.cmc', 'tensor bytes') })
    const before = readInstallCache(root)
    fs.rmSync(path.join(root, 'stdlib', '__cmc__', 'tensor.cmc'))
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('a file that went fails the run', verdict.failed === true, JSON.stringify(verdict))
    check('and the verdict names it', verdict.removed.length === 1 && verdict.removed[0].path === 'stdlib/__cmc__/tensor.cmc', JSON.stringify(verdict.removed))
}

// ---- a __cmc__ directory that appeared or went fails --------------------------------------------
{
    const root = install(cache('prelude.cmc', 'prelude bytes'))
    const before = readInstallCache(root)
    fs.mkdirSync(path.join(root, 'stdlib', '__cmc__', 'nested'), { recursive: true })
    fs.mkdirSync(path.join(root, 'stdlib', 'rulesets', '__cmc__'), { recursive: true })
    fs.writeFileSync(path.join(root, 'stdlib', 'rulesets', '__cmc__', 'int8.cmc'), 'rules')
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('a __cmc__ directory that appeared fails the run', verdict.failed === true, JSON.stringify(verdict))
    check('and the verdict names the directory', verdict.appearedDirs.includes('stdlib/rulesets/__cmc__'), JSON.stringify(verdict.appearedDirs))

    const gone = install(cache('prelude.cmc', 'prelude bytes'))
    const beforeGone = readInstallCache(gone)
    fs.rmSync(path.join(gone, 'stdlib', '__cmc__'), { recursive: true })
    const afterGone = readInstallCache(gone)
    const removed = judgeInstallCache({ before: beforeGone, after: afterGone })
    check('a __cmc__ directory that went fails the run', removed.failed === true && removed.removedDirs.includes('stdlib/__cmc__'), JSON.stringify(removed))
}

// ---- an install with no stdlib is not judged, and not clean -------------------------------------
{
    const root = install(null)
    const before = readInstallCache(root)
    const after = readInstallCache(root)
    const verdict = judgeInstallCache({ before, after })
    check('an install with no stdlib is not judged', verdict.judged === false && verdict.failed === false, JSON.stringify(verdict))
    check('and says why instead of printing clean', /no stdlib directory/.test(verdict.reason), verdict.reason)

    // A run that creates the stdlib tree may not hide behind that answer: the tree was not there
    // before the run and is after it, which is a write into the install.
    fs.mkdirSync(path.join(root, 'stdlib', '__cmc__'), { recursive: true })
    fs.writeFileSync(path.join(root, 'stdlib', '__cmc__', 'prelude.cmc'), 'x')
    const created = judgeInstallCache({ before, after: readInstallCache(root) })
    check('a run that created the stdlib tree fails', created.judged === true && created.failed === true, JSON.stringify(created))
    check('and names the directory and the file', created.appearedDirs.includes('stdlib/__cmc__') && created.appeared[0].path === 'stdlib/__cmc__/prelude.cmc', JSON.stringify(created))
}

// ---- a reading that could not be taken is a failure ---------------------------------------------
{
    const unreadable = (reason) => ({ ok: false, reason })
    const root = install(cache('prelude.cmc', 'prelude bytes'))
    const good = readInstallCache(root)
    const beforeBad = judgeInstallCache({ before: unreadable('permission denied'), after: good })
    check('a before-reading that failed is red', beforeBad.judged === false && beforeBad.failed === true && /before the run/.test(beforeBad.reason), JSON.stringify(beforeBad))
    const afterBad = judgeInstallCache({ before: good, after: unreadable('permission denied') })
    check('an after-reading that failed is red', afterBad.judged === false && afterBad.failed === true && /after the run/.test(afterBad.reason), JSON.stringify(afterBad))
    const noBefore = judgeInstallCache({ before: null, after: good })
    check('a missing before-reading is red, not clean', noBefore.judged === false && noBefore.failed === true, JSON.stringify(noBefore))
}

// ---- one phenomenon, one verdict: a nested run defers to the outer one --------------------------
{
    const root = install(cache('prelude.cmc', 'prelude bytes'))
    const before = readInstallCache(root)
    fs.writeFileSync(path.join(root, 'stdlib', '__cmc__', 'tensor.cmc'), 'new')
    const after = readInstallCache(root)
    const nested = judgeInstallCache({ before, after, role: 'nested' })
    check('a nested run defers and does not fail', nested.judged === false && nested.failed === false && nested.deferred === 'nested', JSON.stringify(nested))
    check('and says the outer run owns the verdict', /outer run/.test(nested.reason), nested.reason)
    const outer = judgeInstallCache({ before, after, role: 'outer' })
    check('the same readings make the outer run fail', outer.judged === true && outer.failed === true, JSON.stringify(outer))
    const unmarked = judgeInstallCache({ before, after })
    check('a run nobody marked judges (the wrong default is not silence)', unmarked.judged === true && unmarked.failed === true, JSON.stringify(unmarked))
}

for (const root of roots) fs.rmSync(root, { recursive: true, force: true })
console.log(failed ? 'FAILED' : 'PASS')
process.exit(failed ? 1 : 0)
