// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A cache hit must read a function's effects the way its source does. `lib::declared` writes the
 * console by a clause; `lib::inferred` is generic and writes it by inference. The caller calls
 * them one after the other. On a warm run the unit comes from its record: a graph the record does
 * not summarise is read as read/write everything, not as pure, so the two calls keep the order
 * edge and the print order the cold and cache-off runs have.
 *
 * Run with `node test/tools/module-cache-effect-order.test.mjs`.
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
    process.stdout.write('module-cache-effect-order: no camel binary, so nothing was measured\n')
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-effect-order-'))
const cacheDir = path.join(work, '__cache__')

const LIB = `export func declared() => void uses var console {
    println("A")
}

export func inferred::<T>(x: T) => void {
    println("B")
}
`
const MAIN = `import lib

func main() {
    lib::declared()
    lib::inferred(1)
}
`
fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
fs.writeFileSync(path.join(work, 'main.cml'), MAIN)
const entry = path.join(work, 'main.cml')

function run(args) {
    const r = spawnSync(camel, args, {
        cwd: work,
        encoding: 'utf8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 300000,
    })
    return {
        status: r.status,
        stdout: (r.stdout || '').replace(/\r\n/g, '\n').trim(),
        stderr: (r.stderr || '').replace(/\r\n/g, '\n'),
    }
}

function resourcesOf(text) {
    return text
        .split('\n')
        .filter((line) => line.includes('RESOURCES '))
        .join('\n')
}

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const off = run(['--no-cache', entry, 'std::nvm'])
check('off prints A then B', off.status === 0 && off.stdout === 'A\nB', `exit ${off.status}, out ${JSON.stringify(off.stdout)}, err ${JSON.stringify(off.stderr.slice(0, 500))}`)

fs.rmSync(cacheDir, { recursive: true, force: true })
const cold = run(['--cache-dir', cacheDir, '--time-phases', entry, 'std::nvm'])
const coldResources = resourcesOf(run(['--cache-dir', cacheDir, entry, 'test::resources', 'std::nop']).stdout)
check('cold prints A then B', cold.status === 0 && cold.stdout === 'A\nB', `exit ${cold.status}, out ${JSON.stringify(cold.stdout)}, err ${JSON.stringify(cold.stderr.slice(0, 500))}`)

const warm = run(['--cache-dir', cacheDir, '--time-phases', '-v', entry, 'std::nvm'])
const warmResources = resourcesOf(run(['--cache-dir', cacheDir, '--time-phases', '-v', entry, 'test::resources', 'std::nop']).stdout)
check('warm prints A then B', warm.status === 0 && warm.stdout === 'A\nB', `exit ${warm.status}, out ${JSON.stringify(warm.stdout)}, err ${JSON.stringify(warm.stderr.slice(0, 500))}`)
check('warm took a hit on lib', /cache\.hit\b/.test(warm.stderr), warm.stderr.split('\n').filter((l) => l.includes('cache.')).join('\n'))
check('cold and warm resources agree', coldResources !== '' && coldResources === warmResources, `cold:\n${coldResources}\nwarm:\n${warmResources}`)

const hasOrder = warmResources.split('\n').some((line) => /RESOURCES order\b/.test(line))
check('warm resources keep the order edge between the two writes', hasOrder, warmResources)

const callIds = (text, name) =>
    text
        .split('\n')
        .map((line) =>
            line.match(new RegExp(`^RESOURCES node main (\\d+) FUNC (?:[^ ]*::)?${name}(?:<[^>]*>)?:`))
        )
        .filter(Boolean)
        .map((m) => m[1])
const declaredIds = callIds(warmResources, 'declared')
const inferredIds = callIds(warmResources, 'inferred')
const between = (text, a, b) =>
    text
        .split('\n')
        .some(
            (line) =>
                line.startsWith(`RESOURCES order main ${a} ${b} `) ||
                line.startsWith(`RESOURCES order main ${b} ${a} `)
        )
check(
    'warm order edge joins the declared call and the generic inferred call',
    declaredIds.length === 1 &&
        inferredIds.length === 1 &&
        between(warmResources, declaredIds[0], inferredIds[0]),
    `declared ${JSON.stringify(declaredIds)}, inferred ${JSON.stringify(inferredIds)}\n${warmResources}`
)
process.stdout.write(
    `module-cache-effect-order: cold-calls ${JSON.stringify(declaredIds)}${JSON.stringify(inferredIds)}, order ${JSON.stringify(warmResources.split('\n').filter((l) => /RESOURCES order\\b/.test(l)))}\n`
)

const failed = checks.filter((c) => !c.holds)
for (const c of checks) {
    process.stdout.write(`[${c.holds ? 'PASS' : 'FAIL'}] ${c.name}${c.holds ? '' : '\n    ' + c.detail.replace(/\n/g, '\n    ')}\n`)
}
process.stdout.write(`${checks.length - failed.length} checks, ${failed.length} failed\n`)
if (failed.length === 0) {
    process.stdout.write('module-cache-effect-order: ok\n')
}
process.exit(failed.length === 0 ? 0 : 1)
