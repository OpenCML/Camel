// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A caller writes through the handle an imported function hands back, and the imported function
 * is `pure`: `pick(a, b)` returns `b`, and `poke` writes `state::set(pick::pick(a, b), 7)`.
 *
 * The function's body is what says its result is the second operand rather than a new handle.
 * A cache hit on `pick` leaves its declaration graph without a body while the caller is built, so
 * a hit that read that body-less graph as "result fresh" would let the write through `c` reach
 * nothing the caller can name and a dead-write pass could keep the call and drop the write:
 * cold and cache-off print `1 7`, a wrong hit prints `1 2`. The record now carries each declared
 * graph's result alias, allocation and atomic reach, the hit installs them before the body loads,
 * and all three are in the interface and arrangement fingerprints.
 *
 * The fixture is written in a scratch directory: `pick.cml` is the imported unit, `main.cml` the
 * entry. The case compares, for each of the four back ends, the cache-off run, a cold run into a
 * fresh cache directory, and a warm run from what the cold run wrote: the program's print. It then
 * compares the three modes by the `test::resources` reading (signatures, footprints, order edges)
 * and by the canonical `std::jgir` form: a hit has to read `pick` the way its source does.
 *
 * One more run takes the warm container, removes `result` from `pick`'s recorded effect (the field
 * is empty, as a writer that never recorded it would leave it), and runs warm again: a record that
 * does not name the fact is not a hit, so the unit is compiled from its source and the program
 * still prints `1 7`. A reading of "no fact" as "fresh", or a hit that guessed, would print `1 2`.
 *
 * The last but one section pins the same rule for the atomic reach: an `atomic` block in `main`
 * directly calling another unit's function whose body holds an `atomic` block is refused with
 * `AtomicNested`; a hit on that unit (primed by a program that calls the same function outside an
 * atomic block) has to refuse it the same way the cold compile does.
 *
 * The section before the atomic one writes through the reference a **native** function returns:
 * a unit function makes a box with `state::ref` (a native function whose result is a reference to
 * a box holding the value it was handed) and writes through it with `state::set`, while the unit
 * is read from its cache on the warm runs. `state::ref` is a native declaration: its call has no
 * Camel body and no record, so a reading of its result as fresh -- or as local to the callee --
 * would drop the write. Cold, warm and cache-off have to print the same value.
 *
 * Run with `node test/tools/module-cache-result-alias.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import {
    parseRecord,
    readContainer as readContainerOf,
    renderRecord,
    replaceRecord,
} from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-result-alias: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-result-alias-'))

const PICK = `import state

/// Returns the second handle it was handed.
export func pick(a: int&, b: int&) => int& pure {
    return b
}
`
const MAIN = `import state
import pick

/// Writes through the handle \`pick\` returned; its effects are not declared, they are inferred.
func poke(a: int&, b: int&) sync {
    let c = pick::pick(a, b)
    state::set(c, 7)
}

