// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A program of its own -- here a definition's function, encoded at fresh graph numbers by the
 * `test::expand_definitions` pass -- whose body reaches a declaration graph a cache hit left as
 * an empty placeholder: the encoding loads the hit units' bodies into the program first and
 * takes the loaded graph for the placeholder.
 *
 * The case is the softmax-derivation program run through definition expansion and then
 * `std::macro`. It is run with the cache off, then cold (units compile from source and write
 * containers under one cache root), then warm (units are read from that cache), and the answers
 * of all three are compared byte for byte. The warm run must take at least one unit from the
 * cache and must still print the expanded softmax and the same gradients.
 *
 * Run with `node test/tools/module-cache-definition-expansion.test.mjs`. It needs an install
 * (this tree's `out/latest`, or `CAMEL_BIN`) and the test-side modules built in
 * `build/test-modules`; without one it says so and exits 3.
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
        `module-cache-definition-expansion: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))
const testModules = path.join(repoRoot, 'build', 'test-modules')
const caseFile = path.join(repoRoot, 'test', 'cases', 'modules', 'definitions', 'grad.cml')
if (!fs.existsSync(testModules) || !fs.existsSync(caseFile)) {
    process.stdout.write(
        `module-cache-definition-expansion: no test-side modules at ${testModules} or no case at ${caseFile}, so nothing was measured and nothing is judged\n`
    )
    process.exit(3)
}

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'module-cache-definition-expansion-'))
const cache = path.join(work, 'cmc')

const env = {
    ...process.env,
    CAMEL_HOME: home,
    CAMEL_PACKAGES: [process.env.CAMEL_PACKAGES, testModules].filter(Boolean).join(path.delimiter),
}

function run(extraArgs) {
    return spawnSync(
        camel,
        [...extraArgs, caseFile, 'test::expand_definitions', 'std::macro'],
        {
            cwd: repoRoot,
            encoding: 'utf-8',
            env,
            timeout: 240000,
        }
    )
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

// The case says the operator's own derivative rule and the gradient through its definition are
// different algorithms that agree within a tolerance, not bit for bit: a line reads
// `<name> ok <relative difference>` while the difference is below 1e-5. The reading here is that
// every gradient is printed ok; the three runs are then held to the same bytes.
const GRADIENT_TOLERANCE = 1e-5
const GRADIENT_NAMES = ['softmax', 'softmax 0', 'log_softmax', 'mean', 'relu', 'sigmoid']
function gradientsPrinted(stdout) {
    return GRADIENT_NAMES.every((name) => {
        const line = stdout.split('\n').find((row) => row.startsWith(`${name} ok `))
        if (line === undefined) {
            return false
        }
        const relative = Number(line.slice(`${name} ok `.length))
        return Number.isFinite(relative) && relative >= 0 && relative < GRADIENT_TOLERANCE
    })
}

const off = run(['--no-cache'])
const cold = run(['--cache-root-only', '--cache-dir', cache, '--time-phases'])
const warm = run(['--cache-root-only', '--cache-dir', cache, '--time-phases'])

check(
    'definition-expansion: the cache-off run prints the expanded softmax and the gradients',
    off.status === 0 &&
        gradientsPrinted(off.stdout) &&
        off.stderr.includes('EXPANDED tensor:softmax 2\n'),
    `exit ${off.status} stdout ${JSON.stringify(off.stdout)} stderr ${off.stderr}`
)

const coldRows = phaseRows(cold.stderr)
check(
    'definition-expansion: the cold run compiles the units from source, prints the same bytes as the cache off',
    cold.status === 0 &&
        cold.stdout === off.stdout &&
        cold.stderr.includes('EXPANDED tensor:softmax 2\n') &&
        !/internal error/.test(cold.stderr) &&
        coldRows.some((row) => row.name === 'gir') &&
        !coldRows.some((row) => row.name === 'cache.hit'),
    `exit ${cold.status} stdout ${JSON.stringify(cold.stdout)} rows ${coldRows
        .map((row) => `${row.name}(${row.detail})`)
        .join(', ')} stderr ${cold.stderr}`
)

const warmRows = phaseRows(warm.stderr)
const hits = warmRows.filter((row) => row.name === 'cache.hit').map((row) => row.detail)
check(
    'definition-expansion: the warm run takes cached units, runs the expanded definition, and prints the same bytes',
    warm.status === 0 &&
        warm.stdout === off.stdout &&
        warm.stderr.includes('EXPANDED tensor:softmax 2\n') &&
        !/internal error/.test(warm.stderr) &&
        hits.length > 0 &&
        // A hit's detail is its unit's name, then the count of its declaration rows rebuilt from
        // the record in parentheses (`decls=K/M`), so the unit's row is matched by that prefix.
        hits.some((detail) => detail === 'tensor_definitions' || detail.startsWith('tensor_definitions ')),
    `exit ${warm.status} stdout ${JSON.stringify(warm.stdout)} hits [${hits.join(', ')}] rows ${warmRows
        .map((row) => `${row.name}(${row.detail})`)
        .join(', ')} stderr ${warm.stderr}`
)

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
process.stdout.write(`module-cache-definition-expansion: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
