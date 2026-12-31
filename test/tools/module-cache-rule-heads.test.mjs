// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two directories hold a module named `lib`, each declaring a rule of its own: `a/lib.cml` declares
 * `probe_rule_a` over its own function `fa_own`, `b/lib.cml` declares `probe_rule_b` over `fb_own`.
 * Each `one` unit imports the `lib` beside it and reports what that module's function makes. The
 * rule heads one `lib` declares are that module's: a head pool keyed by the module's name hands a
 * later `lib` the earlier `lib`'s rule as well, so the later unit's cache record would list the
 * other module's rule (under its own module key), and a hit check would judge the unit by rules
 * its module never declared.
 *
 * The fixture sits under `test/cases/compile/module_cache_rule_heads/` and is copied to a scratch
 * directory: a cold run on a fresh cache writes both `lib` containers, each record listing exactly
 * the one rule its module declares under that module's identity as the record's unit names it;
 * a warm run on the same cache hits both `lib` units and both `one` units without a refused entry
 * and prints the same report; a run with the cache off prints it too.
 *
 * Run with `node test/tools/module-cache-rule-heads.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing and a check that answers nothing must not read as a pass.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseRecord, readContainer } from './unit-cache-record.mjs'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-rule-heads: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'module_cache_rule_heads')
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-heads-'))
for (const relative of ['main.cml', 'a/lib.cml', 'a/one.cml', 'b/lib.cml', 'b/one.cml']) {
    const target = path.join(work, relative)
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.copyFileSync(path.join(fixtureDir, relative), target)
}
const cacheDir = path.join(work, '__cache__')
const want = ['21', '40'].join('\n')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

/** One run of the fixture entry under the given arguments, its streams trimmed to LF lines. */
function run(extra) {
    const r = spawnSync(camel, [...extra, path.join(work, 'main.cml'), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n')
    return { status: r.status, stdout, stderr }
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

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

/** The cache rows a run recorded for the modules named `lib`: both units share the detail text. */
function libCacheRows(stderr) {
    return phaseRows(stderr).filter(
        (row) =>
            (row.name === 'cache.hit' || row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
            (row.detail === 'lib' || row.detail.startsWith('lib '))
    )
}

/** The containers a run wrote for units of one stem under the cache root. */
function containersOf(dir, stem) {
    if (!fs.existsSync(dir)) return []
    return fs.readdirSync(dir).filter((name) => name.startsWith(`${stem}-`) && name.endsWith('.cmc'))
}

/**
 * The unit a container names and its rule rows: the record's `unit` field, and each rule's module
 * key, rule name and head, read the way the reader reads them.
 */
function readRecord(dir, fileName) {
    const record = parseRecord(readContainer(fs.readFileSync(path.join(dir, fileName))).record)
    return {
        unit: record.unit,
        rules: record.rules.map(({ module, name, head }) => ({ module, name, head })),
    }
}

function describeRules(record) {
    return `${record.unit} -> ${record.rules.map((r) => `${r.name}@${r.module}/${r.head}`).join(', ') || 'no rule'}`
}

/**
 * The declaration rows a container's record carries, as the run wrote them: the declared
 * interface's declarations section, each row one length-prefixed text without its `decl names=`
 * prefix (the same read the pending-row checks use).
 */
function rowsOfContainer(dir, fileName) {
    const bytes = parseRecord(readContainer(fs.readFileSync(path.join(dir, fileName))).record)
        .declaredInterface
    const at = bytes.indexOf('CAMELCMD')
    if (at < 0) return null
    const count = bytes.readUInt32LE(at + 8 + 4)
    const rows = []
    let pos = at + 8 + 4 + 4
    for (let i = 0; i < count; i += 1) {
        const length = bytes.readUInt32LE(pos)
        pos += 4
        rows.push(bytes.subarray(pos, pos + length).toString('latin1').replace(/^decl names=/, ''))
        pos += length
    }
    return rows
}

// `--cache-root-only` keeps every container under the scratch cache, so the cache directory is the
// whole cache the run can read.
const cold = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases'])
const coldLib = libCacheRows(cold.stderr)
const coldLibFiles = containersOf(cacheDir, 'lib')
const coldOneFiles = containersOf(cacheDir, 'one')
const coldRecords = coldLibFiles.map((name) => ({ file: name, ...readRecord(cacheDir, name) }))
const coldOneA = rowsOf(cold.stderr, 'a.one')
const coldOneB = rowsOf(cold.stderr, 'b.one')
const recordOf = (suffix) => coldRecords.find((record) => record.unit.endsWith(suffix))

check(
    'cold: the program prints its two reports from source',
    cold.status === 0 && cold.stdout === want,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)
check(
    'cold: both `lib` units are named as misses, not hits, and both containers are written',
    coldLib.length === 2 &&
        coldLib.every((row) => row.name === 'cache.miss') &&
        coldLibFiles.length === 2 &&
        coldOneFiles.length === 2,
    `rows ${JSON.stringify(coldLib)}, lib containers ${JSON.stringify(coldLibFiles)}, one containers ${JSON.stringify(coldOneFiles)}`
)
check(
    'cold: both `one` units are named as misses, not hits',
    coldOneA.length > 0 &&
        coldOneB.length > 0 &&
        ![coldOneA, coldOneB].some((rows) => rows.some((row) => row.name === 'cache.hit')),
    `a.one ${JSON.stringify(coldOneA)}, b.one ${JSON.stringify(coldOneB)}`
)

const recordA = recordOf('/a/lib.cml')
const recordB = recordOf('/b/lib.cml')
check(
    'cold: each `lib` record lists only the rule that `lib` declares, under that `lib` identity',
    recordA !== undefined &&
        recordB !== undefined &&
        recordA.rules.length === 1 &&
        recordA.rules[0].name === 'probe_rule_a' &&
        recordA.rules[0].head === 'fa_own' &&
        recordA.rules[0].module === recordA.unit &&
        recordB.rules.length === 1 &&
        recordB.rules[0].name === 'probe_rule_b' &&
        recordB.rules[0].head === 'fb_own' &&
        recordB.rules[0].module === recordB.unit,
    coldRecords.map(describeRules).join('; ')
)

// The rows state the rule a declaration belongs to and the side a generated row is: the rule row
// and the side rows its declaration generated say `rule=<name>`, and each side row says which
// side it is (`lhs`, `rhs`, `when`). The pending lookup reads a rule declaration whole from these
// fields and its shared span, without scanning any row's text.
const coldLibRows = coldRecords.map((record) => ({
    unit: record.unit,
    rows: rowsOfContainer(cacheDir, record.file),
}))
const ruleRowsOf = (lib, base) => {
    const rows = coldLibRows.find((one) => one.unit.endsWith(`/${lib}/lib.cml`))?.rows ?? null
    if (rows === null) return null
    const at = (name) => rows.find((row) => row.startsWith(`${name} `)) ?? ''
    return {
        rule: at(base),
        lhs: at(`${base}__lhs`),
        rhs: at(`${base}__rhs`),
    }
}
const rowsA = ruleRowsOf('a', 'probe_rule_a')
const rowsB = ruleRowsOf('b', 'probe_rule_b')
check(
    'cold: each `lib` record states its rule and its generated sides in its declaration rows',
    rowsA !== null &&
        rowsB !== null &&
        [
            [rowsA, 'probe_rule_a'],
            [rowsB, 'probe_rule_b'],
        ].every(
            ([rows, base]) =>
                rows.rule.includes(` rule=${base}`) &&
                rows.lhs.includes(` rule=${base}`) &&
                rows.lhs.includes(' side=lhs') &&
                rows.rhs.includes(` rule=${base}`) &&
                rows.rhs.includes(' side=rhs')
        ),
    JSON.stringify({ a: rowsA, b: rowsB })
)

// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['--cache-root-only', '--cache-dir', cacheDir, '--time-phases', '-v'])
const warmLib = libCacheRows(warm.stderr)
const warmOneA = rowsOf(warm.stderr, 'a.one')
const warmOneB = rowsOf(warm.stderr, 'b.one')

check(
    'warm: the program prints the same report from the cache',
    warm.status === 0 && warm.stdout === want && warm.stdout === cold.stdout,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'warm: both `lib` units are taken from the cache and neither misses',
    warmLib.length === 2 && warmLib.every((row) => row.name === 'cache.hit'),
    `rows ${JSON.stringify(warmLib)}`
)
check(
    'warm: both `one` units are taken from the cache and neither misses',
    [warmOneA, warmOneB].every(
        (rows) =>
            rows.some((row) => row.name === 'cache.hit') &&
            !rows.some((row) => row.name === 'cache.miss' || row.name === 'cache.keymismatch')
    ),
    `a.one ${JSON.stringify(warmOneA)}, b.one ${JSON.stringify(warmOneB)}`
)
check(
    'warm: no cache entry of the program was refused and recompiled from source',
    !warm.stderr.includes('cache entry cannot be loaded') &&
        phaseRows(warm.stderr).every((row) => row.name !== 'cache.keymismatch'),
    `stderr ${JSON.stringify(warm.stderr.split('\n').filter((line) => line.trim() !== '').slice(-4))}`
)
const warmRecords = containersOf(cacheDir, 'lib').map((name) => readRecord(cacheDir, name))
check(
    'warm: each `lib` record still lists only its own rule, under its own identity',
    warmRecords.length === 2 &&
        warmRecords.some(
            (record) =>
                record.unit.endsWith('/a/lib.cml') &&
                record.rules.length === 1 &&
                record.rules[0].name === 'probe_rule_a' &&
                record.rules[0].module === record.unit
        ) &&
        warmRecords.some(
            (record) =>
                record.unit.endsWith('/b/lib.cml') &&
                record.rules.length === 1 &&
                record.rules[0].name === 'probe_rule_b' &&
                record.rules[0].module === record.unit
        ),
    warmRecords.map(describeRules).join('; ')
)

const off = run(['--no-cache'])
check(
    'cache off: the program prints the same report as the cold and warm runs',
    off.status === 0 && off.stdout === want && off.stdout === cold.stdout,
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`module-cache-rule-heads: ${checks.length} checks, ${failed} failed\n`)
process.stdout.write(failed === 0 ? 'module-cache-rule-heads: ok\n' : 'module-cache-rule-heads: failed\n')
process.exit(failed === 0 ? 0 : 1)
