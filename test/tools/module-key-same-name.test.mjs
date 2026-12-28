// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two directories hold a module named `lib`, each declaring the type `P`, the operator `+` of `P`
 * and a pass named `edit` with different answers. Each `one` unit imports the `lib` beside it and
 * answers with that module's own declarations: the type `P` its maker makes, the operator `+` of
 * `P`, and the pass `edit` it applies to a function. A key a module gives one of its own names
 * (the operator a body-less declaration names, a pass's call, a module variable's resource) is the
 * module's identity and the name (`name_table.cpp#moduleQualifiedKey`), so the two modules' keys
 * cannot meet, cold or warm.
 *
 * The fixture sits under `test/cases/compile/module_key_same_name/` and is copied to a scratch
 * directory: a cold run on a fresh cache, a warm run on the same cache and a run with the cache
 * off print the same two lines, the warm run takes both `lib` units from the cache, and no cache
 * entry is refused and recompiled from source (a cache entry refused and recompiled from source
 * also prints the right lines, and that is not the cache working). The two `one` units hold the
 * applied pass's function value, whose open function type a cache entry cannot describe, so they
 * have no entry and compile from source each run; the lines they print are the same either way.
 *
 * Run with `node test/tools/module-key-same-name.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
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
        `module-key-same-name: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_key_same_name')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-key-same-name-'))
for (const relative of ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const cacheDir = path.join(work, '__cache__')
// The first module's operator adds 10 and its pass answers 100; the second's add 20 and answer
// 200. `mk(1) + mk(1)` is `{ n: 12 }` and `{ n: 22 }`, and the applied pass answers 100 and 200.
const want = ['12100', '22200'].join('\n')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments, its streams trimmed to LF lines. */
function run(extra) {
    const r = spawnSync(camel, [...extra, path.join(work, 'main.cml'), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
    const stdouts = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout: stdouts, stderr }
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

/** The cache rows a run recorded for the modules named `lib`: both units share the detail text. */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

// `--cache-root-only` keeps every container under the scratch cache, so nothing lands beside the
// fixture and the cache directory is the whole cache the run can read.
const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
check(
    'cold: the program answers with each `lib` module\'s own declarations',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
check(
    'warm: the program answers with each `lib` module\'s own declarations from the cache',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: both `lib` units are taken from the cache and neither misses',
    warmLib.length === 2 && warmLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmLib)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)

const off = run(['--no-cache'])
check(
    'cache off: the program answers with each `lib` module\'s own declarations',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-key-same-name: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-key-same-name: ok\n' : 'module-key-same-name: failed\n')
process.exit(failed === 0 ? 0 : 1)
