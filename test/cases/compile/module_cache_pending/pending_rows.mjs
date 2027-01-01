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
    'a cold run writes the version that states its rows\' relations and each row\'s names',
    cold.status === 0 &&
        declarationsVersion === 10 &&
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

// The pending rows' source unreadable: the file still stands with the size and time the record
// was keyed under, so the record is still read as a hit; the names its rows leave to the source
// cannot be read back. The lookup of `Pair` is answered from the declaration the record gave,
// which holds no such name: the read is a miss of the pending stage, counted and logged, and the
// lookup fails.
const shapesFile = path.join(dir, 'shapes.cml')
const undoRead = denyRead(shapesFile)
if (undoRead !== null) {
    const gone = runIn(dir, ['-vv', '--time-phases'])
    undoRead()
    const goneCounters = reportOf(gone.stderr)?.counters ?? {}
    const gonePicked = String(gone.stderr)
        .split('\n')
        .filter((line) => !line.startsWith('{"schema"') && /shapes|Pair|keeps|error\[|decls=/.test(line))
        .slice(-14)
        .join(' | ')
        .slice(0, 900)
    check(
        'a pending read whose source is unreadable is a miss: the miss is counted, the reason logged, and the lookup has no declaration to answer it',
        gone.status !== 0 &&
            gone.stdout === '' &&
            (goneCounters['cache.miss.pending.source-context'] ?? 0) >= 1 &&
            String(gone.stderr).includes("keeps its record's declaration") &&
            String(gone.stderr).includes("the pending rows read for 'Pair' do not read back") &&
            String(gone.stderr).includes("the unit's source file cannot be read") &&
            String(gone.stderr).includes("Module 'shapes' is declared from the 0 fact row(s)") &&
            String(gone.stderr).includes("error[SemanticDiag::UnresolvedTypeReference]: Unresolved type reference: 'Pair'") &&
            JSON.stringify(rowsOfUnit(dir, 'shapes')) === JSON.stringify(rows),
        `exit ${gone.status}, stdout ${JSON.stringify(gone.stdout)}, counters ${JSON.stringify(Object.fromEntries(Object.entries(goneCounters).filter(([key]) => key.startsWith('cache.'))))}, rows same ${JSON.stringify(rowsOfUnit(dir, 'shapes')) === JSON.stringify(rows)}, lines ${JSON.stringify(gonePicked)}`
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