func main() {
    let a = state::ref(1)
    let b = state::ref(2)
    poke(a, b)
    println(state::get(a))
    println(state::get(b))
}
`
fs.writeFileSync(path.join(work, 'pick.cml'), PICK)
fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
const entry = path.join(work, 'main.cml')
const cacheDir = path.join(work, '__cache__')
const BACKENDS = ['nvm', 'fvm', 'jit', 'prl']
const want = '1\n7'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments, its streams trimmed to LF. */
function run(args) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 600000,
    })
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout, stderr, text: `${stdout}\n${stderr}` }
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

/** The cache rows a run recorded for the `pick` unit. */
function pickCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) => row.detail === 'pick' || row.detail.startsWith('pick ')
    )
}

/** The containers a run wrote under the cache root for one source file. */
function containersOf(dir, stem) {
    if (!fs.existsSync(dir)) return []
    return fs.readdirSync(dir).filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
}

/** The `RESOURCES` reading lines `test::resources` prints, in the order it printed them. */
function resourcesOf(text) {
    return (
        text
            .split('\n')
            .map((line) => line.trimEnd())
            .filter((line) => /RESOURCES (footprint|order|node )/.test(line))
            .join('\n') + '\n'
    )
}

// Cache off first, with no cache directory yet: an off run reads and writes no container.
const offPrints = {}
const offByBackendRows = {}
for (const backend of BACKENDS) {
    const r = run(['--no-cache', '--time-phases', entry, `std::${backend}`])
    offPrints[backend] = r.stdout
    offByBackendRows[backend] = r
    check(
        `off ${backend}: the program prints 1 then 7`,
        r.status === 0 && r.stdout === want,
        `exit ${r.status}, stdout ${JSON.stringify(r.stdout)}`
    )
}
check(
    'off: no container is written for the pick unit or the entry module',
    containersOf(cacheDir, 'pick').length === 0 && containersOf(cacheDir, 'main').length === 0,
    `cache dir entries ${JSON.stringify(fs.existsSync(cacheDir) ? fs.readdirSync(cacheDir) : [])}`
)

// Each back end: a cold run into an empty cache directory, then a warm run from what it wrote.
const coldPrints = {}
const warmPrints = {}
let pickContainer = null
for (const backend of BACKENDS) {
    fs.rmSync(cacheDir, { recursive: true, force: true })
    const cold = run(['--cache-dir', cacheDir, '--time-phases', entry, `std::${backend}`])
    coldPrints[backend] = cold.stdout
    const coldRows = pickCacheRows(cold.stderr)
    const coldFiles = containersOf(cacheDir, 'pick')
    check(
        `cold ${backend}: the program prints 1 then 7 and the pick unit is a miss written to the cache`,
        cold.status === 0 &&
            cold.stdout === want &&
            coldRows.some((row) => row.name === 'cache.miss') &&
            !coldRows.some((row) => row.name === 'cache.hit') &&
            coldFiles.length === 1,
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${JSON.stringify(coldRows)}, files ${JSON.stringify(coldFiles)}`
    )
    check(
        `cold ${backend}: no container is written for the entry module`,
        containersOf(cacheDir, 'main').length === 0,
        `cache dir entries ${JSON.stringify(fs.existsSync(cacheDir) ? fs.readdirSync(cacheDir) : [])}`
    )
    if (coldFiles.length === 1 && pickContainer === null) {
        pickContainer = fs.readFileSync(path.join(cacheDir, coldFiles[0]))
    }

    const warm = run(['--cache-dir', cacheDir, '--time-phases', '-v', entry, `std::${backend}`])
    warmPrints[backend] = warm.stdout
    const warmRows = pickCacheRows(warm.stderr)
    check(
        `warm ${backend}: the program prints 1 then 7 from the cache`,
        warm.status === 0 &&
            warm.stdout === want &&
            warmRows.some((row) => row.name === 'cache.hit') &&
            !warmRows.some((row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${JSON.stringify(warmRows)}`
    )
    check(
        `warm ${backend}: no cache entry of the program was refused and rebuilt from source`,
        !warm.stderr.includes('cache entry cannot be loaded') &&
            phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
        `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
    )
}
for (const backend of BACKENDS) {
    process.stdout.write(
        `module-cache-result-alias: ${backend} off=${JSON.stringify(offPrints[backend])} cold=${JSON.stringify(coldPrints[backend])} warm=${JSON.stringify(warmPrints[backend])}\n`
    )
}

// What the cold run recorded for `pick`: the facts a hit reads before the body loads.
{
    let record = null
    let container = null
    try {
        container = readContainerOf(pickContainer)
        record = parseRecord(container.record)
    } catch (error) {
        check('cold: the pick container\'s record can be read', false, String(error))
    }
    if (record !== null) {
        const effect = record.effects.length === 1 ? record.effects[0] : null
        check(
            'cold: the pick record names its one declared graph and marks it freely arranged',
            effect !== null && effect.localId === 0 && effect.freelyArranged,
            `effects ${JSON.stringify(record.effects.map((e) => ({ localId: e.localId, freelyArranged: e.freelyArranged })))}`
        )
        // The result is the second norm operand, not a fresh value: kind Same or View, operand 1.
        check(
            'cold: the pick record carries the body\'s result alias (the second norm operand)',
            effect !== null &&
                effect.result.length === 2 &&
                (effect.result[0] === 1 || effect.result[0] === 2) &&
                effect.result[1] === 1,
            `result bytes ${JSON.stringify(effect === null ? null : [...effect.result])}`
        )
        check(
            'cold: the pick record carries the body\'s allocation (none)',
            effect !== null && effect.allocates.length === 1 && effect.allocates[0] === 0,
            `allocates bytes ${JSON.stringify(effect === null ? null : [...effect.allocates])}`
        )
        check(
            'cold: the pick record says the body reaches no atomic region',
            effect !== null && effect.reachesAtomic === false,
            `reachesAtomic ${JSON.stringify(effect === null ? null : effect.reachesAtomic)}`
        )
        if (effect !== null) {
            const bodyText = container.body.toString('latin1')
            check(
                'cold: the pick body\'s interface row names the new facts',
                bodyText.includes('arrange=1 alias=') &&
                    / alias=[0-9a-f]+ allocates=[0-9a-f]+ atomic=[01]/.test(bodyText),
                'the fn row in the body interface carries alias=, allocates= and atomic='
            )
        }
    }
}

// The three modes, as the compiler reads them: the `test::resources` report and the canonical
// `std::jgir` document. Cold uses its own fresh cache directory for each run; warm primes one
// directory with a cold `std::nop` run and reads from it.
const resources = {}
const jgir = {}
const resourcesRuns = {}
{
    resources.off = resourcesOf(run(['--no-cache', entry, 'test::resources', 'std::nop']).text)
    jgir.off = run(['--no-cache', entry, 'std::jgir', 'canonical=true', 'std::nop']).stdout

    fs.rmSync(cacheDir, { recursive: true, force: true })
    resources.cold = resourcesOf(
        run(['--cache-dir', cacheDir, entry, 'test::resources', 'std::nop']).text
    )
    fs.rmSync(cacheDir, { recursive: true, force: true })
    jgir.cold = run(['--cache-dir', cacheDir, entry, 'std::jgir', 'canonical=true', 'std::nop']).stdout

    fs.rmSync(cacheDir, { recursive: true, force: true })
    run(['--cache-dir', cacheDir, entry, 'std::nop'])
    const warmResources = run([
        '--cache-dir',
        cacheDir,
        '--time-phases',
        entry,
        'test::resources',
        'std::nop',
    ])
    resources.warm = resourcesOf(warmResources.text)
    resourcesRuns.warm = warmResources
    jgir.warm = run(['--cache-dir', cacheDir, entry, 'std::jgir', 'canonical=true', 'std::nop']).stdout
}
check(
    'resources: the cache-off, cold and warm readings are the same text',
    resources.off === resources.cold && resources.cold === resources.warm && resources.cold !== '',
    `off ${resources.off.length} chars, cold ${resources.cold.length}, warm ${resources.warm.length}`
)
check(
    'resources: the reading shows poke writing through the handle pick returned',
    resources.cold.includes('FUNC poke: write handle state::Ref'),
    `cold resources tail ${JSON.stringify(resources.cold.split('\n').slice(-4))}`
)
check(
    'resources: the warm reading comes from a hit on pick',
    pickCacheRows(resourcesRuns.warm.stderr).some((row) => row.name === 'cache.hit'),
    `pick rows ${JSON.stringify(pickCacheRows(resourcesRuns.warm.stderr))}`
)
check(
    'jgir: the cache-off, cold and warm canonical documents are the same text',
    jgir.off === jgir.cold && jgir.cold === jgir.warm && jgir.cold.length > 100,
    `off ${jgir.off.length} chars, cold ${jgir.cold.length}, warm ${jgir.warm.length}`
)

// No answer is not fresh: take the warm container, remove `result` from pick's recorded effect,
// and run warm again. A record that does not name the fact is a bad record and not a hit, so the
// unit is compiled from its source; the write through the call result is kept and the program
// still prints 1 7.
if (pickContainer !== null) {
    const files = containersOf(cacheDir, 'pick')
    const target = files.length === 1 ? path.join(cacheDir, files[0]) : null
    let patched = false
    let patchDetail = ''
    if (target !== null) {
        try {
            const original = fs.readFileSync(target)
            const container = readContainerOf(original)
            const record = parseRecord(container.record)
            patchDetail = 'the record does not render back to its own bytes'
            if (renderRecord(record).equals(container.record)) {
                const effects = record.effects.map((effect) => ({
                    ...effect,
                    result: Buffer.alloc(0),
                }))
                fs.writeFileSync(target, replaceRecord(original, { ...record, effects }))
                patched = true
                patchDetail = 'record patched'
            }
        } catch (error) {
            patchDetail = String(error)
        }
    } else {
        patchDetail = `expected one pick container, found ${JSON.stringify(files)}`
    }
    check(
        'no answer: the warm pick container loses the recorded result and stays readable',
        patched,
        patchDetail
    )
    if (patched) {
        const stripped = run(['--cache-dir', cacheDir, '--time-phases', '-v', entry, 'std::nvm'])
        const rows = pickCacheRows(stripped.stderr)
        check(
            'no answer: a record that does not name where the result comes from is a bad record and not a hit',
            stripped.status === 0 &&
                !rows.some((row) => row.name === 'cache.hit') &&
                rows.some(
                    (row) =>
                        row.detail.includes("does not say where graph 0's result comes from") &&
                        row.name === 'cache.badrecord'
                ),
            `exit ${stripped.status}, rows ${JSON.stringify(rows)}, stderr tail ${JSON.stringify(stripped.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
        )
        check(
            'no answer: the unit rebuilt from its source still prints 1 then 7',
            stripped.status === 0 && stripped.stdout === want,
            `exit ${stripped.status}, stdout ${JSON.stringify(stripped.stdout)}`
        )
    }
}

// A write through the reference a native function returns. `state::ref` is a native function (a
// body-less declaration): it makes a box from the value it is handed and answers a reference to
// it. A unit function makes a box that way and writes through the reference with `state::set`;
// the unit is read from its cache on the warm runs, so the write must be kept both when the unit
// is built from source and when its declaration graph is the hit's placeholder.
{
    const nativeDir = path.join(work, 'native_ref')
    fs.mkdirSync(nativeDir)
    const NATIVE_LIB = `import state

/// Makes a box with the native \`state::ref\` and writes through the reference it answers.
export func fill() => int sync {
    let c = state::ref(0)
    state::set(c, 7)
    return state::get(c)
}
`
    const NATIVE_MAIN = `import state
import { fill } from hold

func main() sync {
    let c = state::ref(1)
    state::set(c, 2)
    println(fill())
    println(state::get(c))
}
`
    const nativeEntry = path.join(nativeDir, 'holdmain.cml')
    fs.writeFileSync(path.join(nativeDir, 'hold.cml'), NATIVE_LIB)
    fs.writeFileSync(nativeEntry, NATIVE_MAIN)
    const nativeCache = path.join(nativeDir, '__cache__')
    const wantNative = '7\n2'
    const holdRows = (stderr) =>
        phaseRows(stderr).filter(
            (row) => row.detail === 'hold' || row.detail.startsWith('hold ')
        )
    for (const backend of BACKENDS) {
        const off = run(['--no-cache', nativeEntry, `std::${backend}`])
        check(
            `native ref off ${backend}: the write through the reference state::ref answered is kept`,
            off.status === 0 && off.stdout === wantNative,
            `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
        )
        fs.rmSync(nativeCache, { recursive: true, force: true })
        const cold = run(['--cache-dir', nativeCache, nativeEntry, `std::${backend}`])
        check(
            `native ref cold ${backend}: the write is kept when the unit is built from source`,
            cold.status === 0 && cold.stdout === wantNative,
            `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
        )
        const warm = run(['--cache-dir', nativeCache, '--time-phases', nativeEntry, `std::${backend}`])
        check(
            `native ref warm ${backend}: the write is kept on a hit and the hit is taken`,
            warm.status === 0 &&
                warm.stdout === wantNative &&
                holdRows(warm.stderr).some((row) => row.name === 'cache.hit') &&
                !holdRows(warm.stderr).some((row) => row.name === 'cache.miss'),
            `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${JSON.stringify(holdRows(warm.stderr))}`
        )
    }
    // `fill` returns an `int`: a value without identity, so its result alias is `Fresh` wherever its
    // body is read from. The reading of a body compiled from source (cold) and of the same unit read
    // back from its record (warm) have to be the same text -- the alias is settled where the facts
    // are produced, not only when the record is written.
    fs.rmSync(nativeCache, { recursive: true, force: true })
    const resourcesCold = resourcesOf(
        run(['--cache-dir', nativeCache, nativeEntry, 'test::resources', 'std::nop']).text
    )
    const resourcesWarmRun = run([
        '--cache-dir',
        nativeCache,
        '--time-phases',
        nativeEntry,
        'test::resources',
        'std::nop',
    ])
    const resourcesWarm = resourcesOf(resourcesWarmRun.text)
    check(
        'native ref resources: the cold and warm readings of a scalar-returning body are the same text',
        resourcesCold !== '' &&
            resourcesCold === resourcesWarm &&
            holdRows(resourcesWarmRun.stderr).some((row) => row.name === 'cache.hit'),
        `cold ${resourcesCold.length} chars, warm ${resourcesWarm.length} chars, rows ${JSON.stringify(holdRows(resourcesWarmRun.stderr))}, cold tail ${JSON.stringify(resourcesCold.split('\n').slice(-4))}, warm tail ${JSON.stringify(resourcesWarm.split('\n').slice(-4))}`
    )
}

// The atomic reach fact: an `atomic` block that directly calls a function whose body holds one is
// refused at compile time. The callee is in another unit; a hit on that unit leaves the callee's
// body unbuilt, and the record's fact has to refuse the nested call where the cold compile does.
{
    const atomicDir = path.join(work, 'nested_atomic')
    fs.mkdirSync(atomicDir)
    const ATOMIC_LIB = `import state

export func withdraw(account: int&) => void sync {
    each for round in [0] do atomic {
        state::set(account, state::get(account) + 1)
    }
}
`
    const ATOMIC_MAIN = `import state
import lib

func main() sync {
    let account = state::ref(0)
    each for round in [0] do atomic {
        lib::withdraw(account)
    }
    println(state::get(account))
}
`
    const ATOMIC_PRIME_MAIN = `import state
import lib

func main() sync {
    let account = state::ref(0)
    each for round in [0] do lib::withdraw(account)
    println(state::get(account))
}
`
    const nestedEntry = path.join(atomicDir, 'nested.cml')
    const primeEntry = path.join(atomicDir, 'prime.cml')
    fs.writeFileSync(path.join(atomicDir, 'lib.cml'), ATOMIC_LIB)
    fs.writeFileSync(nestedEntry, ATOMIC_MAIN)
    fs.writeFileSync(primeEntry, ATOMIC_PRIME_MAIN)
    const atomicCache = path.join(atomicDir, '__cache__')
    const nestedRefused = (r) =>
        r.status !== 0 &&
        (r.text.includes('AtomicNested') ||
            r.text.includes("An 'atomic' block cannot be written inside another"))
    const libRows = (stderr) =>
        phaseRows(stderr).filter(
            (row) => row.detail === 'lib' || row.detail.startsWith('lib ')
        )

    const nestedOff = run(['--no-cache', nestedEntry, 'std::nvm'])
    check(
        'atomic reach off: the nested direct call of another unit\'s atomic function is refused',
        nestedRefused(nestedOff),
        `exit ${nestedOff.status}, text ${JSON.stringify(nestedOff.text.slice(-300))}`
    )

    fs.rmSync(atomicCache, { recursive: true, force: true })
    const nestedCold = run(['--cache-dir', atomicCache, nestedEntry, 'std::nvm'])
    check(
        'atomic reach cold: the nested call is refused when the callee is built from source',
        nestedRefused(nestedCold),
        `exit ${nestedCold.status}, text ${JSON.stringify(nestedCold.text.slice(-300))}`
    )

    fs.rmSync(atomicCache, { recursive: true, force: true })
    const prime = run(['--cache-dir', atomicCache, '--time-phases', primeEntry, 'std::nvm'])
    check(
        'atomic reach warm: the priming program runs and writes the callee\'s unit to the cache',
        prime.status === 0 && prime.stdout === '1' && containersOf(atomicCache, 'lib').length === 1,
        `exit ${prime.status}, stdout ${JSON.stringify(prime.stdout)}, files ${JSON.stringify(containersOf(atomicCache, 'lib'))}`
    )
    const nestedWarm = run([
        '--cache-dir',
        atomicCache,
        '--time-phases',
        '-v',
        nestedEntry,
        'std::nvm',
    ])
    check(
        'atomic reach warm: the nested call is refused on a hit, as the cold compile refuses it',
        nestedRefused(nestedWarm) &&
            libRows(nestedWarm.stderr).some((row) => row.name === 'cache.hit'),
        `exit ${nestedWarm.status}, rows ${JSON.stringify(libRows(nestedWarm.stderr))}, text ${JSON.stringify(nestedWarm.text.slice(-300))}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-result-alias: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-result-alias: ok\n' : 'module-cache-result-alias: failed\n')
process.exit(failed === 0 ? 0 : 1)
