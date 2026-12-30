// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A rule tag whose argument is a declaration of another unit, under the module cache.
 *
 * The fixture sits under `test/cases/compile/module_cache_rule_tag/`: `rulelib.cml` exports
 * `square_rule` (it returns 10 * dy, the derivative of `scale`'s body would give 2 * x * dy), and
 * `holder.cml` declares `#vjp(square_rule)` on `scale`. The rule reference of `scale`'s graph
 * therefore names a declaration of another unit: the entry program's encode writes it by the
 * environment-table key, so `holder` and `rulelib` are cacheable units and the rule resolves to
 * the loaded `square_rule` graph in a cold run (both units compiled from source), a warm run (both
 * units taken from the cache) and with the cache off.
 *
 * `main.cml` prints the gradient and the value: the gradient is 10.0 (the rule), not 4.0 (the
 * derivative of `scale`'s body), and `used` records that comparison; all three runs print the same
 * line. `facts.cml` reads the declaration facts of `scale` (`declaration_tags`,
 * `declaration_tag_names`, `rule_of`): the `#vjp` rule tag and the ordinary `#noinline` tag of
 * `std`, with `rule_of(scale, 'vjp')` the graph of `square_rule` in the same program. The cached
 * body carries the facts and the load rebuilds them, so the facts are read with the cache off, in
 * the cold run and in the warm run and print the same line in all three.
 *
 * The encoder's own reading of the rule path is logged at info level: for the cache-off and cold
 * runs the entry program writes rule references by name and none by value; on every run (entry
 * program and programs of their own) no rule tag holds a placeholder declaration by value.
 *
 * Run with `node test/tools/module-cache-rule-tag.test.mjs`. It needs an install (this tree's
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
        `module-cache-rule-tag: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_cache_rule_tag')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-tag-'))
const FILES = ['main.cml', 'facts.cml', 'holder.cml', 'rulelib.cml']
const UNITS = ['rulelib', 'holder']
const EXPECTED_MAIN = 'rule_tag_cache g=10.0 v=9.0 used=true\n'
const EXPECTED_FACTS = 'rule_tag_facts tags=1 names=2 ordinary=true rule_name=true rule_vjp=true\n'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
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

/** The cache rows a run recorded for units whose module name is the one given. */
function cacheRowsOf(stderr, unit) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
            (row.detail === unit || row.detail.startsWith(`${unit} `))
    )
}

/**
 * The encoder's rule-reference readings of a run: one row per encode, with whether it is the
 * entry program's encode or a program of its own, and the three counts the encoder logs.
 */
function ruleReferenceRows(stderr) {
    const rows = []
    const pattern =
        /Rule references \((entry|own) program\): (\d+) by name, (\d+) by value, (\d+) by value naming a placeholder declaration/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({
            program: found[1],
            byName: Number(found[2]),
            byValue: Number(found[3]),
            byValuePlaceholder: Number(found[4]),
        })
    }
    return rows
}

for (const backend of ['fvm', 'nvm']) {
    const dir = path.join(work, backend)
    fs.mkdirSync(dir, { recursive: true })
    for (const relative of FILES) {
        const target = path.join(dir, relative)
        fs.mkdirSync(path.dirname(target), { recursive: true })
        fs.copyFileSync(path.join(fixtureDir, relative), target)
    }
    const main = path.join(dir, 'main.cml')
    const facts = path.join(dir, 'facts.cml')
    const runHere = (entry, extra) => {
        const r = spawnSync(camel, [...extra, '-vv', entry, 'std::macro', `std::${backend}`], {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        })
        return {
            status: r.status,
            stdout: (r.stdout || '').replace(/\r\n/g, '\n'),
            stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
        }
    }
    const cacheMain = path.join(dir, 'cmc-main')
    const cacheFacts = path.join(dir, 'cmc-facts')
    const off = runHere(main, ['--no-cache'])
    const offFacts = runHere(facts, ['--no-cache'])
    const cold = runHere(main, ['--cache-root-only', '--cache-dir', cacheMain, '--time-phases'])
    const warm = runHere(main, ['--cache-root-only', '--cache-dir', cacheMain, '--time-phases'])
    const coldFacts = runHere(facts, ['--cache-root-only', '--cache-dir', cacheFacts, '--time-phases'])
    const warmFacts = runHere(facts, ['--cache-root-only', '--cache-dir', cacheFacts, '--time-phases'])
    const label = `${backend}`
    const rowsOf = (run, unit) => cacheRowsOf(run.stderr, unit)
    const unitRows = (run) => UNITS.flatMap((unit) => rowsOf(run, unit))
    const ruleRows = (run) => ruleReferenceRows(run.stderr)
    const entryRows = (run) => ruleRows(run).filter((row) => row.program === 'entry')
    const noRuleGuard = (run) =>
        !run.stderr.includes('rule tag(s) hold a declaration a cache hit left without a body') &&
        !run.stderr.includes('rule tag whose rule') &&
        !ruleRows(run).some((row) => row.byValuePlaceholder !== 0)

    check(
        `${label}: the cache off prints the rule's gradient, the value and that the rule was used`,
        off.status === 0 && off.stdout === EXPECTED_MAIN,
        `exit ${off.status} stdout ${JSON.stringify(off.stdout)}`
    )
    check(
        `${label}: the cache off reads the rule tag, the ordinary tag and the rule graph of square_rule`,
        offFacts.status === 0 && offFacts.stdout === EXPECTED_FACTS,
        `exit ${offFacts.status} stdout ${JSON.stringify(offFacts.stdout)}`
    )
    check(
        `${label}: the cold run prints the same answers and writes both units`,
        cold.status === 0 &&
            cold.stdout === EXPECTED_MAIN &&
            unitRows(cold).filter((row) => row.name === 'cache.miss').length === 2,
        `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)} unit rows ${JSON.stringify(unitRows(cold))}`
    )
    check(
        `${label}: the cold run reads the rule tag, the ordinary tag and the rule graph of square_rule`,
        coldFacts.status === 0 && coldFacts.stdout === EXPECTED_FACTS,
        `exit ${coldFacts.status} stdout ${JSON.stringify(coldFacts.stdout)}`
    )
    check(
        `${label}: the warm run reads the same declaration facts and takes both units from the cache`,
        warmFacts.status === 0 &&
            warmFacts.stdout === EXPECTED_FACTS &&
            unitRows(warmFacts).length === 2 &&
            unitRows(warmFacts).every((row) => row.name === 'cache.hit'),
        `exit ${warmFacts.status} stdout ${JSON.stringify(warmFacts.stdout)} unit rows ${JSON.stringify(unitRows(warmFacts))}`
    )
    check(
        `${label}: the warm facts run refuses no cache entry and prints no cache key mismatch`,
        !warmFacts.stderr.includes('cache entry cannot be loaded') &&
            phaseRows(warmFacts.stderr).every((row) => row.name !== 'cache.keymismatch'),
        `stderr ${JSON.stringify(warmFacts.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
    )
    check(
        `${label}: the warm run prints the same answers and takes both units from the cache`,
        warm.status === 0 &&
            warm.stdout === cold.stdout &&
            unitRows(warm).length === 2 &&
            unitRows(warm).every((row) => row.name === 'cache.hit'),
        `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)} unit rows ${JSON.stringify(unitRows(warm))}`
    )
    check(
        `${label}: the warm run refuses no cache entry and prints no cache key mismatch`,
        !warm.stderr.includes('cache entry cannot be loaded') &&
            phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
        `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
    )
    for (const [name, run] of [
        ['off', off],
        ['cold', cold],
    ]) {
        const entry = entryRows(run)
        check(
            `${label}: the ${name} run's entry program writes rule references by name and none by value`,
            entry.length > 0 &&
                entry.some((row) => row.byName >= 1) &&
                entry.every((row) => row.byValue === 0),
            `rule rows ${JSON.stringify(ruleRows(run))}`
        )
    }
    check(
        `${label}: the warm run's entry program writes no rule reference by value`,
        entryRows(warm).length > 0 && entryRows(warm).every((row) => row.byValue === 0),
        `rule rows ${JSON.stringify(ruleRows(warm))}`
    )
    for (const [name, run] of [
        ['off', off],
        ['cold', cold],
        ['warm', warm],
        ['off facts', offFacts],
        ['cold facts', coldFacts],
        ['warm facts', warmFacts],
    ]) {
        check(
            `${label}: the ${name} run holds no rule tag by a placeholder declaration on any encode path`,
            ruleRows(run).length > 0 &&
                ruleRows(run).every((row) => row.byValuePlaceholder === 0) &&
                noRuleGuard(run),
            `rule rows ${JSON.stringify(ruleRows(run))}`
        )
    }
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-rule-tag: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-rule-tag: ok\n' : 'module-cache-rule-tag: failed\n')
process.exit(failed === 0 ? 0 : 1)
