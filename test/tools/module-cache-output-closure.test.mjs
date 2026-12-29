// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A macro function's body is an ordinary graph with the macro mark: a unit's body carries it and
 * a hit reads it back. One imported module holds the macro and a function that calls it; the
 * program calls both the macro directly and the function. The three runs compare their answers
 * byte for byte (cache off, cold writing the container, warm reading it), the warm run takes the
 * module's unit from the cache and builds no graph of it, and no run refuses the module.
 *
 * Run with `node test/tools/module-cache-output-closure.test.mjs`. It needs an install (this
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
        `module-cache-output-closure: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-output-closure-'))

function writeFiles(dir, files) {
    fs.mkdirSync(dir, { recursive: true })
    for (const [stem, text] of Object.entries(files)) {
        fs.writeFileSync(path.join(dir, `${stem}.cml`), text)
    }
}

/** One run with the cache rooted under `cache` and nothing read beside the sources. */
function run(dir, cache, extraArgs, entry) {
    return spawnSync(
        camel,
        ['--cache-root-only', '--cache-dir', cache, ...extraArgs, path.join(dir, entry), 'std::nvm'],
        {
            cwd: dir,
            encoding: 'utf-8',
            env: { ...process.env, CAMEL_HOME: home },
            timeout: 180000,
        }
    )
}

/** One run with the cache off. */
function runOff(dir, entry) {
    return spawnSync(camel, ['--no-cache', path.join(dir, entry), 'std::nvm'], {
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

// A module with a macro function and a function that calls it.
const LIB = `#macro
export func twice(x: int) => int { return x * 2 }
export func use(x: int) => int { return twice(x) + 1 }
`
const MAIN = `import lib
func main() sync {
    println(lib::use(3))
    println(lib::twice(5))
    println(lib::use(10))
}
`
const ANSWER = '7\n10\n21\n'

{
    const dir = path.join(work, 'macro')
    writeFiles(dir, { lib: LIB, main: MAIN })
    const cache = path.join(dir, 'cmc')
    const off = runOff(dir, 'main.cml')
    const cold = run(dir, cache, ['--time-phases'], 'main.cml')
    const warm = run(dir, cache, ['--time-phases'], 'main.cml')
    const hot = run(dir, cache, ['--time-phases'], 'main.cml')
    check(
        'macro: the cache-off, cold, warm and hot runs print the same answer',
        off.status === 0 &&
            off.stdout === ANSWER &&
            cold.status === 0 &&
            cold.stdout === ANSWER &&
            warm.status === 0 &&
            warm.stdout === ANSWER &&
            hot.status === 0 &&
            hot.stdout === ANSWER,
        `off ${off.status} ${JSON.stringify(off.stdout)}, cold ${cold.status} ${JSON.stringify(
            cold.stdout
        )}, warm ${warm.status} ${JSON.stringify(warm.stdout)}, hot ${hot.status} ${JSON.stringify(
            hot.stdout
        )}`
    )
    check(
        'macro: the cold run compiles the module from source and writes its unit',
        namesOf(rowsOf(cold.stderr, 'lib')).includes('gir') &&
            !namesOf(rowsOf(cold.stderr, 'lib')).includes('cache.hit') &&
            cold.stderr.includes('cache.miss'),
        `lib rows ${describe(rowsOf(cold.stderr, 'lib'))}`
    )
    check(
        'macro: the warm run reads the module from the cache and builds no graph of it',
        namesOf(rowsOf(warm.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(warm.stderr, 'lib')).includes('gir') &&
            !namesOf(rowsOf(warm.stderr, 'lib')).includes('cache.miss') &&
            !/internal error/.test(warm.stderr),
        `lib rows ${describe(rowsOf(warm.stderr, 'lib'))} stderr ${warm.stderr}`
    )
    check(
        'macro: the hot run reads the module from the cache again',
        namesOf(rowsOf(hot.stderr, 'lib')).includes('cache.hit') &&
            !namesOf(rowsOf(hot.stderr, 'lib')).includes('gir') &&
            !namesOf(rowsOf(hot.stderr, 'lib')).includes('cache.miss'),
        `lib rows ${describe(rowsOf(hot.stderr, 'lib'))}`
    )
}

const failed = checks.filter((entry) => !entry.holds)
for (const entry of checks) {
    process.stdout.write(`${entry.holds ? 'ok  ' : 'FAIL'} ${entry.name}\n`)
    if (!entry.holds && entry.detail !== '') {
        process.stdout.write(`     ${entry.detail}\n`)
    }
}
process.stdout.write(`${checks.length} checks, ${failed.length} failed\n`)
if (failed.length > 0) {
    process.exit(1)
}
