#!/usr/bin/env node
/**
 * Two libraries, each declaring only a rule: one with a `const` parameter, one with a `with`
 * parameter. A program names both rules in `Match` records and reads the fields those records
 * hold. One process writes the libraries' containers; the next resolves both `Match` records from
 * the shapes the records carry, hits both libraries, prints the same answer, and leaves each
 * container as the bytes the cold run wrote.
 *
 * The record's declaration row for a rule is not a fact row: a value rule (plain or `const`) is
 * `kind=value load=0`, and a `with` rule is `kind=function load=0`. Its rule identity is filed
 * separately, and its shape travels in the record from version 3 on. The test locks both down:
 * the limitation (the row is still pending) and the guarantee (`Match<rule>` answers from the
 * record's shape).
 *
 * Usage: node rule_shape_record.mjs --camel <camel>
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')

function usage(message) {
    process.stderr.write(`rule_shape_record.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) }

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-shape-'))
for (const name of ['const_lib.cml', 'with_lib.cml', 'main.cml']) {
    fs.copyFileSync(path.join(HERE, name), path.join(work, name))
}
const program = path.join(work, 'main.cml')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}
function tail(text, limit = 500) {
    const trimmed = String(text).trim()
    return trimmed.length > limit ? `...${trimmed.slice(-limit)}` : trimmed
}
function run(cacheDir, extra, passes = ['std::nvm']) {
    const proc = spawnSync(
        CAMEL,
        ['--cache-root-only', '--cache-dir', cacheDir, ...extra, program, ...passes],
        { cwd: work, encoding: 'utf8', env, timeout: 180000 },
    )
    return { status: proc.status, stdout: proc.stdout ?? '', stderr: proc.stderr ?? '' }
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
/** The cache rows a run records for a unit: `cache.<outcome>`, unit and detail. */
const CACHE_OUTCOMES = new Set([
    'cache.hit',
    'cache.recordonly',
    'cache.disabled',
    'cache.miss',
    'cache.unreadable',
    'cache.badmagic',
    'cache.badversion',
    'cache.keymismatch',
    'cache.keyunavailable',
    'cache.badrecord',
])
function libRows(stderr, unit) {
    return phaseRows(stderr).filter(
        (row) =>
            CACHE_OUTCOMES.has(row.name) &&
            (row.detail === unit || row.detail.startsWith(`${unit} `)),
    )
}
function libContainers(cacheDir) {
    const entries = {}
    if (!fs.existsSync(cacheDir)) return entries
    for (const name of fs.readdirSync(cacheDir).sort()) {
        for (const unit of ['const_lib', 'with_lib']) {
            if (name.startsWith(`${unit}-`) && name.endsWith('.cmc')) {
                entries[unit] = fs.readFileSync(path.join(cacheDir, name))
            }
        }
    }
    return entries
}
function catalogueRow(bytes, name) {
    const latin = bytes.toString('latin1')
    const rows = latin.match(/decl names=[\x20-\x7e]+/g) ?? []
    return rows.find((row) => row.startsWith(`decl names=${name} `) || row.startsWith(`decl names=${name},`)) ?? ''
}
function recordOf(bytes) {
    return parseRecord(readContainer(bytes).record)
}
const failureLines = (stderr) =>
    stderr
        .split('\n')
        .filter((line) => /no rule named|error|Error|cache entry cannot be loaded|does not declare/.test(line))
        .slice(0, 6)

