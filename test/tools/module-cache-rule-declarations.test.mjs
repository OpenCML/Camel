// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A rule is registered from its declaration: the entry of a rule that is instantiated is made when
 * the module is declared, before any body exists, and the rule's value names it by the key of the
 * module and the name the declaration writes -- never by a number of the rule table of the program
 * that built the body. So a unit that declares a rule with `with` parameters is cached like any
 * other unit, and its cached body is the same bytes in every program that reads it.
 *
 * Three measurements:
 *
 * 1. `rules.quant_int8` (the `int8` ruleset's `matmul_int8`, the one cached module of the tree
 *    whose rule declares `with` parameters): the case runs with the cache off, then cold (writes
 *    the record), then hot (reads it back), on both back ends. The three outputs are the same
 *    bytes and the hot run reads the ruleset's unit back with no body built.
 * 2. A module declaring a rule of every kind (plain, `with` parameters, type parameter, a spelling
 *    that names several operators, a value condition): the same program runs cold and hot, prints
 *    each rule's fields and the answer each rule gives, and the record's rule rows are checked.
 *    Cold and hot print the same bytes, and the hit reads the module back with no body built.
 * 3. A body whose `__rule_generic` maker passes a number of the rule table is carried like any
 *    other body: the writer writes the unit, the warm run reads it back with no graph built, and
 *    the answer is what the cache-off and the cold run print.
 *
 * Run with `node test/tools/module-cache-rule-declarations.test.mjs`. It needs an install (this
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
        `module-cache-rule-declarations: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-declarations-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

function target(dir, entry) {
    return path.isAbsolute(entry) ? entry : path.join(dir, entry)
}

function run(dir, cache, extraArgs, entry, backend = 'std::nvm') {
    return spawnSync(
        camel,
        ['--cache-root-only', '--cache-dir', cache, ...extraArgs, target(dir, entry), backend],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
}

function runOff(dir, entry, backend = 'std::nvm', extraArgs = []) {
    return spawnSync(camel, ['--no-cache', target(dir, entry), ...extraArgs, backend], {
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

/** The record text of the one container a run wrote for a unit under the cache root. */
function recordTextOf(cacheDir, unit) {
    const names = fs.existsSync(cacheDir)
        ? fs.readdirSync(cacheDir).filter((one) => one.startsWith(`${unit}-`) && one.endsWith('.cmc'))
        : []
    if (names.length !== 1) return null
    const text = fs.readFileSync(path.join(cacheDir, names[0]), 'latin1')
    const headerEnd = text.indexOf('\n\n')
    const fields = {}
    for (const line of text.slice(0, headerEnd).split('\n')) {
        if (!line || line.startsWith('CAMELCMC ')) continue
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    return text.slice(headerEnd + 2, headerEnd + 2 + Number(fields.record ?? 0))
}

/** The rule rows of a record, each with its text fields decoded and its count fields as numbers. */
function ruleRowsOfRecord(text) {
    const decode = (token) => (token === '-' ? '' : Buffer.from(token, 'hex').toString('utf8'))
    return (text ?? '')
        .split('\n')
        .filter((line) => line.startsWith('rule '))
        .map((line) => {
            const [, module, name, head, operatorHead, arity, uriCount, ...uris] = line.split(' ')
            return {
                module: decode(module),
                name: decode(name),
                head: decode(head),
                operatorHead,
                arity: Number(arity),
                uriCount: Number(uriCount),
                uris: uris.map(decode),
            }
        })
}

// ---- 1. The ruleset with a `with`-parameter rule: cold and hot, both back ends ----

const quantDir = path.join(work, 'quant')
const quantCase = path.join(repoRoot, 'test', 'cases', 'modules', 'rules', 'quant_int8.cml')
fs.mkdirSync(quantDir, { recursive: true })

function runQuant(cache, extraArgs, backend) {
    return spawnSync(
        camel,
        [
            '--cache-root-only',
            '--cache-dir',
            cache,
            ...extraArgs,
            quantCase,
            '--arg',
            'tol=0.05',
            backend,
        ],
        { cwd: quantDir, encoding: 'utf-8', env: { ...process.env, CAMEL_HOME: home }, timeout: 180000 }
    )
}

for (const backend of ['std::nvm', 'std::fvm']) {
    const cache = path.join(quantDir, `cmc-${backend.replace('::', '-')}`)
    const off = runOff(quantDir, quantCase, backend, ['--arg', 'tol=0.05'])
    const cold = runQuant(cache, ['--time-phases'], backend)
    const hot = runQuant(cache, ['--time-phases'], backend)
    const same =
        off.status === 0 &&
        cold.status === 0 &&
        hot.status === 0 &&
        cold.stdout === off.stdout &&
        hot.stdout === off.stdout &&
        !/RuleInvalid|internal error/.test(hot.stderr)
    const coldRows = rowsOf(cold.stderr, 'rulesets.int8')
    const hotRows = rowsOf(hot.stderr, 'rulesets.int8')
    check(
        `quant (${
            backend === 'std::nvm' ? 'nvm' : 'fvm'
        }) cold and hot: the ruleset's rule is registered from its declaration on both runs (no RuleInvalid) and the answer matches the cache-off run`,
        same && off.stdout.includes('matmul_int8 verdict=PASS') && off.stdout.includes('rewrites=1'),
        `off exit ${off.status} stdout ${JSON.stringify(off.stdout)}; cold exit ${
            cold.status
        } stdout ${JSON.stringify(cold.stdout)}; hot exit ${hot.status} stdout ${JSON.stringify(
            hot.stdout
        )} stderr ${hot.stderr}`
    )
    check(
        `quant (${backend === 'std::nvm' ? 'nvm' : 'fvm'}) cold: the ruleset's unit compiles from source and writes its record; hot: it is read back with no body built`,
        namesOf(coldRows).includes('gir') &&
            !namesOf(coldRows).includes('cache.hit') &&
            namesOf(hotRows).includes('cache.hit') &&
            !namesOf(hotRows).includes('gir'),
        `cold rows ${describe(coldRows)}, hot rows ${describe(hotRows)}`
    )
}

