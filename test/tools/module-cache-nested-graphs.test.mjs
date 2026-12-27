// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's nested-graph refusal: a unit whose declared function graph holds a nested
 * graph -- a lambda or closure written inside the function -- is not cached, and the miss a run
 * reports names what stopped the write.
 *
 * A unit body carries the unit's declared function graphs and the graphs of the generic instances
 * it built. A function that writes a lambda holds a by-value reference to a nested graph, which is
 * neither; the writer refuses the unit, and the `--time-phases` row names the unit's graph, the
 * nested graph and the graph the nested one is written in. The unit is still compiled from source,
 * no container is written for it, and its output stays the same bytes cold, warm and with the cache
 * off. Two small fixtures hold the shape: a function that writes a lambda capturing a parameter
 * (refused, named) and a function-only unit with no nested graph (the control: its warm run hits).
 *
 * The eight standard-library units the gate blocks -- `analysis`, `fs`, `optim`, `perf`, `re`,
 * `statistics`, `rulesets.transpose`, `rulesets.vmap` -- are each imported by a small entry
 * program: the row of each names its own function graph and its nested graph, or the rule a
 * unit's module declares (the rule-declaration gate runs before a body's graphs are read, so the
 * two modules that declare a rule are refused there, naming the rule), and the cold and warm rows
 * agree, the unit is not written, and the output and diagnostics are the same bytes in the cold,
 * warm and `--no-cache` runs. The nested graph's generated `__g_N__` name follows the program's
 * numbering, and a warm run reads other units' containers, so the two rows are compared with that
 * number masked; the function graph, the words and the container holding no entry for the unit are
 * the same.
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
function runIn(dir, extraArgs = []) {
    return spawnSync(camel, [...extraArgs, path.join(dir, 'main.cml'), 'std::nvm'], {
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

/** The container a run writes beside a unit's source under `--cache-dir`. */
function containersOf(dir, unit) {
    const cacheDir = path.join(dir, 'cmc')
    if (!fs.existsSync(cacheDir)) return []
    return fs
        .readdirSync(cacheDir)
        .filter((name) => name.startsWith(`${unit}-`) && name.endsWith('.cmc'))
}

/**
 * The refusal a nested graph's unit gets, as the row spells it: the unit's graph, the nested graph
 * it refers to (the generated name the reading source gave it), that the graph is a lambda or a
 * closure written inside that function, and why a body does not carry it. Two capture groups: the
 * referring graph, and the nested graph's name.
 */
const NESTED_REFUSAL =
    /its graph '([^']+)' refers to the nested graph '(__g_\d+__)' \(a lambda or closure written inside it\), which a unit body does not carry: a body holds the unit's declared function graphs and the graphs of the generic instances it built\)$/

/** Whether one unit's row names its own function graph and its nested graph as the refusal says. */
function namesNested(stderr, unit, unitGraph) {
    const row = rowsOf(stderr, unit).find((one) => one.detail.includes('nested graph'))
    if (row === undefined || row.name !== 'cache.miss') return false
    const found = row.detail.match(NESTED_REFUSAL)
    return found !== null && found[1] === unitGraph && found[2].startsWith('__g_')
}

// A warm run reads the precompiled containers of the units it imports, so the program's graph
// numbering differs from the cold run's and the generated `__g_N__` name of a nested graph moves
// with it. What must not move is the rest of the row: the unit's function graph, the nested-graph
// wording and the reason a body does not carry it.
function withoutGeneratedNumber(detail) {
    return detail.replace(/__g_\d+__/g, '__g_#__')
}

// A unit whose module declares a rule is refused through the rule-declaration gate before its
// function graphs are read: a rule identifier names an entry of the rule table of the program that
// registered the rule, and another program numbers its rules otherwise. Such a row names the rule
// the module declares; the nested-graph gate is not reached for that unit.
const RULE_DECLARATION_REFUSAL =
    /its module declares the rule '([^']+)': a rule identifier names an entry of the rule table of the program that registered the rule, and another program numbers its rules otherwise\)$/

