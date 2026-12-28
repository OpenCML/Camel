// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two directories hold a module named `lib`, each declaring a tag named `t` with its own
 * parameters: one parameter in `a`, two in `b`. Each `one` unit writes `#lib::t` through the
 * `lib` beside it with the arguments that module's tag declares, and `camel inspect --tags`
 * lists each module's own declaration of `t` under `tags of lib:` -- two declarations, both
 * named `lib::t`, one with one parameter and one with two.
 *
 * A tag declared by a module is filed in the registry under the module's identity and the tag's
 * name alone (`tags.cpp#machineKey`), so the two modules' tags are two ids and two declarations;
 * the display name stays `lib::t`. A qualified tag use is resolved through the import that names
 * the module (`resolveTagUse`), never by the display name.
 *
 * The fixture sits under `test/cases/compile/tag_same_name_module/` and is copied to a scratch
 * directory: cold, warm and cache-off runs print the same two lines and the same tag listing,
 * the warm run takes both `lib` units from the cache, and no cache entry is refused and
 * recompiled from source (a cache entry refused and recompiled from source also prints the right
 * lines, and that is not the cache working).
 *
 * Run with `node test/tools/tag-same-name-module.test.mjs`. It needs an install (this tree's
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
        `tag-same-name-module: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'tag_same_name_module')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'tag-same-name-module-'))
for (const relative of ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const entry = path.join(work, 'main.cml')
const runCacheDir = path.join(work, '__cache__')
const inspectCacheDir = path.join(work, '__inspect_cache__')
// Each `one` unit answers with the `mark` of the `lib` beside it: 100 in `a`, 200 in `b`.
const want = ['100', '200'].join('\n')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One invocation of camel: its words, and its streams trimmed to LF. */
function run(args) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

/** The program run: `std::nvm` executes the entry the way the fixture describes. */
function runProgram(extra) {
    return run([...extra, entry, 'std::nvm'])
}

/** `camel inspect --tags`: the tag declarations and declaration facts the program holds. */
function runInspect(extra) {
    return run(['inspect', ...extra, '--tags', entry])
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

/** The `tags of lib:` section lines of an `inspect --tags` listing: the declarations of `lib`. */
function libTagDeclarations(stdout) {
    const decls = []
    let inLib = false
    for (const line of stdout.split('\n')) {
        if (line.startsWith('tags of ')) {
            inLib = line === 'tags of lib:'
            continue
        }
        if (inLib && line.includes('lib::t on func')) {
            decls.push(line)
        }
    }
    return decls
}

// `--cache-root-only` keeps every container under the scratch cache, so nothing lands beside the
// fixture and the cache directory is the whole cache the run can read.
const coldInspect = runInspect(['--cache-root-only', '--cache-dir', inspectCacheDir, '--time-phases', '-v'])
check(
    'inspect cold: each `lib` module declares its own tag `t`, both named `lib::t`',
    coldInspect.status === 0 &&
        libTagDeclarations(coldInspect.stdout).length === 2 &&
        libTagDeclarations(coldInspect.stdout).includes('  lib::t on func<x: int>') &&
        libTagDeclarations(coldInspect.stdout).includes('  lib::t on func<x: int, y: int>'),
    `exit ${coldInspect.status}, decls ${JSON.stringify(libTagDeclarations(coldInspect.stdout))}`
)

const cold = runProgram(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases'])
check(
    'cold: the program answers with the `mark` of each `lib` beside it',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = runProgram(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
check(
    'warm: the program answers with the `mark` of each `lib` beside it from the cache',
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

const warmInspect = runInspect(['--cache-root-only', '--cache-dir', runCacheDir, '--time-phases', '-v'])
const warmInspectLib = libCacheRows(warmInspect.stderr)
check(
    'warm inspect: the tag listing names each `lib` module\'s own tag as the cold listing does',
    warmInspect.status === 0 &&
        warmInspect.stdout === coldInspect.stdout &&
        libTagDeclarations(warmInspect.stdout).includes('  lib::t on func<x: int>') &&
        libTagDeclarations(warmInspect.stdout).includes('  lib::t on func<x: int, y: int>'),
    `exit ${warmInspect.status}, decls ${JSON.stringify(libTagDeclarations(warmInspect.stdout))}`
)
check(
    'warm inspect: both `lib` units are taken from the cache and neither misses',
    warmInspectLib.length === 2 && warmInspectLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmInspectLib)}`
)
check(
    'warm inspect: no cache entry was refused and recompiled from source',
    !warmInspect.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warmInspect.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warmInspect.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)

const off = runProgram(['--no-cache'])
check(
    'cache off: the program answers with the `mark` of each `lib` beside it',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)
const offInspect = runInspect(['--no-cache'])
check(
    'cache off inspect: the tag listing names each `lib` module\'s own tag as the cold listing does',
    offInspect.status === 0 && offInspect.stdout === coldInspect.stdout,
    `exit ${offInspect.status}, decls ${JSON.stringify(libTagDeclarations(offInspect.stdout))}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`tag-same-name-module: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'tag-same-name-module: ok\n' : 'tag-same-name-module: failed\n')
process.exit(failed === 0 ? 0 : 1)