// ---- 2. A module declaring a rule of every kind: cold and hot print the same fields ----

const kindsModule = `import { Rule } from rewrite
import { is_integer } from types
import { is_constant } from graph

export rule plain_add_one(x: int) { x + 0 => x + 1 }

export rule typed_add_ten::<T>(x: T) when is_integer::<T>() { x + 0 => x + 10 }

with <step: int = 2> export rule stepped_add::<T>(x: T) when step > 0 { x + 0 => x + step }

export rule mul_one_shift::<T>(x: T) when is_integer::<T>() { x * 1 => x + 100 }

export rule add_zero_const(x: int, y: int) when is_constant(y) { x + y => x }

export let kinds: Rule[] = [
    plain_add_one,
    typed_add_ten,
    stepped_add,
    stepped_add<3>,
    mul_one_shift,
    add_zero_const
]

export func redex_add(x: int) => int {
    return x + 0
}

export func redex_mul(x: int) => int {
    return x * 1
}
`

const kindsMain = `import { Rule, rewrite, rule_name, rule_two_way, rule_needs, rule_consts } from rewrite
import libkinds

func describe(r: Rule) => string {
    return \`\${rule_name(r)} two_way=\${rule_two_way(r)} needs=\${rule_needs(r)} consts=\${rule_consts(r)}\`
}

func main() sync {
    let ks = libkinds::kinds
    println(describe(ks[0]))
    println(describe(ks[1]))
    println(describe(ks[2]))
    println(describe(ks[3]))
    println(describe(ks[4]))
    println(describe(ks[5]))
    let plain = libkinds::redex_add->rewrite<[libkinds::plain_add_one]> !! libkinds::redex_add
    println(\`plain=\${plain(7)}\`)
    let typed = libkinds::redex_add->rewrite<[libkinds::typed_add_ten]> !! libkinds::redex_add
    println(\`typed=\${typed(7)}\`)
    let stepped = libkinds::redex_add->rewrite<[libkinds::stepped_add]> !! libkinds::redex_add
    println(\`stepped=\${stepped(7)}\`)
    let stepped3 = libkinds::redex_add->rewrite<[libkinds::stepped_add<3>]> !! libkinds::redex_add
    println(\`stepped3=\${stepped3(7)}\`)
    let mul = libkinds::redex_mul->rewrite<[libkinds::mul_one_shift]> !! libkinds::redex_mul
    println(\`mul=\${mul(7)}\`)
    let cond = libkinds::redex_add->rewrite<[libkinds::add_zero_const]> !! libkinds::redex_add
    println(\`cond=\${cond(7)}\`)
}
`

const kindsDir = path.join(work, 'kinds')
writeFiles(kindsDir, { libkinds: kindsModule, main: kindsMain })
const kindsCache = path.join(kindsDir, 'cmc')

const kindsOff = runOff(kindsDir, 'main.cml')
const kindsCold = run(kindsDir, kindsCache, ['--time-phases'], 'main.cml')
const kindsHot = run(kindsDir, kindsCache, ['--time-phases'], 'main.cml')

const kindsColdRows = rowsOf(kindsCold.stderr, 'libkinds')
const kindsHotRows = rowsOf(kindsHot.stderr, 'libkinds')

