// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The unit manifests on a source build and on a cache hit, as a run prints them.
 *
 * A function-only imported unit is compiled from source and written on the first run; the next
 * run takes its body from the cache. The manifest rows of that unit are the same facts either
 * way: the unit says where it came from, its function rows are there, and the program table
 * still holds the unit. The rows are asked for with `--log-include Manifest`; a plain `-vv` run
 * keeps the output it had before the rows existed.
 *
 * Run with `node test/tools/module-manifest.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that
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
    process.stdout.write(`module-manifest: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`)
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-manifest-'))

const LIB = `func twice(x: int) => int {
    return x + x
}

export func scale(x: int) => int {
    return twice(x) * 3
}
`
const MAIN = `import { scale } from lib

func main() sync {
    println(scale(7))
}
`
fs.writeFileSync(path.join(work, 'lib.cml'), LIB)
fs.writeFileSync(path.join(work, 'main.cml'), MAIN)

function run(extraArgs, entry = 'main.cml') {
    return spawnSync(camel, [...extraArgs, path.join(work, entry), 'std::nvm'], {
        cwd: work,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

const cold = run(['-vv', '--log-include', 'Manifest'])
const warm = run(['-vv', '--log-include', 'Manifest'])
const quiet = run(['-vv'])

check(
    'cold run exits 0 and prints the answer',
    cold.status === 0 && cold.stdout === '42\n',
    `exit ${cold.status}, stdout ${JSON.stringify(cold.stdout)}`
)
check(
    'warm run exits 0 and prints the same answer',
    warm.status === 0 && warm.stdout === '42\n',
    `exit ${warm.status}, stdout ${JSON.stringify(warm.stdout)}`
)
check(
    'cold manifest says the imported unit compiled from source',
    cold.stderr.includes('ManifestUnit module=@entry/lib.cml entry=0 fromCache=0'),
    cold.stderr.slice(0, 4000)
)
check(
    'warm manifest says the imported unit came from the cache',
    warm.stderr.includes('ManifestUnit module=@entry/lib.cml entry=0 fromCache=1'),
    warm.stderr.slice(0, 4000)
)
check(
    'the cache-hit manifest keeps the imported unit function rows',
    warm.stderr.includes(
        'ManifestFunction module=@entry/lib.cml qualifiedName=lib::scale signature=(x: int) => int pure overload=0'
    ),
    warm.stderr.slice(0, 4000)
)
check(
    'the source and cache-hit function rows carry the same overload ordinal',
    cold.stderr.includes(
        'ManifestFunction module=@entry/lib.cml qualifiedName=lib::scale signature=(x: int) => int pure overload=0'
    ) &&
        warm.stderr.includes(
            'ManifestFunction module=@entry/lib.cml qualifiedName=lib::scale signature=(x: int) => int pure overload=0'
        ),
    warm.stderr.slice(0, 4000)
)
check(
    'the program table holds the imported unit on a cache hit',
    /ManifestTable module=@entry\/lib\.cml functions=\d+ instances=0/.test(warm.stderr),
    warm.stderr.slice(0, 4000)
)
check(
    'the entry source rows name the imported unit as a syntax import and by name',
    cold.stderr.includes(
            'ManifestImport module=@entry/main.cml targetModule=@entry/lib.cml targetUnitModule=@entry/lib.cml'
        ) &&
        /ManifestImport module=@entry\/main\.cml targetModule=@entry\/lib\.cml targetUnitModule=@entry\/lib\.cml[^\n]* syntaxImport=1[^\n]* nameRef=0/.test(
            cold.stderr
        ) &&
        /ManifestImport module=@entry\/main\.cml targetModule=@entry\/lib\.cml targetUnitModule=@entry\/lib\.cml[^\n]* syntaxImport=0[^\n]* nameRef=1/.test(
            cold.stderr
        ),
    cold.stderr.slice(0, 4000)
)
check(
    'a plain -vv run leaves the manifest rows out',
    !quiet.stderr.includes('ManifestUnit') && !quiet.stderr.includes('ManifestTable'),
    quiet.stderr.slice(0, 4000)
)

fs.rmSync(work, { recursive: true, force: true })

const failed = checks.filter((entry) => !entry.holds)
for (const entry of checks) {
    if (!entry.holds) {
        process.stderr.write(`FAIL ${entry.name}\n${entry.detail}\n`)
    }
}
process.stdout.write(`module-manifest: ${checks.length} checks, ${failed.length} failed\n`)
process.exit(failed.length === 0 ? 0 : 1)