/** Which refusal a run reports for a unit: the named nested one, the rule-declaration one, or none. */
function refusalState(stderr, unit, unitGraph, rule) {
    if (rule !== null) {
        return rowsOf(stderr, unit).some(
            (row) =>
                row.name === 'cache.miss' &&
                RULE_DECLARATION_REFUSAL.exec(row.detail)?.[1] === rule
        )
            ? 'rule'
            : null
    }
    return namesNested(stderr, unit, unitGraph) ? 'nested' : null
}

// --- a function's lambda: the unit is refused, and the row names both graphs --------------------

// `add_to` writes a lambda over its parameter `k`: the lambda is a nested graph owned by the
// declared function graph, and `add_to` holds a by-value reference to it. The unit is refused; the
// answer still prints, because the unit is compiled from source on every run.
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
// A function-only unit with no nested graph: the control, written and read back like any other.
const PLAIN_LIB = `export func twice(x: int) => int {
    return x + x
}
`
const PLAIN_MAIN = `import { twice } from plain

func main() sync {
    println(twice(21))
}
`

const fixtureDir = path.join(work, 'fixture')
writeFiles(fixtureDir, { lib: LAMBDA_LIB, main: LAMBDA_MAIN })
const fixtureCold = runIn(fixtureDir, ['--cache-root-only', '--cache-dir', path.join(fixtureDir, 'cmc'), '--time-phases'])
const fixtureWarm = runIn(fixtureDir, ['--cache-root-only', '--cache-dir', path.join(fixtureDir, 'cmc'), '--time-phases'])

check(
    '函数里写 lambda 捕局部：冷运行输出对，lib 的 cache 行点名单位图 lib::add_to 与嵌套图，并说体不带嵌套图',
    fixtureCold.status === 0 &&
        fixtureCold.stdout === LAMBDA_ANSWER &&
        namesNested(fixtureCold.stderr, 'lib', 'lib::add_to') &&
        rowsOf(fixtureCold.stderr, 'lib').every((row) => row.name === 'cache.miss') &&
        containersOf(fixtureDir, 'lib').length === 0,
    `exit ${fixtureCold.status}, stdout ${JSON.stringify(fixtureCold.stdout)}, rows ${describe(rowsOf(fixtureCold.stderr, 'lib'))}`
)
check(
    '函数里写 lambda 捕局部：热运行同一行点名、仍不写容器、答案不变',
    fixtureWarm.status === 0 &&
        fixtureWarm.stdout === LAMBDA_ANSWER &&
        namesNested(fixtureWarm.stderr, 'lib', 'lib::add_to') &&
        rowsOf(fixtureWarm.stderr, 'lib').some((row) => row.name === 'cache.miss') &&
        rowsOf(fixtureWarm.stderr, 'lib').every((row) => row.name === 'cache.miss') &&
        containersOf(fixtureDir, 'lib').length === 0,
    `exit ${fixtureWarm.status}, stdout ${JSON.stringify(fixtureWarm.stdout)}, rows ${describe(rowsOf(fixtureWarm.stderr, 'lib'))}`
)

// The old row named neither graph: its words were the unit's graph index and the program's graph
// number. The refusal a reader acts on says the names now; no row of this fixture still spells the
// old sentence.
check(
    '拒文不再用旧的「graph i refers to graph N, which is not one of the unit\'s graphs」只说编号',
    !rowsOf(fixtureCold.stderr, 'lib').some((row) =>
        /graph \d+ refers to graph \d+, which is not one of the unit's graphs/.test(row.detail)
    ),
    `rows ${describe(rowsOf(fixtureCold.stderr, 'lib'))}`
)