const cacheDir = path.join(work, '__cache__')
const cold = run(cacheDir, ['--time-phases'])
const coldBytes = libContainers(cacheDir)
const coldRows = {
    const_lib: libRows(cold.stderr, 'const_lib'),
    with_lib: libRows(cold.stderr, 'with_lib'),
}
check(
    'cold: both libraries compile from their source, print the answer and write a container',
    cold.status === 0 && cold.stdout === '1\n' && failureLines(cold.stderr).length === 0 &&
        coldBytes.const_lib !== undefined && coldBytes.with_lib !== undefined &&
        coldRows.const_lib.some((row) => row.name === 'cache.miss') &&
        coldRows.with_lib.some((row) => row.name === 'cache.miss'),
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, lines ${JSON.stringify(failureLines(cold.stderr))}, rows ${JSON.stringify(coldRows)}`,
)

// ---- the cold records: the rule row stays pending, the shape is carried -------------------------
const constRecord = recordOf(coldBytes.const_lib)
const withRecord = recordOf(coldBytes.with_lib)
const constShape = constRecord.shapes?.find((shape) => shape.name === 'add_const')
const withShape = withRecord.shapes?.find((shape) => shape.name === 'add_scaled')
const constFields = constShape?.fields ?? []
const withFields = withShape?.fields ?? []
check(
    'cold: the const rule is recorded as a value row with load=0 and a separate rule row',
    catalogueRow(coldBytes.const_lib, 'add_const').includes('kind=value') &&
        catalogueRow(coldBytes.const_lib, 'add_const').includes('load=0') &&
        catalogueRow(coldBytes.const_lib, 'add_const').includes('rule=add_const') &&
        (constRecord.rules ?? []).some((rule) => rule.name === 'add_const'),
    `rows ${JSON.stringify((constRecord.rules ?? []).map((rule) => rule.name))}, row ${JSON.stringify(catalogueRow(coldBytes.const_lib, 'add_const'))}`,
)
check(
    'cold: the with rule is recorded as a function row with load=0 and a separate rule row',
    catalogueRow(coldBytes.with_lib, 'add_scaled').includes('kind=function') &&
        catalogueRow(coldBytes.with_lib, 'add_scaled').includes('load=0') &&
        catalogueRow(coldBytes.with_lib, 'add_scaled').includes('rule=add_scaled') &&
        (withRecord.rules ?? []).some((rule) => rule.name === 'add_scaled'),
    `rows ${JSON.stringify((withRecord.rules ?? []).map((rule) => rule.name))}, row ${JSON.stringify(catalogueRow(coldBytes.with_lib, 'add_scaled'))}`,
)
check(
    'cold: the const rule shape carries x and k, and the with rule shape carries x only',
    constRecord.shapes?.length === 1 && withRecord.shapes?.length === 1 &&
        constShape?.name === 'add_const' && withShape?.name === 'add_scaled' &&
        constFields.map((field) => field.name).join(',') === 'x,k' &&
        constFields.map((field) => field.kind).join(',') === '0,1' &&
        (constFields.find((field) => field.name === 'k')?.type ?? '').length > 0 &&
        withFields.map((field) => field.name).join(',') === 'x' &&
        withFields.map((field) => field.kind).join(',') === '0',
    `const shapes ${JSON.stringify(constRecord.shapes)}, with shapes ${JSON.stringify(withRecord.shapes)}`,
)

// ---- warm: the next process answers both Match records from the records' shapes ----------------
const warm = run(cacheDir, ['--time-phases', '-vv'])
const warmBytes = libContainers(cacheDir)
const warmRows = {
    const_lib: libRows(warm.stderr, 'const_lib'),
    with_lib: libRows(warm.stderr, 'with_lib'),
}
check(
    'warm: both Match records resolve and the program prints the answer with no refusal',
    warm.status === 0 && warm.stdout === '1\n' && failureLines(warm.stderr).length === 0,
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, lines ${JSON.stringify(failureLines(warm.stderr))}, rows ${JSON.stringify(warmRows)}`,
)
check(
    'warm: both libraries are hits and each container is the bytes the cold run wrote',
    warm.status === 0 &&
        warmRows.const_lib.length > 0 &&
        warmRows.with_lib.length > 0 &&
        warmRows.const_lib.every((row) => row.name === 'cache.hit') &&
        warmRows.with_lib.every((row) => row.name === 'cache.hit') &&
        warmBytes.const_lib !== undefined && warmBytes.with_lib !== undefined &&
        coldBytes.const_lib.equals(warmBytes.const_lib) &&
        coldBytes.with_lib.equals(warmBytes.with_lib),
    `rows ${JSON.stringify(warmRows)}, cold ${coldBytes.const_lib?.length}/${coldBytes.with_lib?.length}, warm ${warmBytes.const_lib?.length}/${warmBytes.with_lib?.length}`,
)

// ---- four back ends: each reads the same records and prints the same answer ---------------------
const backendRuns = ['std::nvm', 'std::fvm', 'std::jit', 'std::prl'].map((backend) => {
    const out = run(cacheDir, ['--time-phases', '-vv'], [backend])
    const rows = {
        const_lib: libRows(out.stderr, 'const_lib'),
        with_lib: libRows(out.stderr, 'with_lib'),
    }
    return {
        backend,
        out,
        rows,
        holds:
            out.status === 0 && out.stdout === '1\n' && failureLines(out.stderr).length === 0 &&
            rows.const_lib.length > 0 && rows.with_lib.length > 0 &&
            rows.const_lib.every((row) => row.name === 'cache.hit') &&
            rows.with_lib.every((row) => row.name === 'cache.hit'),
    }
})
check(
    'four back ends: nvm, fvm, jit and prl each resolve both Match records and print the answer',
    backendRuns.every((entry) => entry.holds),
    JSON.stringify(backendRuns.map((entry) => ({
        backend: entry.backend,
        exit: entry.out.status,
        stdout: entry.out.stdout,
        lines: failureLines(entry.out.stderr),
        rows: entry.rows,
    }))),
)

// ---- cache off: the program still prints the same answer ---------------------------------------
const off = run(cacheDir, ['--no-cache'])
check(
    'cache off: the program prints the same answer',
    off.status === 0 && off.stdout === '1\n',
    `exit ${off.status}, stdout ${JSON.stringify(off.stdout)}`,
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const entry of checks) {
    if (!entry.holds) failed += 1
    process.stdout.write(`${entry.holds ? 'ok  ' : 'FAIL'}  ${entry.name}${entry.holds ? '' : `\n      ${entry.detail}`}\n`)
}
process.stdout.write(`module-cache-rule-shape-record: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
