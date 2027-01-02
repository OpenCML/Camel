// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit whose declaration rows state their facts is declared from those facts: the cold run
 * writes rows holding a function's signature entry, a value's type entry and constant; the warm
 * run takes the unit back as a cache hit, parses none of its rows (`decls=M/M`: every row of the
 * record's catalogue is a fact row the declaration was made from) and opens no `parse` or `gct`
 * row for it. The run's phase report says all three, and the record read back from the cache says
 * what the rows state. A user module whose function makes a `Graph[]` literal from a runtime
 * handle holds an empty slot of type `Graph` in its static area; the empty slot is written before
 * its type is read (units.cn.md section 3.1), so the cold run writes the module's record and the
 * warm run declares it from that record too.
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
import { parseRecord, readContainer, replaceRecord } from './unit-cache-record.mjs'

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

/** The `cache.*` rows the report holds for one unit, or null when there is no report. */
function cacheRowsOf(stderr, unit) {
    const report = reportOf(stderr)
    if (report === null) return null
    return (report.phases ?? []).filter(
        (row) =>
            row.name.startsWith('cache.') &&
            (row.detail === unit || row.detail.startsWith(`${unit} `))
    )
}

/** Whether a run refused `unit`'s record: no hit row, and a miss, key-mismatch or bad-record row. */
function refusedRun(stderr, unit) {
    const rows = cacheRowsOf(stderr, unit)
    return (
        rows !== null &&
        !rows.some((row) => row.name === 'cache.hit') &&
        rows.some(
            (row) =>
                row.name === 'cache.miss' ||
                row.name.startsWith('cache.miss.') ||
                row.name === 'cache.keymismatch' ||
                row.name === 'cache.badrecord'
        )
    )
}

/** Whether a run took `unit` from its record only: its hit, no miss, no bad record, no source row. */
function healedRun(stderr, unit) {
    const rows = cacheRowsOf(stderr, unit)
    return (
        rows !== null &&
        rows.some((row) => row.name === 'cache.hit') &&
        !rows.some((row) => row.name.startsWith('cache.miss')) &&
        !rows.some((row) => row.name === 'cache.keymismatch') &&
        !rows.some((row) => row.name === 'cache.badrecord') &&
        (phaseRowsOf(stderr, 'parse', unit) ?? []).length === 0 &&
        (phaseRowsOf(stderr, 'gct', unit) ?? []).length === 0 &&
        (reportOf(stderr)?.counters?.['cache.miss.facts.declined'] ?? 0) === 0 &&
        (reportOf(stderr)?.counters?.['cache.miss.facts.record'] ?? 0) === 0
    )
}

/** The declaration rows the record of `unit` carries, or null when it wrote none. */
function rowsOfUnit(dir, unit) {
    const file = path.join(dir, '__cmc__', `${unit}.cmc`)
    if (!fs.existsSync(file)) return null
    const record = parseRecord(readContainer(fs.readFileSync(file)).record)
    if (record.declaredInterface.length === 0) return null
    const bytes = record.declaredInterface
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
        warm.stderr.includes(`lib (decls=${rows === null ? 3 : rows.length}/${rows === null ? 3 : rows.length})`) &&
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
// run declines it through the one decline path, names the reason, and builds the unit from its
// source. The rows text is patched in place: a value row's type entry becomes a function's
// signature entry, so the constant and the declared type disagree and the facts path cannot take
// the value.
function patchRowsInPlace(file, edit) {
    const bytes = fs.readFileSync(file)
    const container = readContainer(bytes)
    const rowsAt = container.recordStart
    const rows = container.record
    const rowsText = parseRecord(rows).declaredInterface
    const changed = edit(rowsText.toString('latin1'))
    if (changed === rowsText.toString('latin1')) throw new Error('the patch changed no row text')
    if (changed.length !== rowsText.length) throw new Error('the patch changed the rows text length')
    // The rows sit in the record's `declaredInterface` field, which the container holds byte for
    // byte: find those bytes in the record and write the same-length text over them.
    const at = bytes.indexOf(rowsText, rowsAt)
    if (at < 0) throw new Error('the record does not hold the declared interface bytes')
    bytes.write(changed, at, 'latin1')
    fs.writeFileSync(file, bytes)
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
    return text.slice(0, one.at) + value + text.slice(one.at + one.value.length)
}

/**
 * Put the description another type-table entry of the unit body holds into the entry a row's
 * numeric field names: the row text and the interface's fingerprint stay as the run wrote them,
 * and only the type the entry describes differs. The body is rebuilt with the entry's own length
 * and the container header's payload count follows it.
 */
function replaceBodyTypeEntry(file, targetRow, targetField, sourceRow, sourceField) {
    const bytes = fs.readFileSync(file)
    const container = readContainer(bytes)
    const rowsText = parseRecord(container.record).declaredInterface.toString('latin1')
    const target = Number(rowField(rowsText, targetRow, targetField).value)
    const source = Number(rowField(rowsText, sourceRow, sourceField).value)
    const body = container.body
    // The body is a length-prefixed magic, then its version, segment count and graph count, the
    // unit's name, the interface, and the type table.
    const magicAt = body.indexOf('CAMELCMB')
    if (magicAt < 0) {
        throw new Error(
            `the container body is not a unit body (${JSON.stringify(body.toString('latin1', 0, 16))}, ${body.length} bytes, header ${JSON.stringify(container.fields)})`
        )
    }
    let at = magicAt + 8 + 4 + 4 + 4
    for (let field = 0; field < 2; field += 1) {
        at += 4 + body.readUInt32LE(at)
    }
    const tableAt = at
    const count = body.readUInt32LE(at)
    at += 4
    if (target < 1 || target > count || source < 1 || source > count) {
        throw new Error(
            `the body's type table (${count} entries) has no entry ${target} or ${source}`
        )
    }
    const entries = []
    for (let i = 0; i < count; i += 1) {
        const length = body.readUInt32LE(at)
        entries.push(Buffer.from(body.subarray(at, at + 4 + length)))
        at += 4 + length
    }
    entries[target - 1] = entries[source - 1]
    const rebuilt = Buffer.concat([body.subarray(0, tableAt + 4), ...entries, body.subarray(at)])
    const header = bytes
        .subarray(0, container.recordStart - 2)
        .toString('latin1')
        .split('\n')
        .map((line) => (line.startsWith('payload ') ? `payload ${rebuilt.length}` : line))
        .join('\n')
    fs.writeFileSync(
        file,
        Buffer.concat([Buffer.from(`${header}\n\n`, 'latin1'), container.record, rebuilt])
    )
}

/** The declared rows text of one record file, as one latin1 string. */
function rowsTextOf(file) {
    return parseRecord(readContainer(fs.readFileSync(file)).record)
        .declaredInterface.toString('latin1')
}

/** The type-table entry a named variant field of a named enum names in its row's `variants=` text. */
function enumVariantEntry(text, rowName, variantName) {
    const rowAt = text.indexOf(`decl names=${rowName} `)
    if (rowAt < 0) throw new Error(`the rows have no row for ${rowName}`)
    const valueAt = text.indexOf(' variants=', rowAt)
    if (valueAt < 0) throw new Error(`the row for ${rowName} states no variants`)
    const variants = /^ variants=([^ ]+)/.exec(text.slice(valueAt))
    if (variants === null) throw new Error(`the row for ${rowName} states no variants text`)
    for (const item of variants[1].split(';')) {
        const at = item.indexOf(':')
        if (at < 0 || item.slice(0, at) !== variantName) continue
        const rest = item.slice(at + 1)
        if (rest.length < 3 || rest[1] !== ':') continue
        const one = rest.slice(2).split(',')[0]
        const equal = one.indexOf('=')
        const indexText = equal < 0 ? one : one.slice(equal + 1)
        if (/^\d+$/.test(indexText)) return indexText
    }
    throw new Error(`the variant ${variantName} of ${rowName} names no field type entry`)
}

/**
 * Flip the tag byte of one type-table entry of the unit body, in place: the entry keeps its
 * length, and the row text and the record's fingerprints stay as the run wrote them.
 */
function flipTypeEntryTag(file, entry, fromTag, toTag) {
    const bytes = fs.readFileSync(file)
    const container = readContainer(bytes)
    const body = container.body
    const magicAt = body.indexOf('CAMELCMB')
    if (magicAt < 0) throw new Error('the container body is not a unit body')
    let at = magicAt + 8 + 4 + 4 + 4
    for (let field = 0; field < 2; field += 1) {
        at += 4 + body.readUInt32LE(at)
    }
    const count = body.readUInt32LE(at)
    at += 4
    if (entry < 1 || entry > count) {
        throw new Error(`the body's type table (${count} entries) has no entry ${entry}`)
    }
    for (let i = 1; i < entry; i += 1) {
        at += 4 + body.readUInt32LE(at)
    }
    const tagAt = container.bodyStart + at + 4
    if (bytes[tagAt] !== fromTag) {
        throw new Error(`type-table entry ${entry} has tag ${bytes[tagAt]}, not ${fromTag}`)
    }
    bytes[tagAt] = toTag
    fs.writeFileSync(file, bytes)
}

/**
 * Put one more fact word into an operator row of the record, in the place the writer writes the
 * defaults (`def=`): the row, the declarations string and the record grow by it, and the row text
 * and the record's fingerprints keep the facts they had.
 */
function addOperatorDefault(file, rowName, fact) {
    const bytes = fs.readFileSync(file)
    const container = readContainer(bytes)
    const record = parseRecord(container.record)
    const di = record.declaredInterface
    const at = di.indexOf('CAMELCMD')
    if (at < 0) throw new Error('the record holds no declaration facts')
    const count = di.readUInt32LE(at + 12)
    const rows = []
    let pos = at + 16
    for (let i = 0; i < count; i += 1) {
        const length = di.readUInt32LE(pos)
        pos += 4
        rows.push({ start: pos, length })
        pos += length
    }
    const found = rows.find((one) =>
        di
            .subarray(one.start, one.start + one.length)
            .toString('latin1')
            .startsWith(`decl names=${rowName} kind=operator `)
    )
    if (found === undefined) throw new Error(`the record has no operator row for ${rowName}`)
    const row = di.subarray(found.start, found.start + found.length).toString('latin1')
    if (row.includes(' def=')) throw new Error(`the operator row ${rowName} already states defaults`)
    const depsAt = row.indexOf(' deps=')
    const newRow =
        depsAt < 0 ? `${row} ${fact}` : `${row.slice(0, depsAt)} ${fact}${row.slice(depsAt)}`
    const lengthAt = found.start - 4
    const changed = Buffer.concat([
        di.subarray(0, lengthAt),
        Buffer.from([
            newRow.length & 0xff,
            (newRow.length >> 8) & 0xff,
            (newRow.length >> 16) & 0xff,
            (newRow.length >> 24) & 0xff
        ]),
        Buffer.from(newRow, 'latin1'),
        di.subarray(found.start + found.length)
    ])
    // The declarations string's own length prefix sits eight bytes before its magic; the rows are
    // after the magic, so the prefix stays where it is while the rows grow.
    changed.writeUInt32LE(di.readUInt32LE(at - 8) + newRow.length - found.length, at - 8)
    record.declaredInterface = changed
    fs.writeFileSync(file, replaceRecord(bytes, record))
}

/** Whether a run refused `unit`'s record as a bad record naming `reason`, with no hit row. */
function badRecordRun(stderr, unit, reason) {
    const rows = cacheRowsOf(stderr, unit)
    return (
        rows !== null &&
        rows.some((row) => row.name === 'cache.badrecord' && row.detail.includes(reason)) &&
        !rows.some((row) => row.name === 'cache.hit')
    )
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
    'a record whose declaration facts do not read back is a bad record and the unit is rebuilt from its source',
    patched &&
        redWarm !== null &&
        redWarm.status === 0 &&
        redWarm.stdout === '42\n' &&
        !redWarm.stderr.includes("Module 'lib' is declared from the "),
    `cold ${redCold.status}, patch ${patchProblem}, warm ${redWarm === null ? 'not run' : `exit ${redWarm.status}, stdout ${JSON.stringify(redWarm.stdout)}, stderr tail ${JSON.stringify(String(redWarm.stderr).slice(-900))}`}`
)
check(
    'the bad record names the reason it does not read back, and the source path opens the parse and gct rows the facts path does not',
    patched &&
        redWarm !== null &&
        String(redWarm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: the constant of the value 'factor' is not of the type the row states."
        ) &&
        (reportOf(redWarm.stderr)?.counters?.['cache.miss.read.badrecord'] ?? 0) === 1 &&
        (phaseRowsOf(redWarm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        (phaseRowsOf(redWarm.stderr, 'gct', 'lib') ?? []).length > 0,
    patched && redWarm !== null
        ? `stderr tail ${JSON.stringify(String(redWarm.stderr).slice(-1200))}`
        : `patch ${patchProblem}`
)
// The bad record is no record for the body read either: the run that refused its facts also
// misses its body, compiles the unit from its source and writes the record again, so the run
// after it takes the unit from the record with no miss.
const redAgain = patched ? runIn(redDir, ['--time-phases']) : null
check(
    'a bad record misses both reads once and the next run is a hit',
    patched &&
        redWarm !== null &&
        redAgain !== null &&
        redAgain.status === 0 &&
        redAgain.stdout === '42\n' &&
        Array.isArray(cacheRowsOf(redWarm.stderr, 'lib')) &&
        refusedRun(redWarm.stderr, 'lib') &&
        (reportOf(redWarm.stderr)?.counters?.['cache.miss.read.badrecord'] ?? 0) === 1 &&
        (reportOf(redWarm.stderr)?.counters?.['cache.source.badrecord'] ?? 0) === 1 &&
        healedRun(redAgain.stderr, 'lib'),
    patched && redAgain !== null
        ? `warm rows ${JSON.stringify(cacheRowsOf(redWarm === null ? '' : redWarm.stderr, 'lib'))}, again exit ${redAgain.status}, rows ${JSON.stringify(cacheRowsOf(redAgain.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(redAgain.stderr, 'parse', 'lib'))}, counters ${JSON.stringify(reportOf(redAgain.stderr)?.counters)}`
        : `patch ${patchProblem}`
)

// A fact function row whose signature entry in the unit's type table is not a function type names
// no closed signature the interface entry could be checked against: the record is a bad record,
// and the unit is declared and compiled from its source.
const missingSigDir = path.join(work, 'missing-signature')
writeFiles(missingSigDir, { lib: LIB, main: MAIN })
const missingSigCold = runIn(missingSigDir, ['--time-phases'])
const missingSigRows = missingSigCold.status === 0 ? rowsOfUnit(missingSigDir, 'lib') : null
let missingSigPatched = false
let missingSigProblem = ''
if (missingSigRows !== null) {
    try {
        replaceBodyTypeEntry(
            path.join(missingSigDir, '__cmc__', 'lib.cmc'),
            'scale',
            'sig',
            'factor',
            'type'
        )
        missingSigPatched = true
    } catch (error) {
        missingSigProblem = String(error)
    }
}
const missingSigWarm = missingSigPatched ? runIn(missingSigDir, ['-vv', '--time-phases']) : null
check(
    'a fact function row whose signature entry is not a function type is a bad record and the source is compiled',
    missingSigCold.status === 0 &&
        missingSigPatched &&
        missingSigWarm !== null &&
        missingSigWarm.status === 0 &&
        missingSigWarm.stdout === '42\n' &&
        String(missingSigWarm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: the signature of the function 'twice' is not a closed function type."
        ) &&
        (reportOf(missingSigWarm.stderr)?.counters?.['cache.miss.read.badrecord'] ?? 0) === 1 &&
        (phaseRowsOf(missingSigWarm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        (phaseRowsOf(missingSigWarm.stderr, 'gct', 'lib') ?? []).length > 0,
    missingSigWarm === null
        ? `cold ${missingSigCold.status}, patch ${missingSigProblem}, not run`
        : (() => {
              const text = String(missingSigWarm.stderr)
              const at = text.indexOf('not declared from the facts')
              const counters = Object.fromEntries(
                  Object.entries(reportOf(missingSigWarm.stderr)?.counters ?? {}).filter(
                      ([key]) => key.startsWith('cache.')
                  )
              )
              return `cold ${missingSigCold.status}, patch ${missingSigProblem}, exit ${missingSigWarm.status}, stdout ${JSON.stringify(missingSigWarm.stdout)}, log ${JSON.stringify(at < 0 ? '' : text.slice(Math.max(0, at - 90), at + 220))}, counters ${JSON.stringify(counters)}, report ${JSON.stringify(reportOf(missingSigWarm.stderr)?.phases?.filter((row) => row.detail === 'lib' || row.detail.startsWith('lib ')))}`
          })()
)
// The body read misses the same record on the same reason, and the run that missed both writes
// the record again: the run after it takes the unit from the facts with no parse and no gct row.
const missingSigAgain = missingSigPatched ? runIn(missingSigDir, ['--time-phases']) : null
check(
    'the bad signature entry misses the body read too, once, and the record the source wrote is a hit',
    missingSigPatched &&
        missingSigWarm !== null &&
        missingSigAgain !== null &&
        missingSigAgain.status === 0 &&
        missingSigAgain.stdout === '42\n' &&
        Array.isArray(cacheRowsOf(missingSigWarm.stderr, 'lib')) &&
        cacheRowsOf(missingSigWarm.stderr, 'lib').some(
            (row) =>
                row.name === 'cache.badrecord' &&
                row.detail.includes("signature of the function 'twice'")
        ) &&
        healedRun(missingSigAgain.stderr, 'lib'),
    missingSigWarm === null || missingSigAgain === null
        ? `warm ${missingSigWarm === null ? 'not run' : `exit ${missingSigWarm.status}`}, again not run`
        : `warm rows ${JSON.stringify(cacheRowsOf(missingSigWarm.stderr, 'lib'))}, again exit ${missingSigAgain.status}, rows ${JSON.stringify(cacheRowsOf(missingSigAgain.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(missingSigAgain.stderr, 'parse', 'lib'))}, counters ${JSON.stringify(reportOf(missingSigAgain.stderr)?.counters)}`
)

// Another part of the record corrupted: the type-table entry a value row names is put to the
// entry a function's signature names, so the constant and the declared type disagree while the
// row text and the fingerprints stay as the run wrote them. The record is a bad record for both
// reads, the reason names the value's constant, the unit compiles from its source, and the run
// after the rewrite is a hit.
const valueTypeDir = path.join(work, 'value-type')
writeFiles(valueTypeDir, { lib: LIB, main: MAIN })
const valueTypeCold = runIn(valueTypeDir, ['--time-phases'])
const valueTypeRows = valueTypeCold.status === 0 ? rowsOfUnit(valueTypeDir, 'lib') : null
let valueTypePatched = false
let valueTypeProblem = ''
if (valueTypeRows !== null) {
    try {
        replaceBodyTypeEntry(
            path.join(valueTypeDir, '__cmc__', 'lib.cmc'),
            'factor',
            'type',
            'twice',
            'sig'
        )
        valueTypePatched = true
    } catch (error) {
        valueTypeProblem = String(error)
    }
}
const valueTypeWarm = valueTypePatched
    ? runIn(valueTypeDir, ['-vv', '--time-phases'])
    : null
const valueTypeAgain = valueTypePatched
    ? runIn(valueTypeDir, ['--time-phases'])
    : null
check(
    'a value row whose type entry is not its constant type is a bad record, missing both reads once, and the rewritten record is a hit',
    valueTypeCold.status === 0 &&
        valueTypePatched &&
        valueTypeWarm !== null &&
        valueTypeAgain !== null &&
        valueTypeWarm.status === 0 &&
        valueTypeWarm.stdout === '42\n' &&
        String(valueTypeWarm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: the constant of the value 'factor' is not of the type the row states."
        ) &&
        Array.isArray(cacheRowsOf(valueTypeWarm.stderr, 'lib')) &&
        cacheRowsOf(valueTypeWarm.stderr, 'lib').some(
            (row) =>
                row.name === 'cache.badrecord' &&
                row.detail.includes("constant of the value 'factor'")
        ) &&
        (reportOf(valueTypeWarm.stderr)?.counters?.['cache.miss.read.badrecord'] ?? 0) === 1 &&
        (reportOf(valueTypeWarm.stderr)?.counters?.['cache.source.badrecord'] ?? 0) === 1 &&
        (phaseRowsOf(valueTypeWarm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        valueTypeAgain.status === 0 &&
        valueTypeAgain.stdout === '42\n' &&
        healedRun(valueTypeAgain.stderr, 'lib'),
    valueTypeWarm === null || valueTypeAgain === null
        ? `cold ${valueTypeCold.status}, patch ${valueTypeProblem}, not run`
        : `cold ${valueTypeCold.status}, patch ${valueTypeProblem}, warm exit ${valueTypeWarm.status}, stdout ${JSON.stringify(valueTypeWarm.stdout)}, rows ${JSON.stringify(cacheRowsOf(valueTypeWarm.stderr, 'lib'))}, again exit ${valueTypeAgain.status}, rows ${JSON.stringify(cacheRowsOf(valueTypeAgain.stderr, 'lib'))}, counters ${JSON.stringify(reportOf(valueTypeAgain.stderr)?.counters)}, stderr tail ${JSON.stringify(String(valueTypeWarm.stderr).slice(-900))}`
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

// A user module whose function makes a `Graph[]` literal from a runtime handle: the template in
// the module's static area is an empty slot of type `Graph`, a handle type the block does not
// encode as a value. The unit is written and read back like any other: the empty slot is tag 0,
// written before the slot's type is read (units.cn.md section 3.1), so the cold run writes the
// module's record and the warm run declares it from that record.
const GRAPH_LIB = `import { Graph } from graph

export func self_of(g: Graph) => Graph[] {
    return [g]
}
`
const GRAPH_MAIN = `import lib

func main() {
}
`
const graphDir = path.join(work, 'grapharray')
writeFiles(graphDir, { lib: GRAPH_LIB, main: GRAPH_MAIN })
const graphCold = runIn(graphDir, ['-vv', '--time-phases'])
const graphWarm = runIn(graphDir, ['-vv', '--time-phases'])
const graphCacheRows = (stderr) =>
    (reportOf(stderr)?.phases ?? []).filter(
        (row) =>
            row.name.startsWith('cache.') &&
            (row.detail === 'lib' || row.detail.startsWith('lib ('))
    )
const graphColdRows = graphCacheRows(graphCold.stderr)
const graphWarmRows = graphCacheRows(graphWarm.stderr)
check(
    'a user module with a Graph[] literal of a runtime value is cached: the cold run writes its record and the warm run declares it from that record',
    graphCold.status === 0 &&
        !graphCold.stderr.includes("Module 'lib' is not cached") &&
        graphColdRows.some((row) => row.name === 'cache.miss') &&
        graphWarm.status === 0 &&
        graphWarmRows.some((row) => row.name === 'cache.hit') &&
        graphWarmRows.every((row) => row.name === 'cache.hit') &&
        graphWarm.stderr.includes("Module 'lib' is declared from the ") &&
        (phaseRowsOf(graphWarm.stderr, 'parse', 'lib') ?? []).length === 0 &&
        (phaseRowsOf(graphWarm.stderr, 'gct', 'lib') ?? []).length === 0,
    `cold exit ${graphCold.status}, cold rows ${JSON.stringify(graphColdRows)}, warm exit ${graphWarm.status}, warm rows ${JSON.stringify(graphWarmRows)}, stderr tail ${JSON.stringify(String(graphWarm.stderr).slice(-900))}`
)

// ---- The record's own facts are decoded once, and a record that does not read back is a bad
// record: both reads miss it with the one reason, the unit compiles from its source and the
// rewritten record is taken. The four cases below corrupt one record-own fact each: the shape of
// an enum's variant field type, an operator's defaults, an aggregate constant's type, and a tag's
// condition facts. A library of types, values, a tag and one generic function has facts rows and
// no function graph in its body, so the body read has no body to try; a graph unit has a body and
// an operator row whose defaults normally read back. The row text and the fingerprints stay as
// the run wrote them: only the decoded facts differ, which the record's verdict did not judge.
const NO_BODY_LIB = `type Point = { x: int, y: int }
type Pair = { a: int, b: int }
type Shape = enum { Empty, Dot(Point) }
export tag rule::<F>(f: F) on func when is_function::<F>()
export let origin: Point = { x: 1, y: 2 }
export let other: Pair = { a: 4, b: 5 }
export func id::<T>(x: T) => T { return x }
`
const NO_BODY_MAIN = `import { origin, other } from lib

func main() sync {
    println(origin.x + other.a)
}
`
/** Runs a library cold, patches one fact of its record, and reports the warm and next runs. */
function corruptRecord(dir, files, patch, extraArgs = []) {
    writeFiles(dir, files)
    const cold = runIn(dir, [...extraArgs, '--time-phases'])
    let patched = false
    let problem = ''
    if (cold.status === 0) {
        try {
            patch(dir)
            patched = true
        } catch (error) {
            problem = String(error)
        }
    }
    const warm = patched ? runIn(dir, [...extraArgs, '-vv', '--time-phases']) : null
    const again = patched ? runIn(dir, [...extraArgs, '--time-phases']) : null
    return { cold, patched, problem, warm, again }
}

const enumDir = path.join(work, 'enum-variant-entry')
const enumCase = corruptRecord(
    enumDir,
    { lib: NO_BODY_LIB, main: NO_BODY_MAIN },
    (dir) => {
        const file = path.join(dir, '__cmc__', 'lib.cmc')
        const entry = Number(enumVariantEntry(rowsTextOf(file), 'Shape', 'Dot'))
        flipTypeEntryTag(file, entry, 24, 26)
    }
)
check(
    'a record whose enum variant field entry names another kind of type is a bad record, missing both reads once, and the rewritten record is a hit',
    enumCase.cold.status === 0 &&
        enumCase.cold.stdout === '5\n' &&
        enumCase.patched &&
        enumCase.warm !== null &&
        enumCase.again !== null &&
        enumCase.warm.status === 0 &&
        enumCase.warm.stdout === '5\n' &&
        badRecordRun(
            enumCase.warm.stderr,
            'lib',
            "a field type of a variant of the enum type 'Shape' does not read back"
        ) &&
        String(enumCase.warm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: a field type of a variant of the enum type 'Shape' does not read back."
        ) &&
        (phaseRowsOf(enumCase.warm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        enumCase.again.status === 0 &&
        enumCase.again.stdout === '5\n' &&
        healedRun(enumCase.again.stderr, 'lib'),
    enumCase.warm === null || enumCase.again === null
        ? `cold ${enumCase.cold.status}, patch ${enumCase.problem}, not run`
        : `cold ${enumCase.cold.status}, patch ${enumCase.problem}, warm exit ${enumCase.warm.status}, stdout ${JSON.stringify(enumCase.warm.stdout)}, rows ${JSON.stringify(cacheRowsOf(enumCase.warm.stderr, 'lib'))}, counters ${JSON.stringify(reportOf(enumCase.warm.stderr)?.counters)}, log ${JSON.stringify(String(enumCase.warm.stderr).slice(-1100))}, again exit ${enumCase.again.status}, rows ${JSON.stringify(cacheRowsOf(enumCase.again.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(enumCase.again.stderr, 'parse', 'lib'))}, counters ${JSON.stringify(reportOf(enumCase.again.stderr)?.counters)}`
)

const aggregateDir = path.join(work, 'aggregate-constant-type')
const aggregateCase = corruptRecord(
    aggregateDir,
    { lib: NO_BODY_LIB, main: NO_BODY_MAIN },
    (dir) => {
        const file = path.join(dir, '__cmc__', 'lib.cmc')
        patchRowsInPlace(file, (text) =>
            replaceRowField(text, 'origin', 'type', rowField(text, 'other', 'type').value)
        )
    }
)
check(
    'a record whose aggregate constant is not of the type its value row states is a bad record, missing both reads once, and the rewritten record is a hit',
    aggregateCase.cold.status === 0 &&
        aggregateCase.cold.stdout === '5\n' &&
        aggregateCase.patched &&
        aggregateCase.warm !== null &&
        aggregateCase.again !== null &&
        aggregateCase.warm.status === 0 &&
        aggregateCase.warm.stdout === '5\n' &&
        badRecordRun(
            aggregateCase.warm.stderr,
            'lib',
            "the constant of the value 'origin' is not of the type the row states"
        ) &&
        String(aggregateCase.warm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: the constant of the value 'origin' is not of the type the row states."
        ) &&
        (phaseRowsOf(aggregateCase.warm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        aggregateCase.again.status === 0 &&
        aggregateCase.again.stdout === '5\n' &&
        healedRun(aggregateCase.again.stderr, 'lib'),
    aggregateCase.warm === null || aggregateCase.again === null
        ? `cold ${aggregateCase.cold.status}, patch ${aggregateCase.problem}, not run`
        : `cold ${aggregateCase.cold.status}, patch ${aggregateCase.problem}, warm exit ${aggregateCase.warm.status}, stdout ${JSON.stringify(aggregateCase.warm.stdout)}, rows ${JSON.stringify(cacheRowsOf(aggregateCase.warm.stderr, 'lib'))}, counters ${JSON.stringify(reportOf(aggregateCase.warm.stderr)?.counters)}, log ${JSON.stringify(String(aggregateCase.warm.stderr).slice(-1100))}, again exit ${aggregateCase.again.status}, rows ${JSON.stringify(cacheRowsOf(aggregateCase.again.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(aggregateCase.again.stderr, 'parse', 'lib'))}, counters ${JSON.stringify(reportOf(aggregateCase.again.stderr)?.counters)}`
)

const tagDir = path.join(work, 'tag-condition-facts')
const tagCase = corruptRecord(
    tagDir,
    { lib: NO_BODY_LIB, main: NO_BODY_MAIN },
    (dir) => {
        patchRowsInPlace(path.join(dir, '__cmc__', 'lib.cmc'), (text) =>
            replaceRowField(text, 'rule', 'whenroot', '1')
        )
    }
)
check(
    'a record whose tag row states a condition the tag facts do not read back is a bad record, missing both reads once, and the rewritten record is a hit',
    tagCase.cold.status === 0 &&
        tagCase.cold.stdout === '5\n' &&
        tagCase.patched &&
        tagCase.warm !== null &&
        tagCase.again !== null &&
        tagCase.warm.status === 0 &&
        tagCase.warm.stdout === '5\n' &&
        badRecordRun(tagCase.warm.stderr, 'lib', "row 7 'rule' kind tag states a condition") &&
        String(tagCase.warm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: row 7 'rule' kind tag states a condition."
        ) &&
        (phaseRowsOf(tagCase.warm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        tagCase.again.status === 0 &&
        tagCase.again.stdout === '5\n' &&
        healedRun(tagCase.again.stderr, 'lib'),
    tagCase.warm === null || tagCase.again === null
        ? `cold ${tagCase.cold.status}, patch ${tagCase.problem}, not run`
        : `cold ${tagCase.cold.status}, patch ${tagCase.problem}, warm exit ${tagCase.warm.status}, stdout ${JSON.stringify(tagCase.warm.stdout)}, rows ${JSON.stringify(cacheRowsOf(tagCase.warm.stderr, 'lib'))}, counters ${JSON.stringify(reportOf(tagCase.warm.stderr)?.counters)}, log ${JSON.stringify(String(tagCase.warm.stderr).slice(-1100))}, again exit ${tagCase.again.status}, rows ${JSON.stringify(cacheRowsOf(tagCase.again.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(tagCase.again.stderr, 'parse', 'lib'))}, counters ${JSON.stringify(reportOf(tagCase.again.stderr)?.counters)}`
)

// The graph unit: a body and operator rows whose `def=` facts the record states; the defaults of
// `__eq__` are put to a value of its own signature the facts cannot read back.
const OPERATOR_LIB = `import { Graph } from graph

export func graphSize(g: Graph) => int {
    return 0
}
`
const OPERATOR_MAIN = `import { graphSize } from lib

func main() sync {
    println(1)
}
`
const operatorDir = path.join(work, 'operator-defaults')
const operatorCache = path.join(operatorDir, 'cache')
const operatorArgs = ['--cache-root-only', '--cache-dir', operatorCache]
const operatorCase = corruptRecord(
    operatorDir,
    { lib: OPERATOR_LIB, main: OPERATOR_MAIN },
    (dir) => {
        const file = fs
            .readdirSync(operatorCache)
            .map((name) => path.join(operatorCache, name))
            .find((one) => /[\\/]graph-[^\\/]*\.cmc$/.test(one))
        if (file === undefined) {
            throw new Error(
                `the cache root holds no graph record: ${JSON.stringify(fs.readdirSync(operatorCache))}`
            )
        }
        addOperatorDefault(file, '__eq__', 'def=n1=i64:x')
    },
    operatorArgs
)
check(
    'a record whose operator defaults do not read back is a bad record, missing both reads once, and the rewritten record is a hit',
    operatorCase.cold.status === 0 &&
        operatorCase.cold.stdout === '1\n' &&
        operatorCase.patched &&
        operatorCase.warm !== null &&
        operatorCase.again !== null &&
        operatorCase.warm.status === 0 &&
        operatorCase.warm.stdout === '1\n' &&
        badRecordRun(
            operatorCase.warm.stderr,
            'graph',
            "the defaults of the operator '__eq__' do not read back"
        ) &&
        String(operatorCase.warm.stderr).includes(
            "Module 'graph' is not declared from its record: the record does not read back: the defaults of the operator '__eq__' do not read back."
        ) &&
        (phaseRowsOf(operatorCase.warm.stderr, 'parse', 'graph') ?? []).length > 0 &&
        operatorCase.again.status === 0 &&
        operatorCase.again.stdout === '1\n' &&
        healedRun(operatorCase.again.stderr, 'graph'),
    operatorCase.warm === null || operatorCase.again === null
        ? `cold ${operatorCase.cold.status}, patch ${operatorCase.problem}, not run`
        : `cold ${operatorCase.cold.status}, patch ${operatorCase.problem}, warm exit ${operatorCase.warm.status}, stdout ${JSON.stringify(operatorCase.warm.stdout)}, rows ${JSON.stringify(cacheRowsOf(operatorCase.warm.stderr, 'graph'))}, counters ${JSON.stringify(reportOf(operatorCase.warm.stderr)?.counters)}, log ${JSON.stringify(String(operatorCase.warm.stderr).slice(-1100))}, again exit ${operatorCase.again.status}, rows ${JSON.stringify(cacheRowsOf(operatorCase.again.stderr, 'graph'))}, parse ${JSON.stringify(phaseRowsOf(operatorCase.again.stderr, 'parse', 'graph'))}, counters ${JSON.stringify(reportOf(operatorCase.again.stderr)?.counters)}`
)

// A fact function row whose text hash is not the hash its span gives: the row's `text=` field is
// changed in place, the row text and the fingerprints stay as the run wrote them. The record is a
// bad record for both reads, the reason names the function row and the hash, the unit compiles
// from its source, and the run after the rewrite is a hit.
const functionRowDir = path.join(work, 'function-row-hash')
const functionRowCase = corruptRecord(
    functionRowDir,
    { lib: LIB, main: MAIN },
    (dir) => {
        patchRowsInPlace(path.join(dir, '__cmc__', 'lib.cmc'), (text) => {
            const rowAt = text.indexOf('decl names=twice ')
            if (rowAt < 0) throw new Error('the rows have no row for twice')
            const at = text.indexOf(' text=', rowAt)
            if (at < 0) throw new Error('the row for twice has no text field')
            const start = at + ' text='.length
            const space = text.indexOf(' ', start)
            const end = space < 0 ? text.length : space
            const value = text.slice(start, end)
            if (!/^[0-9a-f]+$/.test(value)) {
                throw new Error(`the text field of twice is not a hash: ${value}`)
            }
            const changed = value.slice(0, -1) + (value.endsWith('0') ? '1' : '0')
            return text.slice(0, start) + changed + text.slice(end)
        })
    }
)
check(
    'a record whose fact function row no longer reads back at its source is a bad record, missing both reads once, and the rewritten record is a hit',
    functionRowCase.cold.status === 0 &&
        functionRowCase.cold.stdout === '42\n' &&
        functionRowCase.patched &&
        functionRowCase.warm !== null &&
        functionRowCase.again !== null &&
        functionRowCase.warm.status === 0 &&
        functionRowCase.warm.stdout === '42\n' &&
        badRecordRun(
            functionRowCase.warm.stderr,
            'lib',
            "a fact function row does not read back: hash: a row's text hash is not the one its span gives"
        ) &&
        String(functionRowCase.warm.stderr).includes(
            "Module 'lib' is not declared from its record: the record does not read back: a fact function row does not read back: hash: a row's text hash is not the one its span gives."
        ) &&
        (reportOf(functionRowCase.warm.stderr)?.counters?.['cache.miss.read.badrecord'] ?? 0) === 1 &&
        (reportOf(functionRowCase.warm.stderr)?.counters?.['cache.source.badrecord'] ?? 0) === 1 &&
        (phaseRowsOf(functionRowCase.warm.stderr, 'parse', 'lib') ?? []).length > 0 &&
        functionRowCase.again.status === 0 &&
        functionRowCase.again.stdout === '42\n' &&
        healedRun(functionRowCase.again.stderr, 'lib'),
    functionRowCase.warm === null || functionRowCase.again === null
        ? `cold ${functionRowCase.cold.status}, patch ${functionRowCase.problem}, not run`
        : `cold ${functionRowCase.cold.status}, patch ${functionRowCase.problem}, warm exit ${functionRowCase.warm.status}, stdout ${JSON.stringify(functionRowCase.warm.stdout)}, warm rows ${JSON.stringify(cacheRowsOf(functionRowCase.warm.stderr, 'lib'))}, again exit ${functionRowCase.again.status}, rows ${JSON.stringify(cacheRowsOf(functionRowCase.again.stderr, 'lib'))}, stderr ${JSON.stringify(String(functionRowCase.warm.stderr)).slice(-900)}`
)

// A function exported as an operator (`export func operator +`): its declaration row states its
// facts as an ordinary function's, and its export names the operator group the declaration belongs
// to. The record reads back: the warm run declares the type, the operator and the maker from the
// record's facts, opens no row of the unit and names no bad record.
const OPERATOR_FUNCTION_LIB = `export type P = { n: int }

export func operator +(x: P, y: P) => P {
    return { n: x.n + y.n }
}

export func mk(n: int) => P {
    return { n: n }
}
`
const OPERATOR_FUNCTION_MAIN = `import { mk } from lib

func main() sync {
    let p = mk(1) + mk(2)
    println(p.n)
}
`
const operatorFunctionDir = path.join(work, 'operator-function')
writeFiles(operatorFunctionDir, { lib: OPERATOR_FUNCTION_LIB, main: OPERATOR_FUNCTION_MAIN })
const operatorFunctionCold = runIn(operatorFunctionDir, ['--time-phases'])
const operatorFunctionWarm = runIn(operatorFunctionDir, ['-vv', '--time-phases'])
check(
    'a function exported as an operator is declared from its record facts: the warm run parses none of its rows and names no bad record',
    operatorFunctionCold.status === 0 &&
        operatorFunctionCold.stdout === '3\n' &&
        operatorFunctionWarm.status === 0 &&
        operatorFunctionWarm.stdout === '3\n' &&
        healedRun(operatorFunctionWarm.stderr, 'lib') &&
        (cacheRowsOf(operatorFunctionWarm.stderr, 'lib') ?? []).some(
            (row) => row.name === 'cache.hit' && row.detail === 'lib (decls=3/3)'
        ),
    `cold exit ${operatorFunctionCold.status}, stdout ${JSON.stringify(operatorFunctionCold.stdout)}, warm exit ${operatorFunctionWarm.status}, stdout ${JSON.stringify(operatorFunctionWarm.stdout)}, rows ${JSON.stringify(cacheRowsOf(operatorFunctionWarm.stderr, 'lib'))}, parse ${JSON.stringify(phaseRowsOf(operatorFunctionWarm.stderr, 'parse', 'lib'))}, gct ${JSON.stringify(phaseRowsOf(operatorFunctionWarm.stderr, 'gct', 'lib'))}, counters ${JSON.stringify(reportOf(operatorFunctionWarm.stderr)?.counters)}`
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
