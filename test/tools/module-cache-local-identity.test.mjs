// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A callable `with` argument that names a local function declares its own identity: the module,
 * the written name and the place the call writes it (`module::name#<origin>`). Two function bodies
 * of one module each declare a local `bump` group with the same signatures and different bodies,
 * and pass it to `tree_map`; the two calls must get their own instance of `tree_map` and print
 * their own results -- cold, on a warm reload, after the source's first lines moved, and with the
 * cache off. The module cache records the instance keys, so the identity text is in the record:
 * the local `bump` of `first` and the local `bump` of `second` keep two keys, and a run that
 * reloads the record still prints `first`'s results and `second`'s results.
 *
 * The entry program's own two bodies do the same against the library's `tree_map`: the entry
 * module's record is never written, so its local functions keep no recorded key, and the results
 * stay right when its first lines move.
 *
 * Run with `node test/tools/module-cache-local-identity.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that
 * never built the tree has measured nothing and a check that answers nothing must not read as a
 * pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseRecord, readContainer } from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-local-identity: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [name, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, name.endsWith('.cml') ? name : `${name}.cml`), text)
    }
}

/** One run under the scratch cache, its streams trimmed to LF lines. */
function run(dir, cache, extraArgs, entry = 'main.cml') {
    const r = spawnSync(
        camel,
        ['--cache-root-only', '--cache-dir', cache, ...extraArgs, path.join(dir, entry), 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

/** The one container the cache holds for the unit of source `stem`, or null. */
function containerOf(cache, stem) {
    const names = fs.existsSync(cache)
        ? fs.readdirSync(cache).filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
        : []
    return names.length === 1 ? fs.readFileSync(path.join(cache, names[0])) : null
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"((?:[^"\\]|\\.)*)","detail":"((?:[^"\\]|\\.)*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

function cacheNames(stderr, unit) {
    return rowsOf(stderr, unit)
        .filter((row) => row.name === 'cache.hit' || row.name === 'cache.miss')
        .map((row) => row.name)
}

// Two bodies of one module, each declaring a local `bump` group of the same `string`/`bool`
// signatures with different bodies, each passing its group to `tree_map`. `first` adds 0, `second`
// adds 100 lengths and 2 for a true; if the two groups keyed one instance, `second` would print
// `first`'s results.
const LIB = `import { tree_map } from tree

export func first() => (int, int) {
    func bump(x: string) => int { return len(x) }
    func bump(x: bool) => int { return if x then 1 else 0 }
    return tree_map<bump>(("ab", true))
}

export func second() => (int, int) {
    func bump(x: string) => int { return len(x) + 100 }
    func bump(x: bool) => int { return if x then 2 else 0 }
    return tree_map<bump>(("abc", false))
}
`

const MAIN = `import lib

func main() sync {
    println(lib::first())
    println(lib::second())
}
`

// The entry program's two bodies carry the same pair of local groups against the library's
// `tree_map`. No module of this program is cached except the ones it imports.
const ENTRY = `import { tree_map } from tree

func first() => (int, int) {
    func bump(x: string) => int { return len(x) }
    func bump(x: bool) => int { return if x then 1 else 0 }
    return tree_map<bump>(("ab", true))
}

func second() => (int, int) {
    func bump(x: string) => int { return len(x) + 100 }
    func bump(x: bool) => int { return if x then 2 else 0 }
    return tree_map<bump>(("abc", false))
}

func main() sync {
    println(first())
    println(second())
}
`

const want = ['(2, 1)', '(103, 0)'].join('\n')

// A modification of the file's first lines that also moves the local groups: a new declaration
// before them adds origins, so a recomputed identity text would be a different number.
const MOVED = `// the first lines of this file moved before a second compile
func moved(x: int) => int { return x }

`

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-local-identity-'))
const libDir = path.join(work, 'lib')
const libCache = path.join(work, 'cache-lib')
writeFiles(libDir, { lib: LIB, main: MAIN })

// ---- The module with the two local groups, cached, reloaded and recompiled.
const cold = run(libDir, libCache, ['--time-phases'])
check(
    'cold: the two same-named local groups each print their own results',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr tail ${JSON.stringify(
        cold.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)
check(
    'cold: the module is named a miss and its container is written',
    cacheNames(cold.stderr, 'lib').includes('cache.miss') &&
        containerOf(libCache, 'lib') !== null,
    `rows ${JSON.stringify(cacheNames(cold.stderr, 'lib'))}, containers ${JSON.stringify(
        fs.existsSync(libCache) ? fs.readdirSync(libCache) : []
    )}`
)

// The identity text of the two local `bump` groups is in the record: the record's instance keys
// keep the two apart, and the text names the declaration each group is written in and which of
// that declaration's same-named groups it is (`lib::bump#first.3`, `lib::bump#second.3`), not a
// source position, so it is the same text in every process and compile.
const coldRecord = parseRecord(readContainer(containerOf(libCache, 'lib')).record)
const bumpKeys = coldRecord.genericInstances.filter((key) => key.includes('::bump#'))
check(
    'cold record: the two `bump` identities are recorded as two distinct instance keys',
    bumpKeys.length === 2 && bumpKeys[0] !== bumpKeys[1],
    `instance keys ${JSON.stringify(coldRecord.genericInstances)}`
)

