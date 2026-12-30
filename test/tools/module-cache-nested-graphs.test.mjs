// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's nested graphs: a graph a unit's function graph writes inside itself -- a
 * lambda or closure body -- is carried with its owner in the unit's body, and a run that reads the
 * body back runs the nested graph it wrote.
 *
 * A function graph that holds a lambda holds a by-value reference to the nested graph. Version 14
 * of the unit body carries the graphs written inside a graph with it, in the owner's `subGraphs()`
 * order, each with a block and callees of its own (a graph written inside a nested graph is
 * carried the same way). A nested graph that captures values keeps its capture ports: the BIND that
 * holds the graph supplies the captured values in capture-port order and records nothing else, so
 * the body carries the capture types and their order in the graph's closure type and resolves no
 * nested capture by name. Only a capture of a top-level value by a top-level graph is named, by
 * the module and the name the manifest gives it.
 *
 * Two fixtures hold the shape. `add_to` writes a lambda over its parameter `k`; a cached body
 * carries the lambda and a warm run hits with the same answer as the run with the cache off. The
 * second writes a lambda inside a lambda that captures nothing: its static area holds the inner
 * lambda's function value, whose open signature the unit's freeze closes with the outer graph's, so
 * the body carries both graphs, the unit is written, and every run prints the same bytes cold,
 * warm and with the cache off.
 * A third fixture has two units call the same `prelude::fold` instance: the unit that asked first
 * owns the instance, the other unit's graph names it by the environment-table entry, and its body
 * carries that instance graph and the instances the instance calls; a program that imports only
 * the second unit loads its body from the same cache root and hits.
 *
 * The standard-library units that write lambdas differ now: `optim`, `re`, `statistics` and `fs`
 * are written and hit with their nested graphs; `perf`, `rulesets.transpose` and `rulesets.vmap`
 * are written and hit too, now that a function value of another unit's graph is written by its
 * environment-table key and made again in the warm run. `analysis` is written and hits too now
 * that an empty slot is written before its type is read: its declared graphs hold empty Node and
 * Region slots, and its row names no refusal. A retired region publishes no form port, so the
 * region port that kept `fs::read_lines` out is no longer named and its body is written. Every
 * unit prints the same bytes in the cold, warm and `--no-cache` runs, and the warm run opens no
 * `gir` row for the unit.
 *
 * Run with `node test/tools/module-cache-nested-graphs.test.mjs`. It needs an install (this tree's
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
        `module-cache-nested-graphs: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-nested-graphs-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [name, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, name.endsWith('.cml') ? name : `${name}.cml`), text)
    }
}

/** One run, with the phase report on standard error when asked. */
function runIn(dir, extraArgs = [], entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function cacheRows(stderr) {
    return phaseRows(stderr).filter((row) => row.name.startsWith('cache.'))
}

/** The cache rows recorded for one unit, in the order the report holds them. */
function rowsOf(stderr, unit) {
    return cacheRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} (`))
}

