// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's static area, as a run shows it: a unit whose declared graphs hold object
 * constants -- a string, a tuple, a struct, an array, an enum value -- is written and read back
 * like any other unit. An enum value is written as its variant's index and one value per field of
 * that variant (tag 8, version 3.5), which the reader rebuilds as the enum value.
 *
 * The standard library's six units that hold object constants in a declared graph's static area
 * (`graph`, `io`, `json`, `tensor_definitions`, `tiles`, `tree`) each answer one probe that imports
 * the unit: with `--cache-root-only` and a cache directory of its own, the cold run compiles the
 * unit from source and writes a container, and the warm run takes its `cache.hit` with no `gir` row
 * for the unit. A local library with a string, a tuple literal, a struct literal and an array
 * literal in its declared graphs is written and read back the same way, and a change to its string
 * constant is taken from the source that moved. Turning the cache off, a cold run and a warm run
 * print the same bytes for all of them.
 *
 * A fallible tagged tuple `T!` is described by its tag and its payload type, the error type being
 * part of the form itself. A library whose function types and frames name `T!` is written and read
 * back like the others, including a value whose error slot holds a failure: its kind and message
 * read the same from the cache as from source.
 *
 * A container whose header states the block format before this one is not read: the miss names the
 * graph format, the unit is compiled from source and the container is written again under the
 * format this build reads.
 *
 * A function value in a declared graph's static area over a top-level function or generic instance
 * -- of the same unit or another -- is written as the index of the block's by-name static reference
 * to the graph's environment-table key and its closure type (an empty closure for a constant value):
 * the key resolves through the environment tables when the body is loaded, so a unit that holds
 * such a value is written and read back like the others, whatever unit holds the value's graph: the
 * cold run writes its container, the warm run hits and prints the same answer, and the cache-off,
 * cold and warm runs print the same bytes. A function value over a graph the tables do not name (a
 * lambda, a nested graph, a transform's graph) is written as the index of the block's by-value
 * reference to that graph, which the unit's body has to carry; a function value that captures
 * values, names no graph at all, or names a by-value graph the unit's body does not carry is refused
 * by the write; the row says why, the unit is left unwritten, and it prints what a run with the
 * cache off prints.
 *
 * Run with `node test/tools/module-cache-constants.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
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
        `module-cache-constants: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-constants-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

/** One run of a program in `dir` with the cache rooted under `cache` and nothing read beside it. */
function run(dir, cache, extraArgs = [], entry = 'main.cml') {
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
function runOff(dir, entry = 'main.cml') {
    return spawnSync(camel, ['--no-cache', path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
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
    return rows.length === 0 ? 'no row for the unit' : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

/** The `.cmc` containers a cache directory holds. */
function containersOf(cache) {
    if (!fs.existsSync(cache)) return []
    return fs.readdirSync(cache).filter((name) => name.endsWith('.cmc'))
}

// The units of the installed standard library whose declared graphs hold an object constant in a
// static area: their probes were refused as "an object constant in the static area is not part of
// this block format" before the format carried one, and each includes the graph whose static area
// holds it (`graph 2` for `graph` and `tensor_definitions`, `graph 0` for the other four).
const STDLIB_UNITS = ['graph', 'io', 'json', 'tensor_definitions', 'tiles', 'tree']

for (const unit of STDLIB_UNITS) {
    const dir = path.join(work, `stdlib-${unit.replace(/\./g, '_')}`)
    const probe = `u_${unit.replace(/\./g, '_')}`
    writeFiles(dir, { [probe]: `import ${unit}\n\nfunc main() sync {\n}\n` })

    // The cold and warm runs with the report on: what the unit's own rows say about its fate.
    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'], `${probe}.cml`)
    const coldRows = rowsOf(cold.stderr, unit)
    check(
        `${unit}: the cold run compiles the unit from source and writes a container`,
        cold.status === 0 &&
            namesOf(coldRows).includes('gir') &&
            !coldRows.some(
                (row) =>
                    row.detail.includes('not part of this block format') ||
                    row.detail.includes('cannot be described') ||
                    row.detail.includes('no stable description')
            ),
        `exit ${cold.status}, rows ${describe(coldRows)}`
    )

    const warm = run(dir, rowsCache, ['--time-phases'], `${probe}.cml`)
    const warmRows = rowsOf(warm.stderr, unit)
    check(
        `${unit}: the warm run takes the unit with its object constants from the cache`,
        warm.status === 0 &&
            namesOf(warmRows).includes('cache.hit') &&
            !namesOf(warmRows).includes('gir') &&
            !namesOf(warmRows).some((name) => name === 'cache.miss' || name === 'cache.keymismatch'),
        `exit ${warm.status}, rows ${describe(warmRows)}`
    )

    const bytesCache = path.join(dir, 'bytes-cmc')
    const off = runOff(dir, `${probe}.cml`)
    const coldAgain = run(dir, bytesCache, [], `${probe}.cml`)
    const warmAgain = run(dir, bytesCache, [], `${probe}.cml`)
    check(
        `${unit}: the cache off, a cold run and a warm run print the same bytes`,
        off.status === 0 &&
            coldAgain.status === 0 &&
            warmAgain.status === 0 &&
            off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr,
        `exit ${off.status}/${coldAgain.status}/${warmAgain.status}, stdout ${JSON.stringify(
            [off.stdout, coldAgain.stdout, warmAgain.stdout]
        )}, stderr ${JSON.stringify([off.stderr, coldAgain.stderr, warmAgain.stderr])}`
    )
}

// A local library whose declared graphs hold each carried object constant: a string, a tuple
// literal `(7, 8)`, a struct literal `{ name: 'here', at: 3 }`, and an array literal `[1, 2, 3]`.
const AGGREGATE_LIB = `export func words() => string {
    return 'one'
}

export func pair() => (int, int) {
    return (7, 8)
}

type Spot = { name: string, at: int }

export func spot() => Spot {
    return { name: 'here', at: 3 }
}

export func total() => int {
    let xs: int[3] = [1, 2, 3]
    return xs[0] + xs[1] + xs[2]
}
`
const AGGREGATE_MAIN = `import { words, pair, spot, total } from lib

func main() sync {
    println(words())
    let p = pair()
    println(p.0)
    println(p.1)
    println(spot().name)
    println(spot().at)
    println(total())
}
`
const AGGREGATE_EXPECTED = 'one\n7\n8\nhere\n3\n6\n'

{
    const dir = path.join(work, 'aggregates')
    writeFiles(dir, { lib: AGGREGATE_LIB, main: AGGREGATE_MAIN })

    const off = runOff(dir)
    check(
        'aggregates: the cache off prints the expected answer',
        off.status === 0 && off.stdout === AGGREGATE_EXPECTED,
        `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(off.stderr)}`
    )

    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'])
    check(
        'aggregates: the cold run compiles the library and writes it with its object constants',
        cold.status === 0 &&
            cold.stdout === AGGREGATE_EXPECTED &&
            namesOf(rowsOf(cold.stderr, 'lib')).includes('gir') &&
            !rowsOf(cold.stderr, 'lib').some((row) => row.detail.includes('not part of this block format')),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(rowsOf(cold.stderr, 'lib'))}`
    )
    const warm = run(dir, rowsCache, ['--time-phases'])
    check(
        'aggregates: the warm run takes the library from the cache and prints the same answer',
        warm.status === 0 &&
            warm.stdout === AGGREGATE_EXPECTED &&
            namesOf(rowsOf(warm.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'lib')).includes('gir'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(rowsOf(warm.stderr, 'lib'))}`
    )

    const bytesCache = path.join(dir, 'bytes-cmc')
    const coldAgain = run(dir, bytesCache)
    const warmAgain = run(dir, bytesCache)
    check(
        'aggregates: the cache off, a cold run and a warm run print the same bytes',
        off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr &&
            off.status === coldAgain.status &&
            coldAgain.status === warmAgain.status,
        `exit ${[off.status, coldAgain.status, warmAgain.status]}, stdout ${JSON.stringify(
            [off.stdout, coldAgain.stdout, warmAgain.stdout]
        )}, stderr ${JSON.stringify([off.stderr, coldAgain.stderr, warmAgain.stderr])}`
    )

    // The value a container carries is the one its source has now: a changed string constant leaves
    // the library's interface and arrangement facts alone, so the library's own entry is refused by
    // its source key and written again, and the next run takes the new text from the container.
    writeFiles(dir, { lib: AGGREGATE_LIB.replace("return 'one'", "return 'two'") })
    const changed = run(dir, rowsCache, ['--time-phases'])
    const changedRows = rowsOf(changed.stderr, 'lib')
    check(
        'aggregates: a library whose string constant moved is compiled again and answers the new text',
        changed.status === 0 &&
            changed.stdout === 'two\n7\n8\nhere\n3\n6\n' &&
            namesOf(changedRows).includes('cache.keymismatch') &&
            !namesOf(changedRows).includes('cache.hit'),
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(changedRows)}`
    )
    const again = run(dir, rowsCache, ['--time-phases'])
    check(
        'aggregates: the next run reads the rewritten container back',
        again.status === 0 &&
            again.stdout === 'two\n7\n8\nhere\n3\n6\n' &&
            namesOf(rowsOf(again.stderr, 'lib')).includes('cache.hit'),
        `exit ${again.status}, stdout ${JSON.stringify(again.stdout)}, rows ${describe(rowsOf(again.stderr, 'lib'))}`
    )
}

// An enum value in a declared graph's static area: an enum is a value made of its variant's index
// and that variant's fields, and the block carries it as tag 8 followed by the variant index and
// one value per field (version 3.5). The cold run writes the unit, the warm run reads the values
// back from the block -- a variant's string field rebuilt with the value's own text -- and what
// the program prints is the same cache-off, cold and warm.
const ENUM_LIB = `type Shape = enum { Unit, Pair(int, int), Named { label: string, at: int } }

export func pair() => Shape {
    return Shape::Pair(2, 3)
}

export func named() => Shape {
    return Shape::Named{ label: 'here', at: 4 }
}

export func unit() => Shape {
    return Shape::Unit
}
`
const ENUM_MAIN = `import { pair, named, unit } from lib

func main() sync {
    println(pair())
    println(named())
    println(unit())
}
`
{
    const dir = path.join(work, 'enum')
    writeFiles(dir, { lib: ENUM_LIB, main: ENUM_MAIN })

    const off = runOff(dir)
    check(
        'enum: the cache off runs the program and prints its enum values',
        off.status === 0 && off.stdout.length > 0,
        `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(off.stderr)}`
    )

    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'])
    const coldRows = rowsOf(cold.stderr, 'lib')
    check(
        'enum: an enum-typed static constant is written as tag 8, so the cold run writes the unit container',
        cold.status === 0 &&
            cold.stdout === off.stdout &&
            namesOf(coldRows).includes('gir') &&
            namesOf(coldRows).includes('cache.miss') &&
            !namesOf(coldRows).includes('cache.hit') &&
            !coldRows.some((row) => row.detail.includes('not part of this block format')) &&
            containersOf(rowsCache).some((name) => name.startsWith('lib-')),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldRows)}, containers ${JSON.stringify(
            containersOf(rowsCache)
        )}`
    )
    const warm = run(dir, rowsCache, ['--time-phases'])
    const warmRows = rowsOf(warm.stderr, 'lib')
    check(
        'enum: the next run reads the enum values back from the container and prints the same answer',
        warm.status === 0 &&
            warm.stdout === off.stdout &&
            namesOf(warmRows).includes('cache.hit') &&
            !namesOf(warmRows).includes('gir'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmRows)}`
    )
    const bytesCache = path.join(dir, 'bytes-cmc')
    const coldAgain = run(dir, bytesCache)
    const warmAgain = run(dir, bytesCache)
    check(
        'enum: the cache off, a cold run and a warm run print the same bytes',
        off.status === 0 &&
            coldAgain.status === 0 &&
            warmAgain.status === 0 &&
            off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr,
        `exit ${off.status}/${coldAgain.status}/${warmAgain.status}, stdout ${JSON.stringify(
            [off.stdout, coldAgain.stdout, warmAgain.stdout]
        )}, stderr ${JSON.stringify([off.stderr, coldAgain.stderr, warmAgain.stderr])}`
    )
}

// A function value in a declared graph's static area is written by the environment-table key of
// the graph it names when the tables name that graph (a top-level function or generic instance):
// the static slot holds a function value whose graph is a declared graph of the same unit, so the
// cold run writes the unit's container and the warm run reads the value back from the block by its
// key and closure type. The unit is written and read back like any other; a function value that
// captures values, names a native function or names a by-value graph the body does not carry is
// refused by the write (the nested-graph and constants tests hold the capturing case), and the
// answer is the one a run with the cache off prints.
const FUNC_VALUE_LIB = `func twice(x: int) => int {
    return x + x
}

export func apply(x: int) => int {
    let f = twice
    return f(x) + 1
}
`
const FUNC_VALUE_MAIN = `import { apply } from lib

func main() sync {
    println(apply(4))
}
`
const FUNC_VALUE_EXPECTED = '9\n'

{
    const dir = path.join(work, 'function-value')
    writeFiles(dir, { lib: FUNC_VALUE_LIB, main: FUNC_VALUE_MAIN })

    const off = runOff(dir)
    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'])
    const coldRows = rowsOf(cold.stderr, 'lib')
    check(
        'function value: a function-typed static slot is written into its graph block, so the cold run writes the unit container',
        off.status === 0 &&
            off.stdout === FUNC_VALUE_EXPECTED &&
            cold.status === 0 &&
            cold.stdout === FUNC_VALUE_EXPECTED &&
            namesOf(coldRows).includes('gir') &&
            namesOf(coldRows).includes('cache.miss') &&
            !namesOf(coldRows).includes('cache.hit') &&
            !coldRows.some((row) => row.detail.includes('not part of this block format')) &&
            containersOf(rowsCache).some((name) => name.startsWith('lib-')),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldRows)}, containers ${JSON.stringify(
            containersOf(rowsCache)
        )}`
    )
    const warm = run(dir, rowsCache, ['--time-phases'])
    const warmRows = rowsOf(warm.stderr, 'lib')
    check(
        'function value: the next run reads the function value back from the container and prints the same answer',
        warm.status === 0 &&
            warm.stdout === FUNC_VALUE_EXPECTED &&
            namesOf(warmRows).includes('cache.hit') &&
            !namesOf(warmRows).includes('gir'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmRows)}`
    )
    const bytesCache = path.join(dir, 'bytes-cmc')
    const coldAgain = run(dir, bytesCache)
    const warmAgain = run(dir, bytesCache)
    check(
        'function value: the cache off, a cold run and a warm run print the same bytes',
        off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr,
        `stdout ${JSON.stringify([off.stdout, coldAgain.stdout, warmAgain.stdout])}, stderr ${JSON.stringify(
            [off.stderr, coldAgain.stderr, warmAgain.stderr]
        )}`
    )
}

// A fallible tagged tuple `T!` states its error type in its form: the stable description writes the
// tag and the payload type, and the reader rebuilds `T!` from that payload. A declared graph whose
// function type or frame names `T!` -- a return value, a local, or a parameter -- is written and
// read back: the payload and the error slot are the ones the source has, a failed value carries its
// error through the argument and the return, and its error's kind and message read the same from
// the cache, cold or warm, as from source.
const FALLIBLE_LIB = `export func text() => string! {
    return 'ok'
}

export func number() => int! {
    let v: int! = 7
    return v
}

export func saved() => string! {
    let s: string! = 'saved'
    return s
}

export func pass_on(v: string!) => string! {
    return v
}

export func failing() => string! {
    return error('InvalidArgument', 'bad argument')
}

export func bad() => int! {
    return error('InvalidArgument', 'bad number')
}
`
const FALLIBLE_MAIN = `import { text, number, saved, pass_on, failing, bad } from lib

func main() sync {
    println(text() !! 'no text')
    println(number() !! 0)
    println(saved() !! 'no saved')
    println(pass_on('shown') !! 'no shown')
    println(pass_on(failing()) !! 'no pass')
    println(bad() !! 99)
    println(match bad() {
        case error e => e.kind
        case v => 'ok'
    })
    println(match bad() {
        case error e => e.message
        case v => 'ok'
    })
}
`
const FALLIBLE_EXPECTED = 'ok\n7\nsaved\nshown\nno pass\n99\nInvalidArgument\nbad number\n'

{
    const dir = path.join(work, 'fallible')
    writeFiles(dir, { lib: FALLIBLE_LIB, main: FALLIBLE_MAIN })

    const off = runOff(dir)
    check(
        'fallible: the cache off prints the expected answer',
        off.status === 0 && off.stdout === FALLIBLE_EXPECTED,
        `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(off.stderr)}`
    )

    const rowsCache = path.join(dir, 'rows-cmc')
    const cold = run(dir, rowsCache, ['--time-phases'])
    const coldRows = rowsOf(cold.stderr, 'lib')
    check(
        'fallible: the cold run writes a library whose function types and frames name a fallible tuple',
        cold.status === 0 &&
            cold.stdout === FALLIBLE_EXPECTED &&
            namesOf(coldRows).includes('gir') &&
            !namesOf(coldRows).includes('cache.hit') &&
            !coldRows.some(
                (row) =>
                    row.detail.includes('tagged tuple') ||
                    row.detail.includes('not part of this block format') ||
                    row.detail.includes('no stable description')
            ) &&
            containersOf(rowsCache).length > 0,
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldRows)}, containers ${JSON.stringify(
            containersOf(rowsCache)
        )}`
    )
    const warm = run(dir, rowsCache, ['--time-phases'])
    const warmRows = rowsOf(warm.stderr, 'lib')
    check(
        'fallible: the warm run takes the library from the cache and prints the same answer',
        warm.status === 0 &&
            warm.stdout === FALLIBLE_EXPECTED &&
            namesOf(warmRows).includes('cache.hit') &&
            !namesOf(warmRows).includes('gir'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmRows)}`
    )
    const bytesCache = path.join(dir, 'bytes-cmc')
    const coldAgain = run(dir, bytesCache)
    const warmAgain = run(dir, bytesCache)
    check(
        'fallible: the cache off, a cold run and a warm run print the same bytes',
        off.stdout === coldAgain.stdout &&
            coldAgain.stdout === warmAgain.stdout &&
            off.stderr === coldAgain.stderr &&
            coldAgain.stderr === warmAgain.stderr &&
            off.status === coldAgain.status &&
            coldAgain.status === warmAgain.status,
        `exit ${[off.status, coldAgain.status, warmAgain.status]}, stdout ${JSON.stringify(
            [off.stdout, coldAgain.stdout, warmAgain.stdout]
        )}, stderr ${JSON.stringify([off.stderr, coldAgain.stderr, warmAgain.stderr])}`
    )
}

// A container written under the block format before this one is not read by this build: the
// header states the graph format the container was written under, and a reader of another format
// answers a miss that names the graph format, compiles the unit from source and writes it again
// under the format it reads. The header's graph word is the block format's version: 3.1 before the
// static area carried object constants and a fallible tuple had a description, 3.2 after, 3.3
// after the static area could carry a function constant, 3.4 after that constant was written
// by its environment-table key, 3.5 after the static area could carry an enum value and an
// empty slot of any type (written before the slot's type is read), 3.6 after the declaration
// facts of a graph were written by their keys and values instead of the writing process's set
// number, 3.7 after a graph's node and region attribute sets were written the same way and a
// region's origin column was written as 0, and 3.8 after a node record carries its chain predecessor.
const GRAPH_FORMAT_34 = 3 * 65536 + 4
const GRAPH_FORMAT_35 = 3 * 65536 + 5
const GRAPH_FORMAT_36 = 3 * 65536 + 6
const GRAPH_FORMAT_37 = 3 * 65536 + 7
const GRAPH_FORMAT_38 = 3 * 65536 + 8
{
    const dir = path.join(work, 'old-format')
    writeFiles(dir, {
        lib: `export func word() => string {
    return 'old'
}
`,
        main: `import { word } from lib

