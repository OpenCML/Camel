// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit whose declaration rows state their facts is declared from those facts: the cold run
 * writes rows holding a function's signature entry, a value's type entry and constant; the warm
 * run takes the unit back as a cache hit, parses none of its rows (`decls=0/M`) and opens no
 * `parse` or `gct` row for it. The run's phase report says all three, and the record read back
 * from the cache says what the rows state.
 *
 * Run with `node test/tools/module-cache-declared-facts.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine
 * that never built the tree has measured nothing and a check that answers nothing must not read
 * as a pass.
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
        `module-cache-declared-facts: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-declared-facts-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [name, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, name.endsWith('.cml') ? name : `${name}.cml`), text)
    }
}

function runIn(dir, extraArgs = [], entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

/** The phase report printed after a `--time-phases` run, or null. */
function reportOf(stderr) {
    const at = stderr.indexOf('{"schema":1,')
    if (at < 0) return null
    try {
        return JSON.parse(stderr.slice(at))
    } catch {
        return null
    }
}

/** The rows the report holds for one phase of one unit. */
function phaseRowsOf(stderr, name, detail) {
    const report = reportOf(stderr)
    if (report === null) return null
    return (report.phases ?? []).filter((row) => row.name === name && row.detail === detail)
}

/** The record's single-valued fields, as `renderUnitRecord` writes them. */
function recordOf(text) {
    const headerEnd = text.indexOf('\n\n')
    const fields = {}
    for (const line of text.slice(0, headerEnd).split('\n')) {
        if (!line || line.startsWith('CAMELCMC ')) continue
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    const recordSize = Number(fields.record ?? 0)
    const record = text.slice(headerEnd + 2, headerEnd + 2 + recordSize)
    const map = {}
    for (const line of record.split('\n')) {
        if (!line) continue
        const space = line.indexOf(' ')
        const name = space > 0 ? line.slice(0, space) : line
        const value = space > 0 ? line.slice(space + 1) : ''
        if (!(name in map)) map[name] = value
    }
    return map
}

/** The declaration rows the record of `unit` carries, or null when it wrote none. */
function rowsOfUnit(dir, unit) {
    const file = path.join(dir, '__cmc__', `${unit}.cmc`)
    if (!fs.existsSync(file)) return null
    const hex = recordOf(fs.readFileSync(file, 'latin1'))['declared-interface-bytes']
    if (hex === undefined) return null
    return Buffer.from(hex, 'hex')
        .toString('utf8')
        .split('decl names=')
        .slice(1)
}

const LIB = `let factor: int = 3

func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
const MAIN = `import { scale } from lib

func main() sync {
    println(scale(7))
}
`

const dir = path.join(work, 'facts')
writeFiles(dir, { lib: LIB, main: MAIN })
const cold = runIn(dir, ['--time-phases'])
const rows = cold.status === 0 ? rowsOfUnit(dir, 'lib') : null
const kinds = rows === null ? [] : rows.map((row) => /^([^ ]+) kind=(\S+) /.exec(row))
check(
    'a cold run writes the library record and its rows state the declarations as facts',
    cold.status === 0 &&
        cold.stdout === '42\n' &&
        rows !== null &&
        rows.length === 3 &&
        kinds.every((one) => one !== null) &&
        rows.every((row) => row.includes(' load=0')) &&
        kinds.filter((one) => one[2] === 'function').length === 2 &&
        kinds.filter((one) => one[2] === 'value').length === 1 &&
        rows.filter((row) => /\bsig=\d+/.test(row)).length === 2 &&
        rows.some((row) => row.startsWith('factor kind=value') && / value=1 type=\d+ data=i64:3/.test(row)),
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${JSON.stringify(rows)}`
)
check(
    'a cold run builds the library from its source: its parse and gct rows are there to be seen',
    cold.status === 0 &&
        (phaseRowsOf(cold.stderr, 'parse', 'lib') ?? []).length > 0 &&
        (phaseRowsOf(cold.stderr, 'gct', 'lib') ?? []).length > 0,
    `exit ${cold.status}, report ${JSON.stringify(reportOf(cold.stderr)?.phases?.filter((row) => row.detail === 'lib'))}`
)
const warm = runIn(dir, ['-vv', '--time-phases'])
check(
    'a warm run declares the library from its facts: the hit row parses none of its rows',
    warm.status === 0 &&
        warm.stdout === '42\n' &&
        warm.stderr.includes(`lib (decls=0/${rows === null ? 3 : rows.length})`) &&
        warm.stderr.includes(`Module 'lib' is declared from the ${rows === null ? 3 : rows.length} fact row(s) of its record.`),
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(warm.stderr).slice(-800)}`
)
check(
    'a warm run opens no parse or gct row for the unit declared from facts',
    warm.status === 0 &&
        (phaseRowsOf(warm.stderr, 'parse', 'lib') ?? []).length === 0 &&
        (phaseRowsOf(warm.stderr, 'gct', 'lib') ?? []).length === 0,
    `exit ${warm.status}, report ${JSON.stringify(reportOf(warm.stderr)?.phases?.filter((row) => row.detail === 'lib'))}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-declared-facts: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