const plainDir = path.join(work, 'plain')
writeFiles(plainDir, { plain: PLAIN_LIB, main: PLAIN_MAIN })
const plainCold = runIn(plainDir, ['--cache-root-only', '--cache-dir', path.join(plainDir, 'cmc'), '--time-phases'])
const plainWarm = runIn(plainDir, ['--cache-root-only', '--cache-dir', path.join(plainDir, 'cmc'), '--time-phases'])
check(
    '对照：函数体没有嵌套图的单位冷运行写出容器，热运行命中、答案不变',
    plainCold.status === 0 &&
        plainCold.stdout === '42\n' &&
        rowsOf(plainCold.stderr, 'plain').some((row) => row.name === 'cache.miss') &&
        containersOf(plainDir, 'plain').length === 1 &&
        plainWarm.status === 0 &&
        plainWarm.stdout === '42\n' &&
        rowsOf(plainWarm.stderr, 'plain').some((row) => row.name === 'cache.hit'),
    `cold exit ${plainCold.status} rows ${describe(rowsOf(plainCold.stderr, 'plain'))}, warm exit ${plainWarm.status} rows ${describe(rowsOf(plainWarm.stderr, 'plain'))}`
)

// --- the eight standard-library units the gate blocks: named, cold and warm, output unchanged ---

// The function graph each unit's miss names: the declared function that writes the lambda the
// program holds in its graph list that is not one of the unit's. The nested graph's name is the
// generated `__g_N__` of the reading source, so it is matched by shape and not pinned. The third
// column is the rule a unit's module declares, for the two modules the rule-declaration gate
// refuses before the nested-graph gate is reached; their row names that rule and no function
// graph.
const STDLIB_UNITS = [
    ['analysis', 'analysis::ports_of', null],
    ['fs', 'fs::read_lines', null],
    ['optim', 'optim::constant', null],
    ['perf', 'perf::timeit', null],
    ['re', 're::replace', null],
    ['statistics', 'statistics::variance_of', null],
    ['rulesets.transpose', 'rulesets.transpose::batch_norm_train_t__rhs', 'add_t'],
    ['rulesets.vmap', 'rulesets.vmap::vmap_f32', 'vmap_rule_add'],
]

for (const [unit, unitGraph, rule] of STDLIB_UNITS) {
    const dir = path.join(work, `stdlib-${unit}`)
    writeFiles(dir, { main: `import ${unit}\n\nfunc main() sync {\n    println(1)\n}\n` })
    const phaseArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc'), '--time-phases']
    const cold = runIn(dir, phaseArgs)
    const warm = runIn(dir, phaseArgs)
    const coldRows = rowsOf(cold.stderr, unit)
    const warmRows = rowsOf(warm.stderr, unit)
    const coldReason = coldRows.find((row) => !row.detail.includes('no cache file'))
    const warmReason = warmRows.find((row) => !row.detail.includes('no cache file'))
    const coldState = refusalState(cold.stderr, unit, unitGraph, rule)
    const warmState = refusalState(warm.stderr, unit, unitGraph, rule)
    const named =
        rule === null
            ? `${unitGraph} 与嵌套图`
            : `规则声明门（模块声明的规则 '${rule}'，先于嵌套图门）`
    check(
        `${unit}：冷运行输出对，cache 行按名拒绝（${named}），不写容器`,
        cold.status === 0 &&
            cold.stdout === '1\n' &&
            coldState !== null &&
            coldRows.every((row) => row.name === 'cache.miss') &&
            containersOf(dir, unit).length === 0,
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${describe(coldRows)}`
    )
    check(
        `${unit}：热运行同一行按名拒绝（${named}；与冷同，生成图编号随暖趟读回的容器移动）、仍不写容器、输出不变`,
        warm.status === 0 &&
            warm.stdout === '1\n' &&
            warmState === coldState &&
            warmState !== null &&
            warmRows.every((row) => row.name === 'cache.miss') &&
            coldReason !== undefined &&
            warmReason !== undefined &&
            withoutGeneratedNumber(coldReason.detail) === withoutGeneratedNumber(warmReason.detail) &&
            containersOf(dir, unit).length === 0,
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(warmRows)}`
    )

    // The output and the diagnostics do not depend on the cache: a cold run with the cache on, a
    // warm run, and a run with it switched off print the same bytes.
    const plainArgs = ['--cache-root-only', '--cache-dir', path.join(dir, 'cmc2')]
    const plainCold = runIn(dir, plainArgs)
    const plainWarm = runIn(dir, plainArgs)
    const off = runIn(dir, ['--no-cache'])
    check(
        `${unit}：冷、热、关缓存三趟的输出与诊断逐字节同`,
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
