// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A generic rule instance whose condition runs a function of a unit the cache served: the
 * instance is published in a program of its own, so the graphs its condition reaches are not the
 * program the cache load fills. The frames of the condition reach the unit's declaration graph,
 * which a hit left as an empty placeholder; the instance's program loads the hit units' bodies
 * into itself before anything is encoded, and the condition calls the loaded graph.
 *
 * Two shapes: the condition calls a function of one hit unit which calls another function of the
 * same unit, and the condition calls a function of one hit unit which calls a function of another
 * hit unit. Each is run cold (the units compile from source and write containers) and warm (the
 * units are taken from the cache and the condition still runs), on each of the four back ends,
 * and the answers of the cache off, the cold run and the warm run are compared byte for byte.
 *
 * Run with `node test/tools/module-cache-rule-instances.test.mjs`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3.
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
        `module-cache-rule-instances: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-rule-instances-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

/** One run of a program in `dir` with the cache rooted under `cache` and nothing read beside it. */
function run(dir, cache, extraArgs, entry, backend) {
    return spawnSync(
        camel,
        [
            '--cache-root-only',
            '--cache-dir',
            cache,
            ...extraArgs,
            path.join(dir, entry),
            `std::${backend}`,
        ],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
}

/** One run with the cache off. */
function runOff(dir, entry, backend) {
    return spawnSync(camel, ['--no-cache', path.join(dir, entry), `std::${backend}`], {
        cwd: dir,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 180000,
    })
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

/** The rows a run recorded for one unit: its own phases and its own cache fate. */
function rowsOf(stderr, unit) {
    return phaseRows(stderr).filter((row) => row.detail === unit || row.detail.startsWith(`${unit} `))
}

function namesOf(rows) {
    return rows.map((row) => row.name)
}

function describe(rows) {
    return rows.length === 0
        ? 'no row for the unit'
        : rows.map((row) => `${row.name}(${row.detail})`).join(', ')
}

const TYPE_CHECK = `import { Node, type_of, type_name } from graph

func inner(n: Node) => bool {
    return match type_of(n) {
        case null => false
        case t => type_name(t) == 'int'
    }
}

export func outer(n: Node) => bool {
    return inner(n)
}
`

const GUARD_HEAD = `import { rewrite } from rewrite
import { Node } from graph

func guard(n: Node) => bool {
    return UNIT_CALL
}

rule add_zero::<T>(x: T) when guard(x) { x + 0 => x }

func redex(x: int) => int {
    return x + 0
}

func main() sync {
    let p = redex
    match p->rewrite<[add_zero]> {
        case error e => sync {
            println('outer error value: ', e.kind)
            1
        }
        case q => sync {
            println('rewritten')
            0
        }
    }
}
`

const EXPECTED = 'rewritten\n'

// One hit unit: the condition calls `outer`, which calls `inner` of the same unit.
const SINGLE = {
    label: 'single',
    units: ['lib'],
    files: {
        lib: TYPE_CHECK,
        main: `import lib\n${GUARD_HEAD.replace('UNIT_CALL', 'lib::outer(n)')}`,
    },
}

// Two hit units: the condition calls `check_b` of `libb`, which calls `check_a` of `liba`, which
// calls `leaf` of `liba`.
const CROSS = {
    label: 'cross',
    units: ['liba', 'libb'],
    files: {
        liba: TYPE_CHECK.replace('export func outer', 'export func check_a'),
        libb: `import liba
import { Node } from graph

export func check_b(n: Node) => bool {
    return liba::check_a(n)
}
`,
        main: `import libb\n${GUARD_HEAD.replace('UNIT_CALL', 'libb::check_b(n)')}`,
    },
}

for (const backend of ['fvm', 'nvm', 'jit', 'prl']) {
    for (const shape of [SINGLE, CROSS]) {
        const label = `${shape.label} ${backend}`
        const dir = path.join(work, `${shape.label}-${backend}`)
        writeFiles(dir, shape.files)
        const off = runOff(dir, 'main.cml', backend)
        const cache = path.join(dir, 'cmc')
        const cold = run(dir, cache, ['--time-phases'], 'main.cml', backend)
        const coldRows = rowsOf(cold.stderr, shape.units[0])
        check(
            `${label}: the cold run compiles the unit from source and prints what the cache off prints`,
            off.status === 0 &&
                off.stdout === EXPECTED &&
                cold.status === 0 &&
                cold.stdout === EXPECTED &&
                namesOf(coldRows).includes('gir'),
            `off exit ${off.status} stdout ${JSON.stringify(off.stdout)}, cold exit ${cold.status} stdout ${JSON.stringify(
                cold.stdout
            )}, rows ${describe(coldRows)}`
        )
        const warm = run(dir, cache, ['--time-phases'], 'main.cml', backend)
        const warmRows = shape.units.map((unit) => ({ unit, rows: rowsOf(warm.stderr, unit) }))
        check(
            `${label}: the warm run takes each hit unit from the cache and the condition still runs`,
            warm.status === 0 &&
                warm.stdout === EXPECTED &&
                warmRows.every(
                    ({ rows }) =>
                        namesOf(rows).includes('cache.hit') && !namesOf(rows).includes('gir')
                ),
            `warm exit ${warm.status} stdout ${JSON.stringify(warm.stdout)}, rows ${warmRows
                .map(({ unit, rows }) => `${unit}: ${describe(rows)}`)
                .join('; ')}`
        )
        check(
            `${label}: the cache off, the cold run and the warm run print the same bytes`,
            off.stdout === cold.stdout && cold.stdout === warm.stdout,
            `stdout ${JSON.stringify([off.stdout, cold.stdout, warm.stdout])}`
        )
    }
}

let failed = 0
for (const { name, holds, detail } of checks) {
    if (holds) {
        process.stdout.write(`ok    ${name}\n`)
    } else {
        failed += 1
        process.stdout.write(`FAIL  ${name}\n`)
        if (detail) {
            process.stdout.write(`      ${detail}\n`)
        }
    }
}
process.stdout.write(`module-cache-rule-instances: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