func main() sync {
    println(word())
}
`,
    })
    const cache = path.join(dir, 'cmc')
    const cold = run(dir, cache, ['--time-phases'])
    const container = containersOf(cache).find((name) => name.startsWith('lib-'))
    const file = container === undefined ? '' : path.join(cache, container)
    const bytes = file === '' ? Buffer.alloc(0) : fs.readFileSync(file)
    const written = Buffer.from(`graph ${GRAPH_FORMAT_38}`)
    const earlier = Buffer.from(`graph ${GRAPH_FORMAT_37}`)
    const at = bytes.indexOf(written)
    check(
        'old format: a cold run writes the container under the graph format this build reads',
        cold.status === 0 && at >= 0,
        `exit ${cold.status}, containers ${JSON.stringify(containersOf(cache))}, stdout ${JSON.stringify(cold.stdout)}`
    )
    if (at >= 0) {
        fs.writeFileSync(
            file,
            Buffer.concat([bytes.subarray(0, at), earlier, bytes.subarray(at + written.length)])
        )
    }
    const crossed = run(dir, cache, ['--time-phases'])
    const crossedRows = rowsOf(crossed.stderr, 'lib')
    check(
        'old format: a container written under the earlier block format is a miss naming the graph format',
        crossed.status === 0 &&
            crossed.stdout === 'old\n' &&
            namesOf(crossedRows).includes('gir') &&
            !namesOf(crossedRows).includes('cache.hit') &&
            crossedRows.some((row) => row.detail.includes('the graph format moved')),
        `exit ${crossed.status}, rows ${describe(crossedRows)}, stdout ${JSON.stringify(crossed.stdout)}`
    )
    const again = run(dir, cache, ['--time-phases'])
    const againRows = rowsOf(again.stderr, 'lib')
    check(
        'old format: the unit is written again under the current format and the next run hits',
        again.status === 0 &&
            again.stdout === 'old\n' &&
            namesOf(againRows).includes('cache.hit') &&
            !namesOf(againRows).includes('gir'),
        `exit ${again.status}, rows ${describe(againRows)}, stdout ${JSON.stringify(again.stdout)}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-constants: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
