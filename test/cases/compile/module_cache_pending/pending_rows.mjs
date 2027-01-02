// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit whose declaration rows state no facts (a user-written module of a type with parameters
 * and generic functions) is declared from its record with those rows pending, and the first lookup
 * of a name they hold reads its group: the warm run opens no parse, gct or declare row for the
 * unit, reads the group once inside `cache.pending`, parses none of them at the declaration
 * (`decls=0/3` on the hit row, which counts the rows read at the hit; the lookup then reads 2
 * of the 3 rows), and prints the same answer as the cold run. The pass library
 * program of a pass (`std::opt` builds `rules` as a program of its own) declares the same unit
 * again from its tree, and must run.
 *
 * A record whose rows no longer read back from the source (a row's text hash or span changed, or
 * the container's source digest another source's, or the source unreadable) is not taken at all:
 * the unit is compiled from its source, the run is the cold run's character for character, the
 * miss names the item, and the container is written again as the clean record.
 *
 * Run with `node test/cases/compile/module_cache_pending/pending_rows.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine
 * that never built the tree has measured nothing and a check that answers nothing must not read
 * as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
import { parseRecord, readContainer } from '../../../tools/unit-cache-record.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const repoRoot = path.resolve(here, '../../../..')
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(
        `module-cache-pending-rows: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-pending-rows-'))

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