check(
    'kinds (cold and hot): the same program prints the same fields and the same answer cold as hot and as with the cache off',
    kindsOff.status === 0 &&
        kindsCold.status === 0 &&
        kindsHot.status === 0 &&
        kindsOff.stdout === kindsCold.stdout &&
        kindsCold.stdout === kindsHot.stdout &&
        !/RuleInvalid|internal error/.test(kindsCold.stderr) &&
        !/RuleInvalid|internal error/.test(kindsHot.stderr),
    `off exit ${kindsOff.status} stdout ${JSON.stringify(kindsOff.stdout)}; cold exit ${
        kindsCold.status
    } stdout ${JSON.stringify(kindsCold.stdout)}; hot exit ${kindsHot.status} stdout ${JSON.stringify(
        kindsHot.stdout
    )} stderr ${kindsHot.stderr}`
)

check(
    'kinds (cold and hot): the module compiles from source cold and is read back with no body built hot',
    namesOf(kindsColdRows).includes('gir') &&
        !namesOf(kindsColdRows).includes('cache.hit') &&
        namesOf(kindsHotRows).includes('cache.hit') &&
        !namesOf(kindsHotRows).includes('gir'),
    `cold rows ${describe(kindsColdRows)}, hot rows ${describe(kindsHotRows)}`
)

const EXPECTED_KINDS_OUTPUT = [
    'plain_add_one two_way=false needs=0 consts=0',
    'typed_add_ten two_way=false needs=0 consts=0',
    'stepped_add two_way=false needs=0 consts=0',
    'stepped_add two_way=false needs=0 consts=0',
    'mul_one_shift two_way=false needs=0 consts=0',
    'add_zero_const two_way=false needs=0 consts=0',
    'plain=8',
    'typed=17',
    'stepped=9',
    'stepped3=10',
    'mul=107',
    'cond=7',
    '',
].join('\n')

check(
    'kinds: every rule kind fires as its declaration says (plain, type parameter, `with` parameter bound two ways, a spelling over several operators, a value condition)',
    kindsOff.stdout === EXPECTED_KINDS_OUTPUT,
    `stdout ${JSON.stringify(kindsOff.stdout)}`
)

const kindsRules = ruleRowsOfRecord(recordTextOf(kindsCache, 'libkinds'))
const byName = new Map(kindsRules.map((row) => [row.name, row]))
check(
    'kinds record: the module writes one working row per declared rule, each by its module, name, head, operand count and operator URIs',
    kindsRules.length === 5 &&
        ['plain_add_one', 'typed_add_ten', 'stepped_add', 'mul_one_shift', 'add_zero_const'].every(
            (name) => byName.has(name)
        ) &&
        kindsRules.every(
            (row) =>
                row.module.length > 0 &&
                row.operatorHead === '1' &&
                row.arity === 2 &&
                row.uriCount >= 1 &&
                row.uris.length === row.uriCount &&
                row.uris.every((uri) => uri.length > 0)
        ) &&
        ['plain_add_one', 'typed_add_ten', 'stepped_add', 'add_zero_const'].every(
            (name) => byName.get(name)?.head === '+'
        ) &&
        byName.get('mul_one_shift')?.head === '*',
    `libkinds rules ${JSON.stringify(kindsRules)}`
)

// ---- 3. A rule its body makes is carried with the unit like any other body ----

const badModule = `import { Rule, __rule_generic, rule_name } from rewrite

export func forged() => Rule {
    return __rule_generic('forged_add', false, 0, 0, 7)
}

export func answer() => string {
    return rule_name(forged())
}
`

const badMain = `import libbad

func main() sync {
    println(libbad::answer())
}
`

const badDir = path.join(work, 'bad')
writeFiles(badDir, { libbad: badModule, main: badMain })
const badCache = path.join(badDir, 'cmc')
const badOff = runOff(badDir, 'main.cml')
const badCold = run(badDir, badCache, ['--time-phases'], 'main.cml')
const badWarm = run(badDir, badCache, ['--time-phases'], 'main.cml')
const badColdRows = rowsOf(badCold.stderr, 'libbad')
const badWarmRows = rowsOf(badWarm.stderr, 'libbad')

check(
    'a rule its body makes: the unit is written and read back like any other, and the answer is the same with the cache off, cold and warm',
    badOff.status === 0 &&
        badOff.stdout === 'forged_add\n' &&
        badCold.status === 0 &&
        badCold.stdout === badOff.stdout &&
        badWarm.status === 0 &&
        badWarm.stdout === badOff.stdout &&
        namesOf(badColdRows).includes('cache.miss') &&
        !namesOf(badColdRows).includes('cache.hit') &&
        namesOf(badWarmRows).includes('cache.hit') &&
        !namesOf(badWarmRows).includes('gir') &&
        !/internal error/.test(badWarm.stderr),
    `off exit ${badOff.status} stdout ${JSON.stringify(badOff.stdout)}; cold exit ${
        badCold.status
    } stdout ${JSON.stringify(badCold.stdout)}, rows ${describe(badColdRows)}; warm exit ${
        badWarm.status
    } stdout ${JSON.stringify(badWarm.stdout)}, rows ${describe(badWarmRows)} stderr ${badWarm.stderr}`
)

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
process.stdout.write(`module-cache-rule-declarations: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
