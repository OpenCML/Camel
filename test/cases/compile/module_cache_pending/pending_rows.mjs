// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A unit whose declaration rows state no facts (a user-written module of a type and generic
 * functions) is declared from its record with those rows pending, and the first lookup of a name
 * they hold reads them: the warm run opens no parse, gct or declare row for the unit, reads its
 * rows once inside `cache.pending`, parses none of them at the declaration (`decls=N/N`), and
 * prints the same answer as the cold run. The pass library program of a pass (`std::opt` builds
 * `rules` as a program of its own) declares the same unit again from its tree, and must run.
 *
 * Run with `node test/cases/compile/module_cache_pending/pending_rows.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine
 * that never built the tree has measured nothing and a check that answers nothing must not read
 * as a pass.
 */

import { spawnSync } from '../../../../scripts/lib/child-process.mjs'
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

// A module a writer of Camel writes: a type with a parameter and two generic functions. Its
// declaration rows state no facts -- a type and a generic function are read from their text --
// so the record declares the module without them and a lookup reads them.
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

const warm = runIn(dir, ['-vv', '--time-phases'])
const pendingRows = (phaseRowsOf(warm.stderr, 'cache.pending', 'shapes') ?? []).length
const pendingParse = (phaseRowsOf(warm.stderr, 'cache.pending.parse', 'shapes') ?? []).length
const warmCounters = reportOf(warm.stderr)?.counters ?? {}
check(
    'a warm run declares the library from its record, reads its rows on the first lookup, and prints the same answer',
    warm.status === 0 &&
        warm.stdout === '2\n' &&
        warm.stderr.includes(`shapes (decls=${rows === null ? 3 : rows.length}/${rows === null ? 3 : rows.length})`) &&
        warm.stderr.includes(`Module 'shapes' reads its ${rows === null ? 3 : rows.length} pending declaration row(s) (2 template(s)) on the first lookup of 'Pair'.`),
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, stderr ${JSON.stringify(warm.stderr).slice(-1200)}`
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
        (warmCounters['cache.pending.rows'] ?? 0) >= (rows === null ? 3 : rows.length) &&
        (warmCounters['cache.pending.templates'] ?? 0) >= 2,
    `pending ${pendingRows}, parse ${pendingParse}, counters ${JSON.stringify(warmCounters)}`
)
const recordAfterWarm = rowsOfUnit(dir, 'shapes')
check(
    'the record the warm run leaves states the same declaration rows as the cold one wrote',
    recordAfterWarm !== null && JSON.stringify(recordAfterWarm) === JSON.stringify(rows),
    `cold ${JSON.stringify(rows)}, warm ${JSON.stringify(recordAfterWarm)}`
)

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
