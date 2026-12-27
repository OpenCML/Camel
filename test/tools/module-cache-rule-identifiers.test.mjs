// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A module that declares a generic rule is cached: its record writes each rule by the module that
 * declares it, its name in that module, its operand count and the operator head URIs its
 * declaration resolved to -- never by the entry of the rule table of the program that registered
 * it. The declaration registers each rule, with its head, when the module is declared, so a hit
 * holds the entry without building a body; the rule value names the rule by its module and the
 * name that module declares, and resolves it in the rule table of the program it runs in.
 *
 * Two modules each declare a generic rule that rewrites `x + 0` differently, each exports its rule
 * list as a value (`Rule[]`) and a function holding the redex `x + 0`; the entry program applies
 * each unit's rule to that unit's function. The unit's top-level graph holds a rule value that
 * names its rule by the module and the name the module declares, never by a number of the rule
 * table, so the record names the rule and the hit holds the entry the declaration registered. One
 * program imports the modules in the order A then B, another in the order B then A. Both programs
 * run with the cache off, then the first writes and the second reads with one shared cache root
 * (`--cache-root-only --cache-dir`), and the first reads once more. The cold run compiles both
 * units from source and writes their records; each later run takes both bodies back as hits and
 * prints the same bytes as the cache-off runs do in both import orders -- the rule each unit's
 * value refers to is the one its module declares, and the answer follows the rule.
 *
 * Run with `node test/tools/module-cache-rule-identifiers.test.mjs`. It needs an install (this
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
        `module-cache-rule-identifiers: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-identifiers-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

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

function runOff(dir, entry) {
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

const ruleModule = (name, step) => `import { Rule } from rewrite
import { is_integer } from types

rule ${name}::<T>(x: T) when is_integer::<T>() { x + 0 => x + ${step} }

export let mine: Rule[] = [${name}]

export func redex(x: int) => int {
    return x + 0
}
`

const LIBA = ruleModule('add_one', 1)
const LIBB = ruleModule('add_two', 2)
const ANSWER = '8\n9\n'

const mainOf = (first, second) => `import { rewrite } from rewrite
import ${first}
import ${second}

func main() sync {
    let a = liba::redex->rewrite<liba::mine> !! liba::redex
    println(a(7))
    let b = libb::redex->rewrite<libb::mine> !! libb::redex
    println(b(7))
}
`

const AB = mainOf('liba', 'libb')
const BA = mainOf('libb', 'liba')

const dir = path.join(work, 'two-rules')
writeFiles(dir, { liba: LIBA, libb: LIBB, main_ab: AB, main_ba: BA })
const cache = path.join(dir, 'cmc')

const offAB = runOff(dir, 'main_ab.cml')
const offBA = runOff(dir, 'main_ba.cml')
check(
    'two-rules: the cache-off runs of both import orders print the same bytes',
    offAB.status === 0 &&
        offAB.stdout === ANSWER &&
        offBA.status === 0 &&
        offBA.stdout === ANSWER &&
        offAB.stdout === offBA.stdout,
    `ab exit ${offAB.status} stdout ${JSON.stringify(offAB.stdout)}; ba exit ${offBA.status} stdout ${JSON.stringify(
        offBA.stdout
    )} stderr ${offBA.stderr}`
)

const cold = run(dir, cache, ['--time-phases'], 'main_ab.cml')
const warm = run(dir, cache, ['--time-phases'], 'main_ba.cml')
const again = run(dir, cache, ['--time-phases'], 'main_ab.cml')

for (const [label, run, expected, phase] of [
    ['A then B', cold, offAB.stdout, 'cold'],
    ['B then A', warm, offBA.stdout, 'warm'],
    ['A then B again', again, offAB.stdout, 'warm'],
]) {
    const liba = rowsOf(run.stderr, 'liba')
    const libb = rowsOf(run.stderr, 'libb')
    if (phase === 'cold') {
        check(
            `two-rules (${label}): both rule-declaring units compile from source and write their records, and the answer matches the cache off`,
            run.status === 0 &&
                run.stdout === expected &&
                !/RuleInvalid|internal error/.test(run.stderr) &&
                [liba, libb].every(
                    (rows) =>
                        namesOf(rows).includes('gir') &&
                        !namesOf(rows).includes('cache.hit') &&
                        rows.some(
                            (row) => row.name === 'cache.miss' && row.detail.includes('no cache file')
                        )
                ),
            `exit ${run.status} stdout ${JSON.stringify(run.stdout)}, liba rows ${describe(
                liba
            )}, libb rows ${describe(libb)} stderr ${run.stderr}`
        )
    } else {
        check(
            `two-rules (${label}): both rule-declaring units are read back from their records with no body built, and the answer matches the cache off`,
            run.status === 0 &&
                run.stdout === expected &&
                !/RuleInvalid|internal error/.test(run.stderr) &&
                [liba, libb].every(
                    (rows) => namesOf(rows).includes('cache.hit') && !namesOf(rows).includes('gir')
                ),
            `exit ${run.status} stdout ${JSON.stringify(run.stdout)}, liba rows ${describe(
                liba
            )}, libb rows ${describe(libb)} stderr ${run.stderr}`
        )
    }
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

const libaRules = ruleRowsOfRecord(recordTextOf(cache, 'liba'))
const libbRules = ruleRowsOfRecord(recordTextOf(cache, 'libb'))
check(
    'two-rules record: each record writes its own rule by the module that declares it and the name declared there, with its operand count and the operator URIs of its head',
    libaRules.length === 1 &&
        libbRules.length === 1 &&
        libaRules[0].name === 'add_one' &&
        libbRules[0].name === 'add_two' &&
        libaRules[0].module.length > 0 &&
        libbRules[0].module.length > 0 &&
        libaRules[0].module !== libbRules[0].module &&
        [libaRules[0], libbRules[0]].every(
            (row) =>
                row.head === '+' &&
                row.operatorHead === '1' &&
                row.arity === 2 &&
                row.uriCount >= 1 &&
                row.uris.length === row.uriCount &&
                row.uris.every((uri) => uri.length > 0)
        ),
    `liba rules ${JSON.stringify(libaRules)}, libb rules ${JSON.stringify(libbRules)}, liba record ${JSON.stringify(
        (recordTextOf(cache, 'liba') ?? '').split('\n').filter((line) => line.startsWith('rule '))
    )}`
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
process.stdout.write(`module-cache-rule-identifiers: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
