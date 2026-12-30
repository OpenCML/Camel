// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A callable `with` argument that names a local function declares its own identity: the module
 * and the group's name (`module::name`) and the declaration's own place
 * (`#<chain>.<ordinal>`: the chain of named functions the declaration is written in, each with
 * which same-named function of its enclosing declaration it is, then which same-named local group
 * of the innermost body it is). The checker fixes the text when the body declares the group, from
 * the declaration's scope chain, and writes it on the argument's record where a call names it; the
 * builder reads the record. Two function bodies of one module each declare a local `bump` group
 * with the same signatures and different bodies, and pass it to `tree_map`; the two calls must get
 * their own instance of `tree_map` and print their own results -- cold, on a warm reload, after
 * the source's first lines moved, and with the cache off.
 *
 * One declaration is one identity, however it is written at a call: the same local group passed
 * twice in one body names one declaration, so both calls key one instance -- the second call is a
 * cache hit and checks no instance (the `typecheck.instance.checked` counter of a two-call program
 * equals that of a one-call program, while `cache_hit` grows). A text that counted where the name
 * was written would give the second call its own identity and check its own instance.
 *
 * The identity text is part of the instance key; a rest call's expansion is inline in the calling
 * body's graph, so the module's record holds the expanded graphs and none of the text (the
 * container below carries no `bump#` byte, and the record never needs the text again: a reload
 * reads the expanded graph). The results still have to hold on every load, which is what the runs
 * check; a record that carried the text would be the thing to look at if the container check ever
 * fails.
 *
 * The entry program's own two bodies do the same against the library's `tree_map`: the entry
 * module's record is never written, and the results stay right when its first lines move.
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
import { readContainer } from './unit-cache-record.mjs'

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

/** One `typecheck.instance.*` counter of a run: the process's total. */
function instanceCounter(stderr, name) {
    const found = new RegExp(`"typecheck\\.instance\\.${name}":(\\d+)`).exec(stderr)
    return found === null ? 0 : Number(found[1])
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

// The rest expansion (`tree_map<bump>`) is inline in the calling body's graph: the instance key,
// and the local group's identity in it, is a key of the compile's instance table, and the record
// holds the expanded graph with none of the text. A record that started carrying the text would
// make these loads depend on a key it no longer recomputes; this check names the record's side of
// that boundary.
const coldContainer = containerOf(libCache, 'lib')
check(
    'cold record: the module record holds no local identity text (the rest expansion is inline)',
    coldContainer !== null && coldContainer.length > 0 && !coldContainer.includes(Buffer.from('bump#')),
    coldContainer === null
        ? 'no lib container'
        : `${coldContainer.length} bytes, bump# ${coldContainer.includes(Buffer.from('bump#'))}`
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
// named a source position would give two new keys here; the stable place does not.
writeFiles(libDir, { lib: LIB.replace('import { tree_map } from tree\n', `import { tree_map } from tree\n\n${MOVED}`) })
const movedLib = run(libDir, libCache, ['--time-phases', '-v'])
check(
    'module first lines moved: the two same-named local groups each print their own results',
    movedLib.status === 0 && movedLib.stdout === want,
    `exit ${movedLib.status}, stdout ${JSON.stringify(movedLib.stdout)}, stderr tail ${JSON.stringify(
        movedLib.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)
const movedLibRows = rowsOf(movedLib.stderr, 'lib')
const refused = new Set(['cache.keymismatch', 'cache.miss', 'cache.badversion', 'cache.badmagic', 'cache.unreadable'])
check(
    'module first lines moved: the module is not a stale hit',
    movedLibRows.length > 0 &&
        movedLibRows.every((row) => row.name !== 'cache.hit') &&
        movedLibRows.some((row) => refused.has(row.name)),
    `rows ${JSON.stringify(movedLibRows)}`
)

// The entry's first lines move while the module is unchanged: the module reloads from its record.
writeFiles(libDir, { main: MAIN.replace('import lib\n', `import lib\n\n${MOVED}`) })
const movedMain = run(libDir, libCache, ['--time-phases', '-v'])
check(
    'program main first lines moved: the two same-named local groups each print their own results',
    movedMain.status === 0 && movedMain.stdout === want,
    `exit ${movedMain.status}, stdout ${JSON.stringify(movedMain.stdout)}`
)
check(
    'program main first lines moved: the unchanged module reloads from the cache',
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
writeFiles(entryDir, { main: ENTRY.replace('func first() =>', `${MOVED}func first() =>`) })
const entryMoved = run(entryDir, entryCache, ['--time-phases', '-v'])
check(
    'entry first lines moved: the two same-named local groups each print their own results',
    entryMoved.status === 0 && entryMoved.stdout === want,
    `exit ${entryMoved.status}, stdout ${JSON.stringify(entryMoved.stdout)}, stderr tail ${JSON.stringify(
        entryMoved.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)

// ---- One local group passed twice in one body: one declaration, one instance.
// The two programs differ only in the second `tree_map<bump>` call of `main`, which passes the
// same local group with the same argument types as the first. One declaration is one identity, so
// the second call names the first call's instance: it checks no instance and the instance counters
// of the two-call program equal the one-call program's `checked` count while `cache_hit` grows.
const ONE = `import { tree_map } from tree

func main() sync {
    func bump(x: string) => int { return len(x) }
    func bump(x: bool) => int { return if x then 1 else 0 }
    println(tree_map<bump>(("ab", true)))
}
`

const TWO = `import { tree_map } from tree

func main() sync {
    func bump(x: string) => int { return len(x) }
    func bump(x: bool) => int { return if x then 1 else 0 }
    let a = tree_map<bump>(("ab", true))
    let b = tree_map<bump>(("cd", false))
    println(a)
    println(b)
}
`

const oneDir = path.join(work, 'one')
const oneCache = path.join(work, 'cache-one')
writeFiles(oneDir, { main: ONE })
const oneRun = run(oneDir, oneCache, ['--time-phases'])
check(
    'one call: the local group prints its results',
    oneRun.status === 0 && oneRun.stdout === '(2, 1)',
    `exit ${oneRun.status}, stdout ${JSON.stringify(oneRun.stdout)}, stderr tail ${JSON.stringify(
        oneRun.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)

const twoDir = path.join(work, 'two')
const twoCache = path.join(work, 'cache-two')
writeFiles(twoDir, { main: TWO })
const twoRun = run(twoDir, twoCache, ['--time-phases'])
check(
    'two calls: the same local group prints both results',
    twoRun.status === 0 && twoRun.stdout === ['(2, 1)', '(2, 0)'].join('\n'),
    `exit ${twoRun.status}, stdout ${JSON.stringify(twoRun.stdout)}, stderr tail ${JSON.stringify(
        twoRun.stderr.split('\n').filter((line) => line.trim() !== '').slice(-3)
    )}`
)

const oneChecked = instanceCounter(oneRun.stderr, 'checked')
const twoChecked = instanceCounter(twoRun.stderr, 'checked')
const oneHits = instanceCounter(oneRun.stderr, 'cache_hit')
const twoHits = instanceCounter(twoRun.stderr, 'cache_hit')
check(
    'two calls: the same local group keys one instance (the second call checks none and hits the instance)',
    oneChecked > 0 && twoChecked === oneChecked && twoHits > oneHits,
    `checked one ${oneChecked} two ${twoChecked}; cache_hit one ${oneHits} two ${twoHits}`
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
