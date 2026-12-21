// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The module cache's invalidation table: for each change to a library, what the cache entry of a
 * unit that depends on it must do, read off a real run's `--time-phases` report.
 *
 * One row is one program of three (or four) units, compiled cold, then warm so the library and the
 * unit in between are both read back, then the library is changed and the program is compiled once
 * more. A row that must not invalidate expects the unit in between to hit; a row that must
 * invalidate expects it to miss (`cache.keymismatch`) and compile from source. Every row prints the
 * same answer before and after unless the change is a function body whose value the program prints.
 *
 * The table is the one `docs/design/release/modules/cache.cn.md` asks for: a change to a function
 * body that leaves the interface alone does not invalidate the importer; a comment added elsewhere
 * does not; a change to the interface does; and a change to the arrangement facts of a declared
 * function -- whether a call of it may be arranged freely -- does, even when the interface bytes
 * stay the same. The last row is the reason the record writes `interface` and the arrangement
 * facts separately: the test reads both out of the containers a run wrote and holds the interface
 * still while the arrangement facts move.
 *
 * One more row covers the import closure: a unit that imports a unit which imports another must be
 * invalidated when the interface of the module two imports away moves, even though its own source
 * and the interface of the unit it names did not. The key of a unit names the interfaces of its
 * whole import closure, not just the imports written on its own first line.
 *
 * Run with `node test/tools/module-cache-invalidation.test.mjs`. It needs an install (this tree's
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
        `module-cache-invalidation: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-invalidation-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [name, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, name), text)
    }
}

/** One run, with the phase report on standard error when asked. */
function runIn(dir, extraArgs = [], entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(dir, entry), 'std::nvm'], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

function phaseRows(stderr) {
    const rows = []
    const pattern = /"name":"([^"]+)","detail":"([^"]*)"/g
    let found
    while ((found = pattern.exec(stderr)) !== null) {
        rows.push({ name: found[1], detail: found[2] })
    }
    return rows
}

function cacheRows(stderr) {
    return phaseRows(stderr).filter((row) => row.name.startsWith('cache.'))
}

/** The cache rows recorded for one unit, in the order the report holds them. */
function rowsOf(stderr, unit) {
    return cacheRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

function fateOf(stderr, unit) {
    const rows = rowsOf(stderr, unit)
    return rows.length === 0 ? null : rows[0].name
}

function describe(rows) {
    return rows.length === 0
        ? 'no cache row at all'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

/** The header fields and the record text of the container a run wrote, as the reader parses them. */
function containerOf(text) {
    const headerEnd = text.indexOf('\n\n')
    const fields = {}
    for (const line of text.slice(0, headerEnd).split('\n')) {
        if (!line || line.startsWith('CAMELCMC ')) continue
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    const recordSize = Number(fields.record ?? 0)
    const record = text.slice(headerEnd + 2, headerEnd + 2 + recordSize)
    return { fields, record }
}

/** The record's single-valued fields and its effect rows, as `renderUnitRecord` writes them. */
function recordOf(text) {
    const { fields, record } = containerOf(text)
    const map = { effects: [] }
    for (const line of record.split('\n')) {
        if (!line) continue
        const space = line.indexOf(' ')
        const name = space > 0 ? line.slice(0, space) : line
        const value = space > 0 ? line.slice(space + 1) : ''
        if (name === 'effect') {
            const parts = value.split(' ')
            map.effects.push({ localId: Number(parts[0]), freelyArranged: parts[parts.length - 1] })
        } else if (!(name in map)) {
            map[name] = value
        }
    }
    return { fields, record: map }
}

function cacheText(dir, unit) {
    return fs.readFileSync(path.join(dir, '__cmc__', `${unit}.cmc`), 'latin1')
}

const LIB = `export func libv(x: int) => int {
    return x + 1
}
`
const LIB_BODY_CHANGED = `export func libv(x: int) => int {
    return x + 2
}
`
const LIB_COMMENTED = `// a comment added elsewhere in the library, one line
// and a second one, after the cache was written
${LIB}`
const LIB_MORE_EXPORTS = `${LIB}
export func extra(x: int) => int {
    return x
}
`
// The same signature and the same declared resources, but a loop in the body: a call of it is no
// longer one of the computations a pass arranges freely (design principles 3.4).
const LIB_LOOPED = `export func libv(x: int) => int {
    var s = 0;
    loop for i in 0 .. x do {
        s = s + 1;
        s
    }
    return s + 1
}
`
const MID = `import { libv } from lib

export func midv(x: int) => int {
    return libv(x) + 10
}
`
const MAIN = `import { midv } from mid

func main() sync {
    println(midv(1))
}
`

const Z = `export func zv(x: int) => int {
    return x + 1
}
`
const Z_MORE_EXPORTS = `${Z}
export func zw(x: int) => int {
    return x
}
`
const Y = `import { zv } from z

export func yv(x: int) => int {
    return zv(x) + 10
}
`
const X = `import { yv } from y

export func xv(x: int) => int {
    return yv(x) + 100
}
`
const MAIN_INDIRECT = `import { xv } from x

func main() sync {
    println(xv(1))
}
`

// Each row: the sources a cold run is given, the one source the change replaces, the unit whose
// cache entry the change is judged by, and whether the change must invalidate that entry. A change
// that moves only the library's body (or adds a comment) prints the new answer through the cached
// body of the unit in between, since the body names its callee by module and name.
const ROWS = [
    {
        key: 'body',
        name: '改库函数体（接口与排布事实不变）：不失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_BODY_CHANGED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '12\n',
        after: '13\n',
        interface: 'unchanged',
    },
    {
        key: 'comment',
        name: '在库里别处加注释（接口不变）：不失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_COMMENTED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: false,
        before: '12\n',
        after: '12\n',
        interface: 'unchanged',
    },
    {
        key: 'signature',
        name: '改库的接口（加一个导出）：失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_MORE_EXPORTS },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'changed',
    },
    {
        key: 'arrangement',
        name: '排布事实变了（接口不变）：失效',
        files: { lib: LIB, mid: MID, main: MAIN },
        change: { lib: LIB_LOOPED },
        target: 'mid',
        units: ['lib', 'mid'],
        invalidates: true,
        before: '12\n',
        after: '12\n',
        interface: 'unchanged',
        arrangement: 'changed',
    },
    {
        key: 'indirect',
        name: '改间接导入的接口（同样经 y 读 z，x 的 key 含 z）：失效',
        files: { z: Z, y: Y, x: X, main: MAIN_INDIRECT },
        change: { z: Z_MORE_EXPORTS },
        target: 'x',
        units: ['z', 'y', 'x'],
        invalidates: true,
        before: '112\n',
        after: '112\n',
        interface: 'unchanged',
        indirect: true,
    },
]

for (const row of ROWS) {
    const dir = path.join(work, row.key)
    writeFiles(dir, row.files)

    const cold = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: cold run prints ${JSON.stringify(row.before)} and misses every unit`,
        cold.status === 0 &&
            cold.stdout === row.before &&
            row.units.every((unit) => fateOf(cold.stderr, unit) === 'cache.miss'),
        `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}, stderr ${JSON.stringify(cold.stderr)}, rows ${describe(cacheRows(cold.stderr))}`
    )

    const warm = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: warm run reads every unit back`,
        warm.status === 0 &&
            warm.stdout === row.before &&
            row.units.every((unit) => fateOf(warm.stderr, unit) === 'cache.hit'),
        `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}, rows ${describe(cacheRows(warm.stderr))}`
    )

    const beforeLib = cacheText(dir, row.indirect ? 'z' : 'lib')
    const targetBefore = cacheText(dir, row.target)
    const beforeRecord = recordOf(beforeLib)
    const targetBeforeRecord = recordOf(targetBefore)
    const middleBefore = row.indirect ? cacheText(dir, 'y') : null

    writeFiles(dir, row.change)

    const changed = runIn(dir, ['--time-phases'])
    const targetFate = fateOf(changed.stderr, row.target)
    check(
        `${row.name}: the changed library is compiled again`,
        changed.status === 0 &&
            changed.stdout === row.after &&
            fateOf(changed.stderr, row.indirect ? 'z' : 'lib') !== 'cache.hit',
        `exit ${changed.status}, stdout ${JSON.stringify(changed.stdout)}, rows ${describe(cacheRows(changed.stderr))}`
    )
    check(
        `${row.name}: the dependent's cache entry ${row.invalidates ? 'is refused' : 'is still taken'}`,
        changed.status === 0 &&
            (row.invalidates
                ? targetFate === 'cache.keymismatch'
                : targetFate === 'cache.hit'),
        `target row ${targetFate}, rows ${describe(cacheRows(changed.stderr))}`
    )

    const afterLib = cacheText(dir, row.indirect ? 'z' : 'lib')
    const targetAfter = cacheText(dir, row.target)
    const afterRecord = recordOf(afterLib)
    const targetAfterRecord = recordOf(targetAfter)
    check(
        `${row.name}: the library's interface fingerprint is ${row.interface === 'changed' ? 'changed' : 'the same'}`,
        row.interface === 'changed'
            ? beforeRecord.record.interface !== afterRecord.record.interface
            : beforeRecord.record.interface === afterRecord.record.interface,
        `before ${beforeRecord.record.interface}, after ${afterRecord.record.interface}`
    )
    check(
        `${row.name}: the dependent's own interface fingerprint is unchanged`,
        targetBeforeRecord.record.interface === targetAfterRecord.record.interface,
        `before ${targetBeforeRecord.record.interface}, after ${targetAfterRecord.record.interface}`
    )
    check(
        `${row.name}: the dependent's imports key is ${row.invalidates ? 'changed' : 'the same'}`,
        row.invalidates
            ? containerOf(targetBefore).fields.imports !== containerOf(targetAfter).fields.imports
            : containerOf(targetBefore).fields.imports === containerOf(targetAfter).fields.imports,
        `before ${containerOf(targetBefore).fields.imports}, after ${containerOf(targetAfter).fields.imports}`
    )
    if (row.arrangement === 'changed') {
        const beforeFlags = beforeRecord.record.effects.map((effect) => effect.freelyArranged).join(',')
        const afterFlags = afterRecord.record.effects.map((effect) => effect.freelyArranged).join(',')
        check(
            `${row.name}: the library's arrangement facts move while the interface stays`,
            beforeFlags !== afterFlags && beforeFlags === '1' && afterFlags === '0',
            `before ${beforeFlags}, after ${afterFlags}`
        )
    }
    if (row.indirect) {
        // The unit in the middle is itself imported by the unit under test: its interface did not
        // move, so the only thing the key of x can have seen is the interface of z, two imports
        // away. Its own imports key did move, since it imports z directly.
        const middleBeforeText = middleBefore
        const middleAfterText = cacheText(dir, 'y')
        check(
            `${row.name}: the unit in the middle keeps its interface while its imports key moves`,
            recordOf(middleBeforeText).record.interface ===
                recordOf(middleAfterText).record.interface &&
                containerOf(middleBeforeText).fields.imports !==
                    containerOf(middleAfterText).fields.imports,
            `interface ${recordOf(middleBeforeText).record.interface} -> ${recordOf(middleAfterText).record.interface}, imports ${containerOf(middleBeforeText).fields.imports} -> ${containerOf(middleAfterText).fields.imports}`
        )
    }

    const again = runIn(dir, ['--time-phases'])
    check(
        `${row.name}: the next run reads the post-change entries back and prints the same answer`,
        again.status === 0 &&
            again.stdout === row.after &&
            row.units.every((unit) => fateOf(again.stderr, unit) === 'cache.hit'),
        `exit ${again.status}, stdout ${JSON.stringify(again.stdout)}, rows ${describe(cacheRows(again.stderr))}`
    )
}

fs.rmSync(work, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`module-cache-invalidation: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)