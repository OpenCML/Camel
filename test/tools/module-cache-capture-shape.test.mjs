// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A capturing function graph has one shape in a cache body: its captures are its capture ports.
 * The unit a program writes does not depend on whether that program only imports the module, calls
 * the capturing function directly, or makes a function value of it.
 *
 * The case shares one module whose function captures a top-level value of the module. Three
 * programs compile it cold into separate cache roots: one only imports the module, one makes a
 * function value of the capturing function, and one calls it directly through another module's
 * generic instance. The three written containers of the unit are compared byte for byte. Each
 * writer's container is then read by a program of the other kind: the import-only writer's
 * container by the direct call and by the value use, the value-using writer's container by the
 * direct call, and the direct-call writer's container by the value use. A function value of a
 * function without captures keeps its unit cached. A function value of a top-level function is a
 * by-name constant: a function naming itself, a pair of functions naming each other, and a
 * function naming a top-level function of another unit keep their units written and read. Each
 * pair shares one cache root (`--cache-root-only --cache-dir`): the answer of the cache off, the
 * cold run and the warm run are compared byte for byte, and the hit is asserted where the
 * container is read.
 *
 * Run with `node test/tools/module-cache-capture-shape.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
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
        `module-cache-capture-shape: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-capture-shape-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

/** One run with the cache rooted under `cache` and nothing read beside the sources. */
function run(dir, cache, extraArgs, entry) {
    return spawnSync(
        camel,
        ['--cache-root-only', '--cache-dir', cache, ...extraArgs, path.join(dir, entry), 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
}

/** One run with the cache off. */
function runOff(dir, entry) {
    return spawnSync(camel, ['--no-cache', path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
}

/** The one container a cache directory holds for the unit of source `stem`, or null. */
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

function namesOf(rows) {
    return rows.map((row) => row.name)
}

function describe(rows) {
    return rows.length === 0
        ? 'no row for the unit'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

// A module whose function captures a top-level value of its own module.
const LIB = `export let k: int = 41
export func f(x: int) => int { return x + k }
`

// A module whose generic instance calls the function of the captured module directly, at a
// number only the instance's type fixes. The function it is handed is never called: the call of
// the capturing function is the direct one the first case needs.
const OTHER = `import lib
export func inner::<F>(f: F) => int { return lib::f(1) }
export func outer::<F>(f: F) => int { return inner::<F>(f) }
`

const IDENT = `func ident(x: int) => int { return x }
`

// The program that calls the capturing function directly, through the other module's instance.
const DIRECT = `import other
${IDENT}
func main() sync {
    println(other::outer(ident))
}
`

// The program that only imports the module: the capturing function is never called here.
const IMPORT_ONLY = `import lib
func main() sync {
    println(0)
}
`

// The program that makes a function value of the capturing function.
const VALUE_USE = `import lib
func main() sync {
    let g = lib::f
    println(g(1))
}
`

const ANSWER = '42\n'

// 单形: the unit is written once whichever program writes it. The three programs compile it cold
// into their own cache root and their containers of the unit are compared byte for byte. Each
// writer's container is then read by the other two kinds of program, and the unit is a hit there.
{
    const dir = path.join(work, 'one-shape')
    writeFiles(dir, {
        lib: LIB,
        other: OTHER,
        direct: DIRECT,
        import_only: IMPORT_ONLY,
        value_use: VALUE_USE,
    })
    const cImport = path.join(dir, 'cmc-import')
    const cValue = path.join(dir, 'cmc-value')
    const cDirect = path.join(dir, 'cmc-direct')
    const importCold = run(dir, cImport, ['--time-phases'], 'import_only.cml')
    const valueCold = run(dir, cValue, ['--time-phases'], 'value_use.cml')
    const directCold = run(dir, cDirect, ['--time-phases'], 'direct.cml')
    const fromImport = containerOf(cImport, 'lib')
    const fromValue = containerOf(cValue, 'lib')
    const fromDirect = containerOf(cDirect, 'lib')
    check(
        'one-shape: the import-only, value-use and direct-call writers each compile the unit and print their answer',
        importCold.status === 0 &&
            importCold.stdout === '0\n' &&
            valueCold.status === 0 &&
            valueCold.stdout === ANSWER &&
            directCold.status === 0 &&
            directCold.stdout === ANSWER &&
            namesOf(rowsOf(importCold.stderr, 'lib')).includes('gir') &&
            namesOf(rowsOf(valueCold.stderr, 'lib')).includes('gir') &&
            namesOf(rowsOf(directCold.stderr, 'lib')).includes('gir') &&
            !/internal error/.test(valueCold.stderr) &&
            !/internal error/.test(directCold.stderr),
        `import exit ${importCold.status} stdout ${JSON.stringify(
            importCold.stdout
        )}, value exit ${valueCold.status} stdout ${JSON.stringify(
            valueCold.stdout
        )}, direct exit ${directCold.status} stdout ${JSON.stringify(directCold.stdout)}`
    )
    check(
        'one-shape: the three writers write the unit byte for byte the same',
        fromImport !== null &&
            fromValue !== null &&
            fromDirect !== null &&
            fromImport.equals(fromValue) &&
            fromImport.equals(fromDirect),
        `lib containers: import ${fromImport ? fromImport.length : 'none'}, value ${
            fromValue ? fromValue.length : 'none'
        }, direct ${fromDirect ? fromDirect.length : 'none'} bytes`
    )
    const importByDirect = run(dir, cImport, ['--time-phases'], 'direct.cml')
    const importByValue = run(dir, cImport, ['--time-phases'], 'value_use.cml')
    const valueByDirect = run(dir, cValue, ['--time-phases'], 'direct.cml')
    const directByValue = run(dir, cDirect, ['--time-phases'], 'value_use.cml')
    const reads = [
        ['the import-only writer read by the direct call', importByDirect],
        ['the import-only writer read by the value use', importByValue],
        ['the value-using writer read by the direct call', valueByDirect],
        ['the direct-call writer read by the value use', directByValue],
    ]
    for (const [label, result] of reads) {
        check(
            `one-shape: ${label} hits the unit and prints the answer`,
            result.status === 0 &&
                result.stdout === ANSWER &&
                !/internal error/.test(result.stderr) &&
                namesOf(rowsOf(result.stderr, 'lib')).includes('cache.hit') &&
                !namesOf(rowsOf(result.stderr, 'lib')).includes('gir'),
            `exit ${result.status} stdout ${JSON.stringify(result.stdout)}, lib rows ${describe(
                rowsOf(result.stderr, 'lib')
            )} stderr ${result.stderr}`
        )
    }
}

// 甲: the import-only program writes the module first; the direct-call program then reads the
// container. The body's captures are its capture ports, so the direct call's trailing context
// arguments find them.
{
    const dir = path.join(work, 'import-only')
    writeFiles(dir, { lib: LIB, other: OTHER, direct: DIRECT, import_only: IMPORT_ONLY })
    const cache = path.join(dir, 'cmc')
    const off = runOff(dir, 'direct.cml')
    const wrote = run(dir, cache, ['--time-phases'], 'import_only.cml')
    const warm = run(dir, cache, ['--time-phases'], 'direct.cml')
    check(
        'import-only: the cache-off direct call prints the answer',
        off.status === 0 && off.stdout === ANSWER,
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)} stderr ${off.stderr}`
    )
    check(
        'import-only: the program that never calls the function compiles its unit from source',
        wrote.status === 0 && wrote.stdout === '0\n' && namesOf(rowsOf(wrote.stderr, 'lib')).includes('gir'),
        `exit ${wrote.status} stdout ${JSON.stringify(wrote.stdout)}, lib rows ${describe(
            rowsOf(wrote.stderr, 'lib')
        )}`
    )
    check(
        'import-only: the direct call reads the unit from the cache and prints the answer',
        warm.status === 0 &&
            warm.stdout === ANSWER &&
            !/internal error/.test(warm.stderr) &&
            namesOf(rowsOf(warm.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'lib')).includes('gir') &&
            !/cache\.miss/.test(namesOf(rowsOf(warm.stderr, 'lib')).join(' ')),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)}, lib rows ${describe(
            rowsOf(warm.stderr, 'lib')
        )} stderr ${warm.stderr}`
    )
}

// 反向: the value-using program writes the unit too, and the later direct-call and value-using
// programs read it.
{
    const dir = path.join(work, 'value-use')
    writeFiles(dir, { lib: LIB, other: OTHER, direct: DIRECT, value_use: VALUE_USE })
    const cache = path.join(dir, 'cmc')
    const off = runOff(dir, 'direct.cml')
    const valueOff = runOff(dir, 'value_use.cml')
    const first = run(dir, cache, ['--time-phases'], 'value_use.cml')
    const second = run(dir, cache, ['--time-phases'], 'value_use.cml')
    const later = run(dir, cache, ['--time-phases'], 'direct.cml')
    const firstLib = rowsOf(first.stderr, 'lib')
    check(
        'value-use: the cache-off value use and the cache-off direct call print the answer',
        off.status === 0 && off.stdout === ANSWER && valueOff.status === 0 && valueOff.stdout === ANSWER,
        `off exit ${off.status} stdout ${JSON.stringify(off.stdout)}, value exit ${
            valueOff.status
        } stdout ${JSON.stringify(valueOff.stdout)}`
    )
    check(
        'value-use: the value-using program writes the unit and prints the answer',
        first.status === 0 &&
            first.stdout === ANSWER &&
            !/internal error/.test(first.stderr) &&
            namesOf(firstLib).includes('gir') &&
            !namesOf(firstLib).includes('cache.hit') &&
            firstLib.some((row) => row.name === 'cache.miss' && /no cache file/.test(row.detail)),
        `exit ${first.status} stdout ${JSON.stringify(first.stdout)}, lib rows ${describe(firstLib)}`
    )
    check(
        'value-use: the second value-using program reads the unit from the cache and prints the answer',
        second.status === 0 &&
            second.stdout === ANSWER &&
            !/internal error/.test(second.stderr) &&
            namesOf(rowsOf(second.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(second.stderr, 'lib')).includes('gir'),
        `exit ${second.status} stdout ${JSON.stringify(second.stdout)}, lib rows ${describe(
            rowsOf(second.stderr, 'lib')
        )}`
    )
    check(
        'value-use: the later direct call reads the unit from the cache and prints the answer',
        later.status === 0 &&
            later.stdout === ANSWER &&
            !/internal error/.test(later.stderr) &&
            namesOf(rowsOf(later.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(later.stderr, 'lib')).includes('gir'),
        `exit ${later.status} stdout ${JSON.stringify(later.stdout)}, lib rows ${describe(
            rowsOf(later.stderr, 'lib')
        )} stderr ${later.stderr}`
    )
}

// A function value of a function that captures nothing needs no closure ports: the unit is still
// written, and the next run reads its container.
{
    const dir = path.join(work, 'plain-value')
    writeFiles(dir, {
        lib_plain: `export func add(x: int) => int { return x + 1 }
`,
        plain_value: `import lib_plain
func main() sync {
    let g = lib_plain::add
    println(g(1))
}
`,
    })
    const cache = path.join(dir, 'cmc')
    const off = runOff(dir, 'plain_value.cml')
    const cold = run(dir, cache, ['--time-phases'], 'plain_value.cml')
    const warm = run(dir, cache, ['--time-phases'], 'plain_value.cml')
    check(
        'plain-value: the cache-off value use prints the answer',
        off.status === 0 && off.stdout === '2\n',
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)} stderr ${off.stderr}`
    )
    check(
        'plain-value: the value-using program compiles the unit from source and prints the answer',
        cold.status === 0 &&
            cold.stdout === '2\n' &&
            namesOf(rowsOf(cold.stderr, 'lib_plain')).includes('gir') &&
            !namesOf(rowsOf(cold.stderr, 'lib_plain')).includes('cache.hit'),
        `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)}, lib_plain rows ${describe(
            rowsOf(cold.stderr, 'lib_plain')
        )} stderr ${cold.stderr}`
    )
    check(
        'plain-value: a function value without captures keeps its unit cached, and the next run reads it',
        warm.status === 0 &&
            warm.stdout === '2\n' &&
            !/internal error/.test(warm.stderr) &&
            namesOf(rowsOf(warm.stderr, 'lib_plain')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'lib_plain')).includes('gir'),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)}, lib_plain rows ${describe(
            rowsOf(warm.stderr, 'lib_plain')
        )} stderr ${warm.stderr}`
    )
}

// A function value of a function that names itself, and a pair of functions whose values name each
// other, are by-name constants of the unit's body: a graph waits for the key's graph instead of
// needing it bound first, so the body is written and read back. With by-value references a
// self-reference or a pair could not be loaded at all: the second graph's target is not bound when
// the first graph names it.
{
    const dir = path.join(work, 'recursive-value')
    writeFiles(dir, {
        rec_value: `export func s(n: int) => int {
    let f = s
    return if n <= 1 then 1 else n + f(n - 1)
}
export func a(n: int) => int {
    let f = b
    return if n <= 1 then 0 else n + f(n - 1)
}
export func b(n: int) => int {
    let g = a
    return if n <= 1 then 1 else n + g(n - 1)
}
`,
        recursive_value: `import rec_value
func main() sync {
    let f = rec_value::s
    let g = rec_value::a
    println(f(4))
    println(g(3))
    println(rec_value::b(3))
}
`,
    })
    const cache = path.join(dir, 'cmc')
    const answer = '10\n5\n6\n'
    const off = runOff(dir, 'recursive_value.cml')
    const cold = run(dir, cache, ['--time-phases'], 'recursive_value.cml')
    const warm = run(dir, cache, ['--time-phases'], 'recursive_value.cml')
    check(
        'recursive-value: the cache-off run prints the answers through the self-reference and the pair',
        off.status === 0 && off.stdout === answer,
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)} stderr ${off.stderr}`
    )
    check(
        'recursive-value: the first run writes the unit with its by-name function constants',
        cold.status === 0 &&
            cold.stdout === answer &&
            !/internal error/.test(cold.stderr) &&
            namesOf(rowsOf(cold.stderr, 'rec_value')).includes('gir'),
        `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)}, rec_value rows ${describe(
            rowsOf(cold.stderr, 'rec_value')
        )} stderr ${cold.stderr}`
    )
    check(
        'recursive-value: the next run reads the unit and prints the same answers',
        warm.status === 0 &&
            warm.stdout === answer &&
            !/internal error/.test(warm.stderr) &&
            namesOf(rowsOf(warm.stderr, 'rec_value')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'rec_value')).includes('gir'),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)}, rec_value rows ${describe(
            rowsOf(warm.stderr, 'rec_value')
        )} stderr ${warm.stderr}`
    )
}

