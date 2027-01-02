// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The install-cache guard end to end: the runner's own report, the file names it prints, and the
 * exit code it gives the run.
 *
 * `test/cases/repo/tools/install_cache_guard.mjs` pins the verdict as a pure function; this test
 * starts the runner itself against a stand-in install whose `stdlib/__cmc__` a node case writes
 * into. The case tools are node scripts, so the empty `bin/camel` of the stand-in is never started:
 * what is measured is the runner's `[CACHE]` line, the `install_cache` record, and the exit code
 * the run ends with.
 *
 * Four runs, each with a cache tree of its own and a results root under the system temporary
 * directory (never the checkout's `test/results`):
 *
 *   1. a case that writes `stdlib/__cmc__/probe.cmc` into the install -> the case passes, the run
 *      prints `[FAIL] [CACHE]` naming the file, records it in summary.json, and exits 1;
 *   2. a case that only reads `stdlib/__cmc__/prelude.cmc` -> the run is clean and exits 0: a read
 *      hit of the pre-generated container is not a write;
 *   3. a stand-in install with no `stdlib` at all -> the guard says `not judged` and exits 0, which
 *      is what the runner's other fixture tests (plans of node cases, no library) rely on;
 *   4. the same writing case started as a nested run (`CAMEL_TREE_GUARD=nested`, the mark the outer
 *      runner gives its children) -> the run defers (`[CACHE] nested:`) and exits 0, because the
 *      outer run owns the one verdict on the shared install.
 *
 * Run with `node test/tools/install-cache-guard.test.mjs`.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const runner = path.join(here, 'run-tests.mjs')
const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-cache-guard-test-'))

/** A stand-in install: `bin/camel` and, when `cache` is given, `stdlib/__cmc__/prelude.cmc`. */
function install(name, { cache = true } = {}) {
    const root = path.join(work, name)
    fs.mkdirSync(path.join(root, 'bin'), { recursive: true })
    fs.writeFileSync(path.join(root, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel'), '')
    if (cache) {
        fs.mkdirSync(path.join(root, 'stdlib', '__cmc__'), { recursive: true })
        fs.writeFileSync(path.join(root, 'stdlib', '__cmc__', 'prelude.cmc'), 'prelude bytes')
    }
    return root
}

/** A one-case plan of a node tool and the case it starts, written under `work`. */
function plan(name, body) {
    const dir = path.join(work, name)
    fs.mkdirSync(dir, { recursive: true })
    fs.writeFileSync(path.join(dir, 'case.mjs'), body)
    fs.writeFileSync(
        path.join(dir, 'case.plan.toml'),
        `id = "selftest.cache_guard_${name}"\ntier = "fast"\n\n[[tests]]\nname = "${name}"\nkind = "behavior"\n` +
            `tool = "node"\ncase = "case.mjs"\nargs = ["\${case}"]\nexpect_exit = 0\n`
    )
    return { plan: path.join(dir, 'case.plan.toml'), dir }
}

let runId = 0
function run(planFile, installRoot, { env = {}, resultsRoot } = {}) {
    const name = `cache-guard-${process.pid}-${runId++}`
    const results = resultsRoot ?? path.join(work, 'results')
    fs.mkdirSync(results, { recursive: true })
    const proc = spawnSync(
        process.execPath,
        [runner, '--camel', path.join(installRoot, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel'), '--jobs', '1', planFile],
        {
            cwd: repo,
            encoding: 'utf8',
            windowsHide: true,
            timeout: 300000,
            env: {
                ...process.env,
                // The test must start an outer run: the run that started this test (repo/tools/
                // selfchecks) marked its children nested, and a nested run would defer instead of
                // judging the fake install the test wants judged.
                CAMEL_TREE_GUARD: '',
                CAMEL_TEST_RESULTS_ROOT: results,
                CAMEL_TEST_RUN_NAME: name,
                ...env
            }
        }
    )
    const output = stripAnsi(`${proc.stdout ?? ''}${proc.stderr ?? ''}`)
    let summary = null
    try {
        summary = JSON.parse(fs.readFileSync(path.join(results, 'log', name, 'summary.json'), 'utf8'))
    } catch {
        // No summary is a check of its own below; the exit code and the line still say what ran.
    }
    return { status: proc.status, output, summary }
}

try {
    const write = plan(
        'write',
        "import fs from 'node:fs'; import path from 'node:path'; " +
            "fs.writeFileSync(path.join(process.env.CAMEL_HOME, 'stdlib', '__cmc__', 'probe.cmc'), 'probe bytes'); " +
            "console.log('checks, 0 failed')"
    )
    const read = plan(
        'read',
        "import fs from 'node:fs'; import path from 'node:path'; " +
            "const text = fs.readFileSync(path.join(process.env.CAMEL_HOME, 'stdlib', '__cmc__', 'prelude.cmc'), 'utf8'); " +
            "if (text !== 'prelude bytes') throw new Error('read ' + text); console.log('checks, 0 failed')"
    )
    const plain = plan('plain', "console.log('checks, 0 failed')")

    // ---- 1. a case that writes beside the installed stdlib fails the run ---------------------
    {
        const root = install('install-write')
        const result = run(write.plan, root)
        check('the writing case itself passes', /\[SUMMARY\] total: 1, pass: 1, fail: 0/.test(result.output), result.output.split('\n').filter((line) => line.includes('[SUMMARY]')).join(' | '))
        check('the cache guard fails the run', result.status === 1, `exit ${result.status}`)
        check('the line says the run wrote into the install', /\[FAIL\] \[CACHE\] the run wrote into the install's standard-library caches/.test(result.output), result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | '))
        check('and names the file that appeared', /\+ stdlib\/__cmc__\/probe\.cmc \(\d+ bytes?, written \d\d:\d\d:\d\d\)/.test(result.output), result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | '))
        check('the case really wrote into the install', fs.existsSync(path.join(root, 'stdlib', '__cmc__', 'probe.cmc')))
        check('the record carries the verdict and the file', result.summary?.install_cache?.judged === true && result.summary?.install_cache?.failed === true && result.summary?.install_cache?.appeared?.[0]?.path === 'stdlib/__cmc__/probe.cmc', JSON.stringify(result.summary?.install_cache))
        check('the record keeps both readings as well', result.summary?.install_cache?.beforeCount === 1 && result.summary?.install_cache?.afterCount === 2, JSON.stringify(result.summary?.install_cache))
        check('the tree verdict stays clean: the write is in the install, not the checkout', result.summary?.tree?.judged === true && result.summary?.tree?.failed === false, JSON.stringify(result.summary?.tree))
    }

    // ---- 2. a read hit of a pre-generated container is not a write --------------------------
    {
        const root = install('install-read')
        const before = fs.statSync(path.join(root, 'stdlib', '__cmc__', 'prelude.cmc'))
        const result = run(read.plan, root)
        const after = fs.statSync(path.join(root, 'stdlib', '__cmc__', 'prelude.cmc'))
        check('the reading case passes', /\[SUMMARY\] total: 1, pass: 1, fail: 0/.test(result.output), result.output.split('\n').filter((line) => line.includes('[SUMMARY]')).join(' | '))
        check('a read hit leaves the run green', result.status === 0, `exit ${result.status}: ${result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | ')}`)
        check('the line reports the caches byte for byte as they were', /\[CACHE\] clean: the install's standard-library caches are byte for byte what they were before the run \(1 file under 1 __cmc__ directory, 0 changed\)/.test(result.output), result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | '))
        check('the pre-generated container is unchanged, mtime included', before.size === after.size && before.mtimeMs === after.mtimeMs, `${before.mtimeMs} -> ${after.mtimeMs}`)
        check('the record says it was judged and clean', result.summary?.install_cache?.judged === true && result.summary?.install_cache?.failed === false && result.summary?.install_cache?.afterCount === 1, JSON.stringify(result.summary?.install_cache))
    }

    // ---- 3. a stand-in install with no stdlib is not judged, and that is not a failure -------
    {
        const root = install('install-plain', { cache: false })
        const result = run(plain.plan, root)
        check('a run whose install has no stdlib stays green', result.status === 0, `exit ${result.status}`)
        check('and says the guard was not judged, not that it was clean', /\[CACHE\] not judged: the install has no stdlib directory/.test(result.output), result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | '))
        check('the record says not judged and not failed', result.summary?.install_cache?.judged === false && result.summary?.install_cache?.failed === false, JSON.stringify(result.summary?.install_cache))
    }

    // ---- 4. a nested run defers the verdict to the outer run ---------------------------------
    {
        const root = install('install-nested')
        const result = run(write.plan, root, { env: { CAMEL_TREE_GUARD: 'nested' } })
        check('a nested run that would have failed exits 0', result.status === 0, `exit ${result.status}: ${result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | ')}`)
        check('and says the outer run owns the verdict', /\[CACHE\] nested: install cache guard deferred to the outer run/.test(result.output), result.output.split('\n').filter((line) => line.includes('[CACHE]')).join(' | '))
        check('the nested run really wrote the file it did not judge', fs.existsSync(path.join(root, 'stdlib', '__cmc__', 'probe.cmc')))
        check('the record carries the deferral', result.summary?.install_cache?.judged === false && result.summary?.install_cache?.deferred === 'nested', JSON.stringify(result.summary?.install_cache))
    }
} finally {
    fs.rmSync(work, { recursive: true, force: true })
}

console.log(`install cache guard: ${checks} checks, ${failed} failed`)
if (failed > 0) process.exitCode = 1