function runPassesIn(dir, passes, extraArgs = [], entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(dir, entry), ...passes], {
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

/** Makes `file` unreadable to this process, or returns null when the runner does not deny it. */
function denyRead(file) {
    if (process.platform === 'win32') {
        const who = spawnSync('whoami', ['/user', '/fo', 'csv', '/nh'], { encoding: 'utf8' })
        const fields = who.status === 0 ? who.stdout.trim().split(',') : []
        const sid = (fields[fields.length - 1] ?? '').replace(/"/g, '').trim()
        const account = /^S-\d-\d+(-\d+)+$/.test(sid)
            ? `*${sid}`
            : `${process.env.USERDOMAIN}\\${process.env.USERNAME}`
        if (spawnSync('icacls', [file, '/deny', `${account}:(R)`], { encoding: 'utf8' }).status !== 0) {
            return null
        }
        const undo = () => spawnSync('icacls', [file, '/remove:d', account], { encoding: 'utf8' })
        try {
            fs.readFileSync(file)
            undo()
            return null
        } catch {
            return undo
        }
    }
    const mode = fs.statSync(file).mode
    fs.chmodSync(file, 0o000)
    const undo = () => fs.chmodSync(file, mode)
    try {
        fs.readFileSync(file)
        undo()
        return null
    } catch {
        return undo
    }
}

/** The declaration rows the record of `unit` carries, or null when it wrote none. */
function rowsOfUnit(dir, unit) {
    const file = path.join(dir, '__cmc__', `${unit}.cmc`)
    if (!fs.existsSync(file)) return null
    // The record is the container's own binary record (`unit_cache.h`, `parseUnitRecord`); its
    // declared interface bytes are the field this check reads. The helper reads the container and
    // the record the way the engine does, so the record's text is never assumed.
    const bytes = parseRecord(readContainer(fs.readFileSync(file)).record).declaredInterface
    // The interface bytes are binary: the rows sit in the declarations section after its magic,
    // version and count, each row a length and its text.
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

/** The declaration facts' format version the record of `unit` carries, or null when it wrote none. */
function declarationsVersionOfUnit(dir, unit) {
    const file = path.join(dir, '__cmc__', `${unit}.cmc`)
    if (!fs.existsSync(file)) return null
    const bytes = parseRecord(readContainer(fs.readFileSync(file)).record).declaredInterface
    const at = bytes.indexOf('CAMELCMD')
    return at < 0 ? null : bytes.readUInt32LE(at + 8)
}

/** Patches one declaration row's text in place, same length: the container header and the record's
 * fingerprints stay as the run wrote them, and only the row's own fields differ. */
function patchRowInPlace(file, edit) {
    const bytes = fs.readFileSync(file)
    const container = readContainer(bytes)
    const rowsText = parseRecord(container.record).declaredInterface
    const before = rowsText.toString('latin1')
    const after = edit(before)
    if (after === before) throw new Error('the patch changed no row text')
    if (after.length !== before.length) throw new Error('the patch changed the rows text length')
    const at = bytes.indexOf(rowsText, container.recordStart)
    if (at < 0) throw new Error('the record does not hold the declared interface bytes')
    bytes.write(after, at, 'latin1')
    fs.writeFileSync(file, bytes)
}

/** The row of `name` with its `field` hash text changed in its last character. */
function flipHashField(text, name, field) {
    const rowAt = text.indexOf(`decl names=${name} `)
    if (rowAt < 0) throw new Error(`the rows have no row for ${name}`)
    const at = text.indexOf(` ${field}=`, rowAt)
    if (at < 0) throw new Error(`the row for ${name} has no ${field} field`)
    const start = at + 1 + field.length + 1
    const space = text.indexOf(' ', start)
    const end = space < 0 ? text.length : space
    const value = text.slice(start, end)
    const last = value[value.length - 1]
    const next = value.slice(0, -1) + (last === '0' ? '1' : '0')
    return text.slice(0, start) + next + text.slice(start + value.length)
}

/** The row of `name` with its span made a place no text has (its end before its start), the same
 * number of digits: every numeric field around it stays what the run wrote. */
function bendSpan(text, name) {
    const rowAt = text.indexOf(`decl names=${name} `)
    if (rowAt < 0) throw new Error(`the rows have no row for ${name}`)
    const at = text.indexOf(' span=', rowAt)
    if (at < 0) throw new Error(`the row for ${name} has no span field`)
    const start = at + 1 + 'span'.length + 1
    const space = text.indexOf(' ', start)
    const end = space < 0 ? text.length : space
    const span = text.slice(start, end)
    const digits = span.replace(':', '').length
    if (digits < 2) throw new Error(`the span of ${name} is too short to bend: ${span}`)
    const bent = `${'9'.repeat(digits - 1)}:9`
    if (bent.length !== span.length) throw new Error(`the bent span of ${name} changed its length`)
    return text.slice(0, start) + bent + text.slice(end)
}

/** The container bytes with the header field `name` changed by `change`, same length. */
function patchHeaderField(bytes, name, change) {
    const at = bytes.indexOf(Buffer.from(`\n${name} `, 'latin1'))
    if (at < 0) throw new Error(`the container header has no ${name} field`)
    const valueAt = at + 1 + name.length + 1
    const valueEnd = bytes.indexOf(0x0a, valueAt)
    const value = bytes.subarray(valueAt, valueEnd).toString('latin1')
    const next = change(value)
    if (next.length !== value.length) throw new Error(`the change of ${name} changed its length`)
    bytes.write(next, valueAt, 'latin1')
    return bytes
}

// A module a writer of Camel writes: a type with a parameter and two generic functions. Its
// declaration rows state no facts -- a type with parameters and a generic function are read from
// their text -- so the record declares the module without them and a lookup reads them.
const LIB = `export type Pair<T> = { left: T, right: T }

export func first::<T>(p: Pair<T>) => T {
    return p.left
}

export func is_integer::<T>() => bool {
    return match type T {
        case int => true
        case _ => false
    }
}
`
const MAIN = `import { Pair, first } from shapes

func main() sync {
    let p: Pair<int> = { left: 2, right: 5 }
    println(first(p))
}
`

const dir = path.join(work, 'pending')
writeFiles(dir, { shapes: LIB, main: MAIN })
const cold = runIn(dir, ['--time-phases'])
const rows = cold.status === 0 ? rowsOfUnit(dir, 'shapes') : null
const kinds = rows === null ? [] : rows.map((row) => / kind=(\S+)/.exec(row)?.[1] ?? '?')
const coldParse = (phaseRowsOf(cold.stderr, 'parse', 'shapes') ?? []).length
const coldGct = (phaseRowsOf(cold.stderr, 'gct', 'shapes') ?? []).length
check(
    'a cold run writes the library record and its declaration rows are the type and generic functions',
    cold.status === 0 &&
        cold.stdout === '2\n' &&
        rows !== null &&
        rows.length === 3 &&
        kinds.filter((kind) => kind === 'type').length === 1 &&
        kinds.filter((kind) => kind === 'generic').length === 2,
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, rows ${JSON.stringify(rows)}`
)
check(
    'a cold run builds the library from its source: its parse and gct rows are there to be seen',
    cold.status === 0 && coldParse > 0 && coldGct > 0,
    `exit ${cold.status}, parse ${coldParse}, gct ${coldGct}, phases ${JSON.stringify(
        reportOf(cold.stderr)?.phases?.filter((row) => row.detail === 'shapes')
    )}`
)
// The rows state their relations: the format is the one that writes them and the group reads
// them from these fields instead of scanning each row's text. `first` names `Pair` in its
// declaration, so its row states `Pair` beside its own name; a row whose text names no other
// declaration states none of its own.
const declarationsVersion = cold.status === 0 ? declarationsVersionOfUnit(dir, 'shapes') : null
const depsOf = (row) => {
    const found = / deps=([^ ]+)/.exec(row)
    return found === null ? [] : found[1].split(',')
}
const firstRow = rows === null ? null : rows.find((row) => row.startsWith('first kind=generic '))
const pairRow = rows === null ? null : rows.find((row) => row.startsWith('Pair kind=type '))
check(
    'a cold run writes the version that states its rows\' relations, names and slices',
    cold.status === 0 &&
        declarationsVersion === 11 &&
        firstRow !== null &&
        pairRow !== null &&
        depsOf(firstRow).includes('Pair') &&
        depsOf(firstRow).includes('first') &&
        depsOf(pairRow).join(',') === 'Pair' &&
        rows.every((row) => !/ (rule|side|calls|kernels)=/.test(row)),
    `version ${declarationsVersion}, first ${JSON.stringify(firstRow)}, pair ${JSON.stringify(pairRow)}`
)

const warm = runIn(dir, ['-vv', '--time-phases'])
const pendingRows = (phaseRowsOf(warm.stderr, 'cache.pending', 'shapes') ?? []).length
const pendingParse = (phaseRowsOf(warm.stderr, 'cache.pending.parse', 'shapes') ?? []).length
const warmCounters = reportOf(warm.stderr)?.counters ?? {}
// The lookup of `Pair` reads the group of that name: the type's row and the row of `first`,
// whose declaration names Pair. `is_integer` is a group of its own and stays pending, so 2 of the
// 3 rows are read, one of them a template. The hit row is written where the hit is, when the
// declarations stand and no row has been read from the source: it counts none of the 3 rows,
// and the lookup reads its 2 after it. Other hit rows count the same way (`types (decls=0/47)`).
check(
    'a warm run declares the library from its record, reads its rows on the first lookup, and prints the same answer',
    warm.status === 0 &&
        warm.stdout === '2\n' &&
        warm.stderr.includes(`shapes (decls=0/${rows === null ? 3 : rows.length})`) &&
        warm.stderr.includes(`Module 'shapes' reads 2 of its ${rows === null ? 3 : rows.length} pending declaration row(s) (1 template(s)) on the first lookup of 'Pair'.`),
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(
        String(warm.stderr)
            .split('\n')
            .filter((line) => !line.startsWith('{"schema"') && /shapes|Pair|decls=/.test(line))
            .slice(-8)
    ).slice(-1400)}`
)
check(
    'a warm run opens no parse, gct or declare row for the unit declared from its record',
    warm.status === 0 &&
        (phaseRowsOf(warm.stderr, 'parse', 'shapes') ?? []).length === 0 &&
        (phaseRowsOf(warm.stderr, 'gct', 'shapes') ?? []).length === 0 &&
        (phaseRowsOf(warm.stderr, 'declare', 'shapes') ?? []).length === 0,
    `exit ${warm.status}, report ${JSON.stringify(
        reportOf(warm.stderr)?.phases?.filter((row) => row.detail === 'shapes')
    )}`
)
check(
    'the lookup reads the unit once inside the pending phase, and the report counts the unit, its rows and its templates',
    pendingRows === 1 &&
        pendingParse === 1 &&
        (warmCounters['cache.pending.units'] ?? 0) >= 1 &&
        (warmCounters['cache.pending.rows'] ?? 0) >= 2 &&
        (warmCounters['cache.pending.templates'] ?? 0) >= 1,
    `pending ${pendingRows}, parse ${pendingParse}, counters ${JSON.stringify(warmCounters)}`
)
const recordAfterWarm = rowsOfUnit(dir, 'shapes')
check(
    'the record the warm run leaves states the same declaration rows as the cold one wrote',
    recordAfterWarm !== null && JSON.stringify(recordAfterWarm) === JSON.stringify(rows),
    `cold ${JSON.stringify(rows)}, warm ${JSON.stringify(recordAfterWarm)}`
)

const shapesFile = path.join(dir, 'shapes.cml')
const shapesContainer = path.join(dir, '__cmc__', 'shapes.cmc')
const recordedContainer = fs.readFileSync(shapesContainer)
// The pending rows' source unreadable: the file still stands with the size and time the record
// was keyed under, so the keys agree and the record is a candidate for the declaration; the rows
// it leaves to the source cannot be checked against that source. The record is not taken at all:
// the unit is compiled from its source, which cannot be read either, so the run is the one a
// build with no record and the same unreadable source makes. The miss and the decline are
// counted as a bad record, the line names what did not read, and the container is left as found.
const undoRead = denyRead(shapesFile)
if (undoRead !== null) {
    const goneColdDir = path.join(work, 'pending-gone')
    writeFiles(goneColdDir, { shapes: LIB, main: MAIN })
    const undoGoneCold = denyRead(path.join(goneColdDir, 'shapes.cml'))
    const goneCold = undoGoneCold === null ? null : runIn(goneColdDir)
    if (undoGoneCold !== null) undoGoneCold()
    const gonePlain = runIn(dir)
    const goneTrace = runIn(dir, ['-vv', '--time-phases'])
    const goneCounters = reportOf(goneTrace.stderr)?.counters ?? {}
    undoRead()
    const goneBack = runIn(dir, ['--time-phases'])
    const goneBackCounters = reportOf(goneBack.stderr)?.counters ?? {}
    const gonePicked = String(goneTrace.stderr)
        .split('\n')
        .filter(
            (line) =>
                !line.startsWith('{"schema"') &&
                /shapes|badrecord|source|error\[|decls=/.test(line)
        )
        .slice(-10)
        .join(' | ')
        .slice(0, 900)
    // The two directories name different paths in the diagnostics: the runs are compared with the
    // cold run's own directory put to the warm run's.
    const asWarmDir = (text) => String(text).split(goneColdDir).join(dir)
    check(
        'a record whose rows cannot be checked against the unreadable source is not taken: the run is the cold run of the same unreadable source, character for character',
        goneCold !== null &&
            goneCold.status !== 0 &&
            gonePlain.status === goneCold.status &&
            asWarmDir(gonePlain.stdout) === asWarmDir(goneCold.stdout) &&
            asWarmDir(gonePlain.stderr) === asWarmDir(goneCold.stderr),
        `cold exit ${goneCold?.status} ${JSON.stringify(String(goneCold?.stderr)).slice(0, 400)}, warm exit ${gonePlain.status} ${JSON.stringify(String(gonePlain.stderr)).slice(0, 400)}`
    )
    check(
        'the failed run counts the record as a bad record, names what did not read, and leaves its container as it found it',
        (goneCounters['cache.miss.read.badrecord'] ?? 0) >= 1 &&
            (goneCounters['cache.source.badrecord'] ?? 0) >= 1 &&
            String(goneTrace.stderr).includes(
                "Module 'shapes' is not declared from its record: the record does not read back: the unit's source cannot be read: the unit's source file cannot be read."
            ) &&
            Buffer.compare(fs.readFileSync(shapesContainer), recordedContainer) === 0 &&
            JSON.stringify(rowsOfUnit(dir, 'shapes')) === JSON.stringify(rows),
        `counters ${JSON.stringify(Object.fromEntries(Object.entries(goneCounters).filter(([key]) => key.startsWith('cache.'))))}, rows same ${JSON.stringify(rowsOfUnit(dir, 'shapes')) === JSON.stringify(rows)}, lines ${JSON.stringify(gonePicked)}`
    )
    check(
        'once the source reads again the record is taken: no bad record and no row of the unit opened',
        goneBack.status === 0 &&
            goneBack.stdout === '2\n' &&
            (goneBackCounters['cache.miss.read.badrecord'] ?? 0) === 0 &&
            (goneBackCounters['cache.source.badrecord'] ?? 0) === 0 &&
            String(goneBack.stderr).includes(`shapes (decls=0/${rows === null ? 3 : rows.length})`) &&
            (phaseRowsOf(goneBack.stderr, 'parse', 'shapes') ?? []).length === 0,
        `exit ${goneBack.status}, stdout ${JSON.stringify(goneBack.stdout)}, counters ${JSON.stringify(Object.fromEntries(Object.entries(goneBackCounters).filter(([key]) => key.startsWith('cache.'))))}, stderr ${JSON.stringify(String(goneBack.stderr)).slice(-500)}`
    )
}

// A record whose rows no longer read back from the source the unit still holds: the record is
// not taken at all, and the unit is compiled from its source, so the run prints what a cold
// compile prints, character for character, and the container written again is the clean one.
// The plain run is the result; the traced run names the item, counts the miss, and its record is
// then taken again by the run after it.
const plainDir = path.join(work, 'pending-plain')
writeFiles(plainDir, { shapes: LIB, main: MAIN })
const plainCold = runIn(plainDir)
const corruptions = [
    {
        name: 'a pending declaration row whose text hash is not its span\'s',
        patch: () => patchRowInPlace(shapesContainer, (text) => flipHashField(text, 'first', 'text')),
        said: 'a pending declaration row does not read back: hash:',
    },
    {
        name: 'a pending declaration row whose span is not a place in the source',
        patch: () => patchRowInPlace(shapesContainer, (text) => bendSpan(text, 'Pair')),
        said: 'a pending declaration row does not read back: span:',
    },
    {
        name: 'a container whose source content digest is not the source\'s',
        patch: () =>
            fs.writeFileSync(
                shapesContainer,
                patchHeaderField(fs.readFileSync(shapesContainer), 'digest', (value) =>
                    `${value.slice(0, -1)}${value.endsWith('0') ? '1' : '0'}`
                )
            ),
        said: 'the source content digest is not the one the record was written from',
    },
]
for (const corruption of corruptions) {
    let patched = false
    let problem = ''
    try {
        corruption.patch()
        patched = true
    } catch (error) {
        problem = String(error)
    }
    const plain = patched ? runIn(dir) : null
    const plainSame =
        plain !== null &&
        plain.status === plainCold.status &&
        plain.stdout === plainCold.stdout &&
        String(plain.stderr) === String(plainCold.stderr)
    const plainDetail = `patch ${problem}, cold exit ${plainCold.status} ${JSON.stringify(plainCold.stdout)} ${JSON.stringify(String(plainCold.stderr)).slice(0, 300)}, warm exit ${plain?.status} ${JSON.stringify(plain?.stdout)} ${JSON.stringify(String(plain?.stderr)).slice(0, 300)}`
    const rewritten = plain === null ? null : fs.readFileSync(shapesContainer)
    try {
        if (patched) corruption.patch()
    } catch (error) {
        problem = String(error)
    }
    const traced = patched ? runIn(dir, ['-vv', '--time-phases']) : null
    const tracedCounters = reportOf(traced?.stderr ?? '')?.counters ?? {}
    const rewrittenAfter = traced === null ? null : fs.readFileSync(shapesContainer)
    const again = traced === null ? null : runIn(dir, ['--time-phases'])
    const againCounters = reportOf(again?.stderr ?? '')?.counters ?? {}
    const line =
        "Module 'shapes' is not declared from its record: the record does not read back: " +
        corruption.said
    check(
        `${corruption.name}: the record is not taken, and the warm run is the cold run, character for character`,
        patched && plainSame,
        plainDetail
    )
    check(
        `${corruption.name}: the miss is counted and names the item, and the container is written again as the clean record`,
        patched &&
            traced !== null &&
            traced.status === 0 &&
            traced.stdout === '2\n' &&
            (tracedCounters['cache.miss.read.badrecord'] ?? 0) >= 1 &&
            (tracedCounters['cache.source.badrecord'] ?? 0) >= 1 &&
            String(traced.stderr).includes(line) &&
            rewritten !== null &&
            Buffer.compare(rewritten, recordedContainer) === 0 &&
            rewrittenAfter !== null &&
            Buffer.compare(rewrittenAfter, recordedContainer) === 0,
        `patch ${problem}, exit ${traced?.status}, stdout ${JSON.stringify(traced?.stdout)}, counters ${JSON.stringify(Object.fromEntries(Object.entries(tracedCounters).filter(([key]) => key.startsWith('cache.'))))}, same ${rewritten !== null && Buffer.compare(rewritten, recordedContainer) === 0}/${rewrittenAfter !== null && Buffer.compare(rewrittenAfter, recordedContainer) === 0}, stderr ${JSON.stringify(String(traced?.stderr)).slice(-700)}`
    )
    check(
        `${corruption.name}: the run after it takes the rewritten record with no bad record`,
        patched &&
            again !== null &&
            again.status === 0 &&
            again.stdout === '2\n' &&
            (againCounters['cache.miss.read.badrecord'] ?? 0) === 0 &&
            (againCounters['cache.source.badrecord'] ?? 0) === 0,
        `exit ${again?.status}, stdout ${JSON.stringify(again?.stdout)}, counters ${JSON.stringify(Object.fromEntries(Object.entries(againCounters).filter(([key]) => key.startsWith('cache.'))))}`
    )
}

// A program of its own that declares the library again from its tree: the pass library program
// of `std::opt` builds `rules` and its imports (the standard library's `types` among them, which
// the same pending read declares here) and must build the unit from its declarations, not look
// for a cached body the record does not hold.
const passRun = runPassesIn(dir, ['std::opt', 'std::nvm'], ['--time-phases'])
check(
    'a pass whose library is built as a program of its own runs over the warm record of the pending unit',
    passRun.status === 0 && passRun.stdout === '2\n',
    `exit ${passRun.status}, stdout ${JSON.stringify(passRun.stdout)}, stderr ${JSON.stringify(String(passRun.stderr)).slice(-1200)}`
)

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-pending-rows: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