function describe(rows) {
    return rows.length === 0
        ? 'no cache row at all'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

/** The container a run writes under `--cache-root-only --cache-dir`, named by the module's stem. */
function containersOf(dir, unit) {
    const cacheDir = path.join(dir, 'cmc')
    if (!fs.existsSync(cacheDir)) return []
    const stem = unit.slice(unit.lastIndexOf('.') + 1)
    return fs
        .readdirSync(cacheDir)
        .filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
}

function built(stderr, unit) {
    return phaseRows(stderr).some((row) => row.name === 'gir' && row.detail === unit)
}

// --- a function's lambda that captures a parameter: carried, written, hit ----------------------

// `add_to` writes a lambda over its parameter `k`: the lambda is a nested graph owned by the
// declared function graph, `add_to` holds a by-value reference to it, and the lambda captures `k`
// through its capture ports. The body carries it; a warm run reads it back and answers the same.
const LAMBDA_LIB = `export func add_to(xs: int[], k: int) => int[] {
    return xs->map<func (x: int) => int { x + k }>
}
`
const LAMBDA_MAIN = `import { add_to } from lib

func main() sync {
    println(add_to([1, 2, 3], 10)->fold<func (a: int, b: int) => int { a + b }, 0>)
}
`
const LAMBDA_ANSWER = '36\n'

const fixtureDir = path.join(work, 'fixture')
writeFiles(fixtureDir, { lib: LAMBDA_LIB, main: LAMBDA_MAIN })
const fixtureCold = runIn(fixtureDir, ['--cache-root-only', '--cache-dir', path.join(fixtureDir, 'cmc'), '--time-phases'])
const fixtureWarm = runIn(fixtureDir, ['--cache-root-only', '--cache-dir', path.join(fixtureDir, 'cmc'), '--time-phases'])

check(
    '函数里写 lambda 捕局部（lib::add_to）：冷运行输出对、lib 从源编并写出容器，嵌套图随属主进体',
    fixtureCold.status === 0 &&
        fixtureCold.stdout === LAMBDA_ANSWER &&
        rowsOf(fixtureCold.stderr, 'lib').some((row) => row.name === 'cache.miss') &&
        rowsOf(fixtureCold.stderr, 'lib').every((row) => row.name === 'cache.miss') &&
        built(fixtureCold.stderr, 'lib') &&
        containersOf(fixtureDir, 'lib').length === 1,
    `exit ${fixtureCold.status}, stdout ${JSON.stringify(fixtureCold.stdout)}, rows ${describe(rowsOf(fixtureCold.stderr, 'lib'))}, containers ${containersOf(fixtureDir, 'lib').length}`
)
check(
    '函数里写 lambda 捕局部（lib::add_to）：热运行命中、不再开 gir 行、答案不变、容器仍在',
    fixtureWarm.status === 0 &&
        fixtureWarm.stdout === LAMBDA_ANSWER &&
        rowsOf(fixtureWarm.stderr, 'lib').some((row) => row.name === 'cache.hit') &&
        rowsOf(fixtureWarm.stderr, 'lib').every((row) => row.name === 'cache.hit') &&
        !built(fixtureWarm.stderr, 'lib') &&
        containersOf(fixtureDir, 'lib').length === 1,
    `exit ${fixtureWarm.status}, stdout ${JSON.stringify(fixtureWarm.stdout)}, rows ${describe(rowsOf(fixtureWarm.stderr, 'lib'))}`
)

// The output and the diagnostics do not depend on the cache: a cold run with the cache on, a warm
// run, and a run with it switched off print the same bytes.
{
    const dir = path.join(work, 'fixture-bytes')
    writeFiles(dir, { lib: LAMBDA_LIB, main: LAMBDA_MAIN })
    const plainArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc')]
    const cold = runIn(dir, plainArgs)
    const warm = runIn(dir, plainArgs)
    const off = runIn(dir, ['--no-cache'])
    check(
        '捕局部嵌套图（lib::add_to）：冷、热、关缓存三趟的输出与诊断逐字节同',
        cold.status === 0 &&
            warm.status === 0 &&
            off.status === 0 &&
            cold.stdout === '36\n' &&
            cold.stdout === warm.stdout &&
            warm.stdout === off.stdout &&
            cold.stderr === warm.stderr &&
            warm.stderr === off.stderr,
        `exit ${cold.status}/${warm.status}/${off.status}, stdout ${JSON.stringify(cold.stdout)}/${JSON.stringify(warm.stdout)}/${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(cold.stderr)}/${JSON.stringify(warm.stderr)}/${JSON.stringify(off.stderr)}`
    )
}

// --- a function's lambda that captures nothing: carried and hit too ----------------------------

const APPLY_LIB = `export func run(xs: int[]) => int[] {
    return xs->map<func (x: int) => int { (func (y: int) => int { y + 1 })(x) }>
}
`
const APPLY_MAIN = `import { run } from lib

func main() sync {
    println(run([1, 2, 3])->fold<func (a: int, b: int) => int { a + b }, 0>)
}
`
// Two levels of lambda with no capture: the static area holds the inner lambda's function value,
// whose open signature the unit's freeze closes with the outer graph's; the unit is written with
// the nested graph and hits warm, its answer the same as a run with the cache off.
{
    const dir = path.join(work, 'nested-nocap')
    writeFiles(dir, { lib: APPLY_LIB, main: APPLY_MAIN })
    const args = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc'), '--time-phases']
    const cold = runIn(dir, args)
    const warm = runIn(dir, args)
    check(
        'lambda 里再写不捕值的 lambda：单位把内层函数值随体写入、暖运行命中、不再开 gir 行，冷热答案都对（9）',
        cold.status === 0 &&
            warm.status === 0 &&
            cold.stdout === '9\n' &&
            warm.stdout === '9\n' &&
            containersOf(dir, 'lib').length === 1 &&
            rowsOf(cold.stderr, 'lib').some((row) => row.name === 'cache.miss') &&
            rowsOf(warm.stderr, 'lib').some((row) => row.name === 'cache.hit') &&
            rowsOf(warm.stderr, 'lib').every((row) => row.name === 'cache.hit') &&
            !built(warm.stderr, 'lib'),
        `exit ${cold.status}/${warm.status}, stdout ${JSON.stringify(cold.stdout)}/${JSON.stringify(warm.stdout)}, containers ${containersOf(dir, 'lib').length}, rows ${describe(rowsOf(warm.stderr, 'lib'))}`
    )
}
{
    const dir = path.join(work, 'nested-nocap-bytes')
    writeFiles(dir, { lib: APPLY_LIB, main: APPLY_MAIN })
    const plainArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc')]
    const cold = runIn(dir, plainArgs)
    const warm = runIn(dir, plainArgs)
    const off = runIn(dir, ['--no-cache'])
    check(
        '两层不捕值 lambda（lib::run）：冷、热、关缓存三趟的输出与诊断逐字节同',
        cold.status === 0 &&
            warm.status === 0 &&
            off.status === 0 &&
            cold.stdout === '9\n' &&
            cold.stdout === warm.stdout &&
            warm.stdout === off.stdout &&
            cold.stderr === warm.stderr &&
            warm.stderr === off.stderr,
        `exit ${cold.status}/${warm.status}/${off.status}, stdout ${JSON.stringify(cold.stdout)}/${JSON.stringify(warm.stdout)}/${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(cold.stderr)}/${JSON.stringify(warm.stderr)}/${JSON.stringify(off.stderr)}`
    )
}

// --- an instance graph another unit built: carried by the body of the unit whose callee names it ---

// `aaa` and `zzz` each call the same `prelude::fold` instance (the same lambda type and the same
// initial constant): the instance is one graph of the program, built by the unit that asked first
// (`aaa`, imported first), and `zzz`'s graph names it by the environment-table entry. `zzz`'s body
// carries that instance graph with it, and the instance graph names a `prelude::last_or` instance
// in turn, which its body carries as well. A program that imports only `zzz` loads its body from
// the cache root the two-unit program wrote and hits; the name resolves because the instances are
// carried, where a body carrying only the instances its own unit built would leave them unresolved.
{
    const dir = path.join(work, 'cross-unit-instance')
    const CROSS_UNITS = {
        aaa: `export func afold(xs: int[]) => int {
    return xs->fold<func (a: int, b: int) => int { a + b }, 0>
}
`,
        zzz: `export func zfold(xs: int[]) => int {
    return xs->fold<func (a: int, b: int) => int { a + b }, 0>
}
`,
        main: `import { afold } from aaa
import { zfold } from zzz

func main() sync {
    println(afold([1, 2]) + zfold([3, 4]))
}
`,
        main_use: `import { zfold } from zzz

func main() sync {
    println(zfold([3, 4]))
}
`,
    }
    writeFiles(dir, CROSS_UNITS)
    const args = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc'), '--time-phases']
    const both = runIn(dir, args)
    const use = runIn(dir, args, 'main_use.cml')
    check(
        '另一单位建的实例（aaa 先问、zzz 按名引用）：冷运行两单位各写容器、答案 10；只装 zzz 的暖运行从缓存命中、名字落地、答案 7',
        both.status === 0 &&
            both.stdout === '10\n' &&
            containersOf(dir, 'aaa').length === 1 &&
            containersOf(dir, 'zzz').length === 1 &&
            use.status === 0 &&
            use.stdout === '7\n' &&
            rowsOf(use.stderr, 'zzz').some((row) => row.name === 'cache.hit') &&
            !built(use.stderr, 'zzz') &&
            !/does not resolve|does not hold/.test(use.stderr),
        `both exit ${both.status} stdout ${JSON.stringify(both.stdout)} containers ${containersOf(dir, 'aaa').length}/${containersOf(dir, 'zzz').length}, use exit ${use.status} stdout ${JSON.stringify(use.stdout)} rows ${describe(rowsOf(use.stderr, 'zzz'))}, stderr tail ${JSON.stringify(use.stderr.slice(-600))}`
    )
}

// --- the standard-library units that write lambdas ---------------------------------------------

// The declared function graph each unit names. `analysis`, `optim`, `re`, `statistics`, `fs`,
// `perf`, `rulesets.transpose` and `rulesets.vmap` are all written and hit now: `analysis` holds
// empty Node and Region slots in its static area, written as tag 0 before the slot's type is read
// (units.cn.md section 3.1), a retired region publishes no form port, and a function value of
// another unit's graph is written by its environment-table key and made again in the warm run.
const STDLIB_UNITS = [
    ['analysis', 'analysis::ports_of', 'hit'],
    ['fs', 'fs::read_lines', 'hit'],
    ['optim', 'optim::constant', 'hit'],
    ['perf', 'perf::timeit', 'hit'],
    ['re', 're::replace', 'hit'],
    ['statistics', 'statistics::variance_of', 'hit'],
    ['rulesets.transpose', 'rulesets.transpose::batch_norm_train_t__rhs', 'hit'],
    ['rulesets.vmap', 'rulesets.vmap::vmap_f32', 'hit'],
]

for (const [unit, unitGraph, state] of STDLIB_UNITS) {
    const dir = path.join(work, `stdlib-${unit}`)
    writeFiles(dir, { main: `import ${unit}\n\nfunc main() sync {\n    println(1)\n}\n` })
    const phaseArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc'), '--time-phases']
    const cold = runIn(dir, phaseArgs)
    const warm = runIn(dir, phaseArgs)
    const coldRows = rowsOf(cold.stderr, unit)
    const warmRows = rowsOf(warm.stderr, unit)
    const warmReasons = warmRows.filter((row) => row.name === 'cache.miss')
    if (state === 'hit') {
        check(
            `${unit}（${unitGraph}）：嵌套图随属主进体，冷运行从源编并写容器，热运行命中、不再开 gir 行`,
            cold.status === 0 &&
                cold.stdout === '1\n' &&
                coldRows.some((row) => row.name === 'cache.miss') &&
                built(cold.stderr, unit) &&
                containersOf(dir, unit).length === 1 &&
                warm.status === 0 &&
                warm.stdout === '1\n' &&
                warmRows.some((row) => row.name === 'cache.hit') &&
                // A declaration the record left to its text is read when a name it holds is
                // looked up; a read the declaration makes of its own rows is the separate
                // `cache.pending` row, and the unit is still a hit: no miss, no build.
                warmRows.every(
                    (row) => row.name === 'cache.hit' || row.name.startsWith('cache.pending')
                ) &&
                !built(warm.stderr, unit) &&
                containersOf(dir, unit).length === 1,
            `cold exit ${cold.status} rows ${describe(coldRows)} containers ${containersOf(dir, unit).length}, warm exit ${warm.status} rows ${describe(warmRows)}`
        )
    } else {
        check(
            `${unit}（${unitGraph}）：仍不写入、容器为 0，热运行行不再说嵌套图（缺的是别的）`,
            cold.status === 0 &&
                cold.stdout === '1\n' &&
                coldRows.every((row) => row.name === 'cache.miss') &&
                containersOf(dir, unit).length === 0 &&
                warm.status === 0 &&
                warm.stdout === '1\n' &&
                warmRows.length > 0 &&
                warmRows.every((row) => row.name === 'cache.miss') &&
                warmReasons.length > 0 &&
                warmReasons.every((row) => !/nested graph/.test(row.detail)),
            `cold exit ${cold.status} rows ${describe(coldRows)} containers ${containersOf(dir, unit).length}, warm exit ${warm.status} rows ${describe(warmRows)}`
        )
    }

    // The output and the diagnostics do not depend on the cache: a cold run with the cache on, a
    // warm run, and a run with it switched off print the same bytes.
    const plainArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc2')]
    const plainCold = runIn(dir, plainArgs)
    const plainWarm = runIn(dir, plainArgs)
    const off = runIn(dir, ['--no-cache'])
    check(
        `${unit}（${unitGraph}）：冷、热、关缓存三趟的输出与诊断逐字节同`,
        plainCold.status === 0 &&
            plainWarm.status === 0 &&
            off.status === 0 &&
            plainCold.stdout === '1\n' &&
            plainCold.stdout === plainWarm.stdout &&
            plainWarm.stdout === off.stdout &&
            plainCold.stderr === plainWarm.stderr &&
            plainWarm.stderr === off.stderr,
        `exit ${plainCold.status}/${plainWarm.status}/${off.status}, stdout ${JSON.stringify(plainCold.stdout)}/${JSON.stringify(plainWarm.stdout)}/${JSON.stringify(off.stdout)}, stderr ${JSON.stringify(plainCold.stderr)}/${JSON.stringify(plainWarm.stderr)}/${JSON.stringify(off.stderr)}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-nested-graphs: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
