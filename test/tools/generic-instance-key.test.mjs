// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two modules that declare a type with the same name and hand it to the same generic function:
 * each call prints the value of its own type. The program is run cold, warm (a second process on
 * the same module cache) and with the cache off; the three prints must be the two lines the
 * program reads out. The cold run must leave a module cache behind (so the warm run has
 * something to hit), and the warm run must not report a cache entry it could not load: an entry
 * that is refused and recompiled from source prints the right lines too, and that is not the
 * cache working.
 *
 * The four shapes are one shape per invocation: `struct` (same-named structs with different
 * fields), `enum` (same-named enums with different variants), `rest` (the type as a rest
 * argument of a pack generic) and `array` (the type as an array element, `T[]`). The fixture
 * modules sit under `test/cases/compile/generic_instance_key/<shape>/`.
 *
 * Run with `node test/tools/generic-instance-key.test.mjs <shape>`. It needs an install (this
 * tree's `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that
 * never built the tree has measured nothing and a check that answers nothing must not read as a
 * pass.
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
        `generic-instance-key: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`,
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const shapes = {
    struct: {
        want: ['{ n: 7 }', '{ text: hi, flag: true }'],
        modules: ['g', 'left', 'right', 'main'],
    },
    enum: {
        want: ['E::A(1)', 'E::X(yo)'],
        modules: ['g', 'left', 'right', 'main'],
    },
    rest: {
        want: ['{ n: 8 }', '{ text: yo, flag: false }'],
        modules: ['g', 'left', 'right', 'main'],
    },
    array: {
        want: ['{ n: 9 }', '{ text: lo, flag: true }'],
        modules: ['g', 'left', 'right', 'main'],
    },
}

const shape = process.argv[2]
if (!Object.prototype.hasOwnProperty.call(shapes, shape)) {
    process.stdout.write(`generic-instance-key: unknown shape ${JSON.stringify(shape)}\n`)
    process.exit(3)
}
const spec = shapes[shape]
const fixtureDir = path.join(repoRoot, 'test', 'cases', 'compile', 'generic_instance_key', shape)
const work = fs.mkdtempSync(path.join(os.tmpdir(), `generic-instance-key-${shape}-`))
for (const name of spec.modules) {
    fs.copyFileSync(path.join(fixtureDir, `${name}.cml`), path.join(work, `${name}.cml`))
}
const cacheDir = path.join(work, '__cache__')

/** One run: the fixture entry on std::nvm, its stdout and stderr. */
function run(extra) {
    const r = spawnSync(camel, [...extra, '--cache-dir', cacheDir, path.join(work, 'main.cml'), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 60000,
    })
    const stdout = (r.stdout || '').replace(/\r\n/g, '\n').trim()
    const stderr = (r.stderr || '').replace(/\r\n/g, '\n').trim()
    return { status: r.status, stdout, stderr }
}

const want = spec.want.join('\n')
const cold = run([])
const cachedFiles = fs.existsSync(cacheDir)
    ? fs.readdirSync(cacheDir, { recursive: true, withFileTypes: true }).filter((entry) => entry.isFile()).length
    : 0
// `-v` lets the compiler report a cache entry it refused and recompiled from source. A clean
// warm run has no such line; a silent miss is a failure even when the program prints right.
const warm = run(['-v'])
const off = run(['--no-cache'])
const readings = { cold, warm, off }
const failed = []
if (cachedFiles === 0) {
    failed.push('the cold run left no module cache for the warm run to hit')
}
for (const name of ['cold', 'warm', 'off']) {
    const reading = readings[name]
    if (reading.status !== 0) {
        failed.push(`${name} exited ${reading.status}`)
    }
    if (reading.stdout !== want) {
        failed.push(`${name} printed ${JSON.stringify(reading.stdout)}`)
    }
}
if (warm.stderr.includes('cache entry cannot be loaded')) {
    failed.push('warm refused a cache entry and recompiled from source')
}
const firstErrLine = (text) => (text.split('\n').find((line) => line.trim() !== '') || '').trim()

if (failed.length === 0) {
    process.stdout.write(
        `generic-instance-key ${shape}: cold=${cold.status} warm=${warm.status} off=${off.status} ` +
            `| checks 3, failed 0 | ok\n`,
    )
    process.stdout.write(`generic-instance-key ${shape}: ok\n`)
    process.exit(0)
}

process.stdout.write(
    `generic-instance-key ${shape}: cold=${cold.status} warm=${warm.status} off=${off.status} ` +
        `| checks 3, failed ${failed.length}\n`,
)
for (const name of ['cold', 'warm', 'off']) {
    const reading = readings[name]
    process.stdout.write(`  ${name}: exit ${reading.status} stdout ${JSON.stringify(reading.stdout)}\n`)
    if (reading.stderr) {
        process.stdout.write(`  ${name}: stderr ${firstErrLine(reading.stderr)}\n`)
    }
}
for (const line of failed) {
    process.stdout.write(`  failed: ${line}\n`)
}
process.exit(1)