// A second process reads the record the first wrote: the two calls must still print their own
// results.
const warm = run(libDir, libCache, ['--time-phases', '-v'])
check(
    'warm reload: the two same-named local groups each print their own results',
    warm.status === 0 && warm.stdout === want,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm reload: the module is taken from the cache and no entry is refused',
    cacheNames(warm.stderr, 'lib').includes('cache.hit') &&
        !warm.stderr.includes('cache entry cannot be loaded') &&
        !phaseRows(warm.stderr).some((row) => row.name === 'cache.keymismatch'),
    `rows ${JSON.stringify(cacheNames(warm.stderr, 'lib'))}, stderr tail ${JSON.stringify(
        warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)

// Move the first lines of the module: the source digest changes and the record is refused, so
// the two groups are compiled again, with their declarations at new source offsets. A text that
// named a source position would give two new keys here; the stable place keeps the same two.
writeFiles(libDir, { lib: LIB.replace('import { tree_map } from tree\n', `import { tree_map } from tree\n\n${MOVED}`) })
const movedLib = run(libDir, libCache, ['--time-phases', '-v'])
check(
    'module first lines moved: the two same-named local groups each print their own results',
    movedLib.status === 0 && movedLib.stdout === want,
    `exit ${movedLib.status}, stdout ${JSON.stringify(movedLib.stdout)}, stderr tail ${JSON.stringify(
        movedLib.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)
check(
    'module first lines moved: the module is not a stale hit',
    cacheNames(movedLib.stderr, 'lib').length > 0 &&
        cacheNames(movedLib.stderr, 'lib').every((name) => name === 'cache.miss'),
    `rows ${JSON.stringify(cacheNames(movedLib.stderr, 'lib'))}`
)
const movedRecord = parseRecord(readContainer(containerOf(libCache, 'lib')).record)
const movedBumpKeys = movedRecord.genericInstances.filter((key) => key.includes('::bump#'))
check(
    'moved record: the two `bump` identities keep the two keys they had before the move',
    movedBumpKeys.length === 2 &&
        movedBumpKeys.every((key) => bumpKeys.includes(key)),
    `before ${JSON.stringify(bumpKeys)}, after ${JSON.stringify(movedBumpKeys)}`
)

// The entry's first lines move while the module is unchanged: the module reloads from its record.
writeFiles(libDir, { main: MAIN.replace('import lib\n', `import lib\n\n${MOVED}`) })
const movedMain = run(libDir, libCache, ['--time-phases', '-v'])
check(
    'entry first lines moved: the two same-named local groups each print their own results',
    movedMain.status === 0 && movedMain.stdout === want,
    `exit ${movedMain.status}, stdout ${JSON.stringify(movedMain.stdout)}`
)
check(
    'entry first lines moved: the unchanged module reloads from the cache',
    cacheNames(movedMain.stderr, 'lib').includes('cache.hit'),
    `rows ${JSON.stringify(cacheNames(movedMain.stderr, 'lib'))}`
)

const off = run(libDir, libCache, ['--no-cache'])
check(
    'cache off: the two same-named local groups each print their own results',
    off.status === 0 && off.stdout === want,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

// ---- The entry program's own two bodies, against the library's `tree_map`.
const entryDir = path.join(work, 'entry')
const entryCache = path.join(work, 'cache-entry')
writeFiles(entryDir, { main: ENTRY })
const entryCold = run(entryDir, entryCache, ['--time-phases'])
check(
    'entry cold: the two same-named local groups each print their own results',
    entryCold.status === 0 && entryCold.stdout === want,
    `exit ${entryCold.status}, stdout ${JSON.stringify(entryCold.stdout)}, stderr tail ${JSON.stringify(
        entryCold.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)
const entryWarm = run(entryDir, entryCache, ['--time-phases', '-v'])
check(
    'entry warm: the two same-named local groups each print their own results',
    entryWarm.status === 0 && entryWarm.stdout === want,
    `exit ${entryWarm.status}, stdout ${JSON.stringify(entryWarm.stdout)}`
)
writeFiles(entryDir, {
    main: ENTRY.replace('func first() =>', `${MOVED}func first() =>`).replace(
        '    return tree_map<bump>(("ab", true))',
        '    let pad = 1\n    return tree_map<bump>(("ab", true)) + (pad - 1, 0)'
    ),
})
const entryMoved = run(entryDir, entryCache, ['--time-phases', '-v'])
check(
    'entry first lines moved: the two same-named local groups each print their own results',
    entryMoved.status === 0 && entryMoved.stdout === want,
    `exit ${entryMoved.status}, stdout ${JSON.stringify(entryMoved.stdout)}, stderr tail ${JSON.stringify(
        entryMoved.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-local-identity: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-local-identity: ok\n' : 'module-cache-local-identity: failed\n')
process.exit(failed === 0 ? 0 : 1)
