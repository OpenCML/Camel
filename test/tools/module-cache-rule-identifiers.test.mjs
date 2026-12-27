// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A module that declares a generic rule is out of the cache for now (standby): a hit does not
 * register the rule heads, so the writer and the reader both refuse it with the reason "the rule
 * heads are not registered on a hit", and it is compiled from source on every run. Its record
 * carried each rule by the module that declares it, its name in that module, its operand count and
 * the operator head URIs its declaration resolved to -- never by the entry of the rule table of the
 * program that registered it -- and the hit registered the rules again from the same declarations
 * under the numbers this run gives them. The change that files the rule heads on the hit removes
 * the two refusals and restores those checks.
 *
 * Two modules each declare a generic rule that rewrites `x + 0` differently, each exports its rule
 * list as a value (`Rule[]`) and a function holding the redex `x + 0`; the entry program applies
 * each unit's rule to that unit's function. The unit's top-level graph holds its rule by the
 * program's rule-table number, so the record has to name the rule and the hit has to register it
 * again to keep that graph pointing at the rule. One program imports the modules in the order A
 * then B, another in the order B then A. Both programs run with the cache off, then the first
 * writes and the second reads with one shared cache root (`--cache-root-only --cache-dir`), and
 * the first reads once more. Both runs compile the two units from source, refuse them for the rule
 * heads, and print the same bytes as the cache-off runs do in both import orders -- the rule each
 * unit's value refers to is renumbered, and the answer follows the rule.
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
const RULE_HEADS_REFUSAL = 'the rule heads are not registered on a hit'

for (const [label, run, expected, phase] of [
    ['A then B', cold, offAB.stdout, 'cold'],
    ['B then A', warm, offBA.stdout, 'warm'],
    ['A then B again', again, offAB.stdout, 'warm'],
]) {
    const liba = rowsOf(run.stderr, 'liba')
    const libb = rowsOf(run.stderr, 'libb')
    if (phase === 'cold') {
        check(
            `two-rules (${label}): both rule-declaring units compile from source, are refused for the rule heads, and the answer matches the cache off`,
            run.status === 0 &&
                run.stdout === expected &&
                !/RuleInvalid|internal error/.test(run.stderr) &&
                [liba, libb].every(
                    (rows) =>
                        namesOf(rows).includes('gir') &&
                        !namesOf(rows).includes('cache.hit') &&
                        rows.some(
                            (row) =>
                                row.name === 'cache.miss' &&
                                row.detail.includes(RULE_HEADS_REFUSAL)
                        )
                ),
            `exit ${run.status} stdout ${JSON.stringify(run.stdout)}, liba rows ${describe(
                liba
            )}, libb rows ${describe(libb)} stderr ${run.stderr}`
        )
    } else {
        check(
            `two-rules (${label}): both rule-declaring units are refused for the rule heads again and built from source, and the answer matches the cache off`,
            run.status === 0 &&
                run.stdout === expected &&
                !/RuleInvalid|internal error/.test(run.stderr) &&
                [liba, libb].every(
                    (rows) =>
                        namesOf(rows).includes('gir') &&
                        !namesOf(rows).includes('cache.hit') &&
                        rows.some(
                            (row) =>
                                row.name === 'cache.miss' &&
                                row.detail.includes(RULE_HEADS_REFUSAL)
                        )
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
    'two-rules record: no record is written for liba or libb while rule-declaring units are out of the cache',
    recordTextOf(cache, 'liba') === null &&
        recordTextOf(cache, 'libb') === null &&
        libaRules.length === 0 &&
        libbRules.length === 0 &&
        !fs
            .readdirSync(cache)
            .some((one) => (one.startsWith('liba-') || one.startsWith('libb-')) && one.endsWith('.cmc')),
    `cache files ${JSON.stringify(fs.readdirSync(cache))}`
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
