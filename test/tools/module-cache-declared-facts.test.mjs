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
    const bytes = Buffer.from(hex, 'hex')
    // The interface bytes are binary: the rows sit in the declarations section after its magic,
    // version and count, each row a length and its text. They are read byte for byte (one
    // character of a latin1 string is one byte), so the bytes around them stay as they are.
    const at = bytes.indexOf('CAMELCMD')
    if (at < 0) return null
    const count = bytes.readUInt32LE(at + 8 + 4)
    const rows = []
    let pos = at + 8 + 4 + 4
    for (let i = 0; i < count; i += 1) {
        const length = bytes.readUInt32LE(pos)
        pos += 4
        rows.push(
            bytes
                .subarray(pos, pos + length)
                .toString('latin1')
                .replace(/^decl names=/, '')
        )
        pos += length
    }
    return rows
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

// A record whose declaration facts do not read back is a record that does not answer: the warm
// run declines it through the one decline path, names the reason, and builds the unit through the
// rows read-back path from the text the record's rows name. The rows text is patched in place: a
// value row's type entry becomes a function's signature entry, so the constant and the declared
// type disagree and the facts path cannot take the value.
function patchRowsInPlace(file, edit) {
    const text = fs.readFileSync(file, 'latin1')
    const headerEnd = text.indexOf('\n\n')
    if (headerEnd < 0) throw new Error('the record has no header and section')
    const head = text.slice(0, headerEnd + 2)
    const section = text.slice(headerEnd + 2)
    const prefix = 'declared-interface-bytes '
    const at = section.indexOf(prefix)
    if (at < 0 || (at > 0 && section[at - 1] !== '\n')) {
        throw new Error('the record has no declared-interface-bytes line')
    }
    const lineEnd = section.indexOf('\n', at)
    const hex = section.slice(at + prefix.length, lineEnd < 0 ? section.length : lineEnd)
    const rowsText = Buffer.from(hex, 'hex').toString('latin1')
    const changed = edit(rowsText)
    if (changed === rowsText) throw new Error('the patch changed no row text')
    if (changed.length !== rowsText.length) throw new Error('the patch changed the rows text length')
    const line = prefix + Buffer.from(changed, 'latin1').toString('hex')
    const patched = section.slice(0, at) + line + section.slice(lineEnd < 0 ? section.length : lineEnd)
    if (patched.length !== section.length) throw new Error('the patch changed the record section length')
    fs.writeFileSync(file, head + patched, 'latin1')
}

/** A numeric field of one declaration row, located in the rows text the interface bytes carry. */
function rowField(text, rowName, field) {
    const rowAt = text.indexOf(`decl names=${rowName} `)
    if (rowAt < 0) throw new Error(`the rows have no row for ${rowName}`)
    const at = text.indexOf(` ${field}=`, rowAt)
    const found = at < 0 ? null : /^ (\w+)=(\d+)/.exec(text.slice(at, at + 48))
    if (found === null || found[1] !== field) {
        throw new Error(
            `the row for ${rowName} has no ${field} field: ${JSON.stringify(text.slice(rowAt, rowAt + 200))}`
        )
    }
    return { at: at + 1 + field.length + 1, value: found[2] }
}

/** Replace a numeric field of one row with a value of the same digit count, in place. */
function replaceRowField(text, rowName, field, value) {
    const one = rowField(text, rowName, field)
    if (one.value.length !== value.length) {
        throw new Error(`the patch would change the digit count of ${rowName}.${field}`)
    }
    const from = `${field}=${one.value}`
    return text.slice(0, one.at) + `${field}=${value}` + text.slice(one.at + from.length)
}

const redDir = path.join(work, 'declined')
writeFiles(redDir, { lib: LIB, main: MAIN })
const redCold = runIn(redDir, ['--time-phases'])
const redRows = redCold.status === 0 ? rowsOfUnit(redDir, 'lib') : null
let patched = false
let patchProblem = ''
if (redRows !== null) {
    try {
        patchRowsInPlace(path.join(redDir, '__cmc__', 'lib.cmc'), (text) =>
            replaceRowField(text, 'factor', 'type', rowField(text, 'twice', 'sig').value)
        )
        patched = true
    } catch (error) {
        patchProblem = String(error)
    }
}
const redWarm = patched ? runIn(redDir, ['-vv', '--time-phases']) : null
check(
    'a record whose declaration facts do not read back is declined with its reason and the unit is rebuilt from the rows read-back path',
    patched &&
        redWarm !== null &&
        redWarm.status === 0 &&
        redWarm.stdout === '42\n' &&
        !redWarm.stderr.includes("Module 'lib' is declared from the "),
    `cold ${redCold.status}, patch ${patchProblem}, warm ${redWarm === null ? 'not run' : `exit ${redWarm.status}, stdout ${JSON.stringify(redWarm.stdout)}, stderr tail ${JSON.stringify(String(redWarm.stderr).slice(-900))}`}`
)
check(
    'the decline names the reason it could not take the facts, and the rows path opens the parse and gct rows the facts path does not',
    patched &&
        redWarm !== null &&
        redWarm.stderr.includes(`Module 'lib' is not declared from the facts in its record: `) &&
        (phaseRowsOf(redWarm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        (phaseRowsOf(redWarm.stderr, 'gct', 'lib') ?? []).length > 0,
    patched && redWarm !== null
        ? `stderr tail ${JSON.stringify(String(redWarm.stderr).slice(-1200))}`
        : `patch ${patchProblem}`
)

// The fallback answers from the unit's source when the record does not answer and the source is
// broken: the errors the run reports are the source's own, not the record's.
const brokenDir = path.join(work, 'broken')
writeFiles(brokenDir, { lib: LIB, main: MAIN })
const brokenCold = runIn(brokenDir, ['--time-phases'])
const brokenRows = brokenCold.status === 0 ? rowsOfUnit(brokenDir, 'lib') : null
let brokenPatched = false
let brokenPatchProblem = ''
if (brokenRows !== null) {
    try {
        patchRowsInPlace(path.join(brokenDir, '__cmc__', 'lib.cmc'), (text) => {
            const value = rowField(text, 'factor', 'type').value
            return replaceRowField(text, 'factor', 'type', value === '1' ? '2' : '1')
        })
        brokenPatched = true
    } catch (error) {
        brokenPatchProblem = String(error)
    }
}
fs.writeFileSync(
    path.join(brokenDir, 'lib.cml'),
    `let factor: int = 3

func twice(x: int) => int {
    return missing_name(x)
}

export func scale(x: int) => int {
    return twice(x) * factor
}
`
)
const brokenWarm = brokenPatched ? runIn(brokenDir, ['-vv', '--time-phases']) : null
check(
    'when the source is broken as well the run reports the source error and does not pass',
    brokenPatched &&
        brokenWarm !== null &&
        brokenWarm.status !== 0 &&
        brokenWarm.stdout !== '42\n' &&
        String(brokenWarm.stderr).includes('missing_name'),
    `cold ${brokenCold.status}, patch ${brokenPatchProblem}, warm ${brokenWarm === null ? 'not run' : `exit ${brokenWarm.status}, stdout ${JSON.stringify(brokenWarm.stdout)}, stderr tail ${JSON.stringify(String(brokenWarm.stderr).slice(-900))}`}`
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
