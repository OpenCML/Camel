// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A module that declares a generic rule is neither written to nor read from the cache: the rule
 * identifiers its body carries name entries of the rule table of the program that registered
 * them, and another program numbers its rules otherwise.
 *
 * Two modules each declare a generic rule that rewrites `x + 0` differently, and each exports a
 * function that applies its own rule. One program imports them in the order A then B, another in
 * the order B then A. Both programs run with the cache off, then the first writes and the second
 * reads with one shared cache root (`--cache-root-only --cache-dir`). Each run compiles both
 * units from source, the rule it names was not read from a container, and the cache-off runs,
 * the first run and the second run print the same bytes in both import orders.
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

const ruleModule = (name, step) => `import { rewrite } from rewrite
import { is_integer } from types

rule ${name}::<T>(x: T) when is_integer::<T>() { x + 0 => x + ${step} }

func redex(x: int) => int {
    return x + 0
}

export func run() => int {
    let g = redex->rewrite<[${name}]> !! redex
    return g(7)
}
`

const LIBA = ruleModule('add_one', 1)
const LIBB = ruleModule('add_two', 2)
const ANSWER = '8\n9\n'

const mainOf = (first, second) => `import ${first}
import ${second}

func main() sync {
    println(liba::run())
    println(libb::run())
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

for (const [label, run, expected] of [
    ['A then B', cold, offAB.stdout],
    ['B then A', warm, offBA.stdout],
    ['A then B again', again, offAB.stdout],
]) {
    const liba = rowsOf(run.stderr, 'liba')
    const libb = rowsOf(run.stderr, 'libb')
    check(
        `two-rules (${label}): both rule-declaring units compile from source, no hit, and the answer matches the cache off`,
        run.status === 0 &&
            run.stdout === expected &&
            !/RuleInvalid|internal error/.test(run.stderr) &&
            [liba, libb].every((rows) => namesOf(rows).includes('gir') && !namesOf(rows).includes('cache.hit')),
        `exit ${run.status} stdout ${JSON.stringify(run.stdout)}, liba rows ${describe(
            liba
        )}, libb rows ${describe(libb)} stderr ${run.stderr}`
    )
    check(
        `two-rules (${label}): each refusal names the rule the unit declares`,
        liba.some((row) => row.name === 'cache.miss' && row.detail.includes("rule 'add_one'")) &&
            libb.some((row) => row.name === 'cache.miss' && row.detail.includes("rule 'add_two'")),
        `liba rows ${describe(liba)}, libb rows ${describe(libb)}`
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
process.stdout.write(`module-cache-rule-identifiers: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
