// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two modules named `lib` each declare a generic rule named `add_zero`, and each rule's condition
 * calls `guard` of the module that declares it. The fixture sits under
 * `test/cases/compile/module_cache_same_name_rules/`: `a/lib.cml`'s guard accepts an `int` and its
 * rule adds 10; `b/lib.cml`'s guard accepts a `string` and its rule adds 20. `a/one.cml` and
 * `b/one.cml` each import their own `lib` and rewrite the redex through `lib::add_zero`, so a run
 * prints 17 and 7.
 *
 * The rule is named by its module and its name, never by a number of the rule table; the unit the
 * rule's condition calls is named by the module identity the environment tables carry. Two modules
 * of one name must stay two rules and two guards: the run with the cache off, the cold run and the
 * warm run must print the same answer for every back end.
 *
 * Run with `node test/tools/module-cache-same-name-rules.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that
 * never built the tree has measured nothing and a check that answers nothing must not read as a
 * pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-same-name-rules: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_cache_same_name_rules')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-same-name-rules-'))
const FILES = ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']
for (const relative of FILES) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const EXPECTED = '17\n7\n'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** Every phase row a report holds: its name and its detail. */
function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The cache rows a run recorded for units whose module name is the one given. */
function cacheRowsOf(stderr, unit) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
            (row.detail === unit || row.detail.startsWith(`${unit} `))
    )
}

for (const backend of ['fvm', 'nvm', 'jit', 'prl']) {
    const dir = path.join(work, backend)
    fs.mkdirSync(dir, { recursive: true })
    for (const relative of FILES) {
        const target = path.join(dir, relative)
        fs.mkdirSync(path.dirname(target), { recursive: true })
        fs.copyFileSync(path.join(fixtureDir, relative), target)
    }
    const entry = path.join(dir, 'main.cml')
    const runHere = (extra) => {
        const r = spawnSync(camel, [...extra, entry, `std::${backend}`], {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 120000,
        })
        return {
            status: r.status,
            stdout: (r.stdout || '').replace(/\r\n/g, '\n'),
            stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
        }
    }
    const cache = path.join(dir, 'cmc')
    const off = runHere(['--no-cache'])
    const cold = runHere(['--cache-root-only', '--cache-dir', cache, '--time-phases'])
    const warm = runHere(['--cache-root-only', '--cache-dir', cache, '--time-phases', '-v'])
    const label = `${backend}`
    const libs = (stderr) => cacheRowsOf(stderr, 'lib')

    check(
        `${label}: the cache off prints both modules' answers: the int guard's rule fires, the string guard's does not`,
        off.status === 0 && off.stdout === EXPECTED,
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)}`
    )
    check(
        `${label}: the cold run prints the same answers and writes both lib containers`,
        cold.status === 0 &&
            cold.stdout === EXPECTED &&
            libs(cold.stderr).filter((row) => row.name === 'cache.miss').length === 2,
        `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)} lib rows ${JSON.stringify(libs(cold.stderr))}`
    )
    check(
        `${label}: the warm run prints the same answers and takes both lib units from the cache`,
        warm.status === 0 &&
            warm.stdout === cold.stdout &&
            libs(warm.stderr).length === 2 &&
            libs(warm.stderr).every((row) => row.name === 'cache.hit'),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)} lib rows ${JSON.stringify(libs(warm.stderr))}`
    )
    check(
        `${label}: the warm run refuses no cache entry and prints no cache key mismatch`,
        !warm.stderr.includes('cache entry cannot be loaded') &&
            phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
        `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-same-name-rules: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-same-name-rules: ok\n' : 'module-cache-same-name-rules: failed\n')
process.exit(failed === 0 ? 0 : 1)