// A function value of a top-level function of another unit is a by-name constant of the unit that
// holds it: the body names the environment-table key, so the unit is written and read back instead
// of being refused for a reference outside its graphs.
{
    const dir = path.join(work, 'cross-unit-value')
    writeFiles(dir, {
        value_lib: `export func add(x: int) => int { return x + 1 }
`,
        holder: `import value_lib
export func use(x: int) => int {
    let f = value_lib::add
    return f(x)
}
`,
        cross_unit_value: `import holder
func main() sync {
    println(holder::use(1))
}
`,
    })
    const cache = path.join(dir, 'cmc')
    const off = runOff(dir, 'cross_unit_value.cml')
    const cold = run(dir, cache, ['--time-phases'], 'cross_unit_value.cml')
    const warm = run(dir, cache, ['--time-phases'], 'cross_unit_value.cml')
    check(
        'cross-unit-value: the cache-off run prints the answer through the other unit\'s function',
        off.status === 0 && off.stdout === '2\n',
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)} stderr ${off.stderr}`
    )
    check(
        'cross-unit-value: the first run writes the holder unit whose value names the other unit',
        cold.status === 0 &&
            cold.stdout === '2\n' &&
            !/internal error/.test(cold.stderr) &&
            namesOf(rowsOf(cold.stderr, 'holder')).includes('gir'),
        `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)}, holder rows ${describe(
            rowsOf(cold.stderr, 'holder')
        )} stderr ${cold.stderr}`
    )
    check(
        'cross-unit-value: the next run reads the holder unit from the cache and prints the answer',
        warm.status === 0 &&
            warm.stdout === '2\n' &&
            !/internal error/.test(warm.stderr) &&
            namesOf(rowsOf(warm.stderr, 'holder')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'holder')).includes('gir'),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)}, holder rows ${describe(
            rowsOf(warm.stderr, 'holder')
        )} stderr ${warm.stderr}`
    )
}

let failed = 0
for (const { name, holds, detail } of checks) {
    if (holds) {
        process.stdout.write(`ok    ${name}\n`)
    } else {
        failed += 1
        process.stdout.write(`FAIL  ${name}\n`)
        if (detail) {
            process.stdout.write(`      ${detail}\n`)
        }
    }
}
process.stdout.write(`module-cache-capture-shape: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
