// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The position a long expression is refused at is the same in every process that compiles it.
 *
 * The builders count expression layers against a fixed limit and report the layer past it, so
 * the same program is refused at the same operand no matter how much native stack the process
 * happens to have left. This runs each long chain in five separate processes and reads the
 * diagnostic position off stderr: the refusal is `ExpressionNestedTooDeep` with the limit of 448
 * layers in its message, and every process names the same line and column.
 *
 * Run with `node test/tools/expression-nesting.test.mjs`. It needs an install (this tree's
 * `out/latest`, or `CAMEL_BIN`); without one it says so and exits 3, because a machine that never
 * built the tree has measured nothing.
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const repoRoot = path.dirname(path.dirname(path.dirname(fileURLToPath(import.meta.url))))
const camel =
    process.env.CAMEL_BIN ??
    path.join(repoRoot, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

if (!fs.existsSync(camel)) {
    process.stdout.write(`expression-nesting: no camel binary at ${camel}, so nothing was measured and nothing is judged\n`)
    process.exit(3)
}
const home = path.dirname(path.dirname(camel))

const CASES = [
    {
        name: 'lit_chain_4585',
        file: 'test/cases/compile/long_expression/lit_chain_4585.cml',
        line: 2,
        column: 20311,
    },
    {
        name: 'var_chain_5000',
        file: 'test/cases/compile/long_expression/var_chain_5000.cml',
        line: 2,
        column: 22349,
    },
]
const PROCESSES = 5

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function run(file) {
    return spawnSync(camel, [file, 'std::nop'], {
        cwd: repoRoot,
        encoding: 'utf-8',
        env: { ...process.env, CAMEL_HOME: home },
        timeout: 120000,
    })
}

function readDiagnostic(stderr) {
    const name = /error\[([^\]]+)\]: ([^\n]*)/.exec(stderr)
    const position = /-->\s+.*?:(\d+):(\d+)\s*$/m.exec(stderr)
    return {
        name: name ? name[1] : null,
        message: name ? name[2] : null,
        line: position ? Number(position[1]) : null,
        column: position ? Number(position[2]) : null,
    }
}

for (const one of CASES) {
    const results = []
    for (let i = 0; i < PROCESSES; i += 1) {
        const result = run(one.file)
        const diagnostic = readDiagnostic(String(result.stderr ?? ''))
        results.push({
            status: result.status,
            signal: result.signal,
            line: diagnostic.line,
            column: diagnostic.column,
            name: diagnostic.name,
            message: diagnostic.message,
        })
    }
    for (const [i, result] of results.entries()) {
        process.stdout.write(
            `  ${one.name} process ${i + 1}: exit=${result.status} signal=${result.signal ?? 'none'} ` +
                `at ${result.line}:${result.column} ${result.name}\n`
        )
    }
    const refusal = results.every(
        (result) =>
            result.status === 1 &&
            (result.signal === null || result.signal === undefined) &&
            result.name === 'SemanticDiag::ExpressionNestedTooDeep' &&
            result.message.includes('limit of 448 layers') &&
            result.line === one.line &&
            result.column === one.column
    )
    check(
        `${one.name}: five processes refuse with ExpressionNestedTooDeep and the limit in the message`,
        refusal,
        results
            .map(
                (result, i) =>
                    `#${i + 1} exit=${result.status} signal=${result.signal} ` +
                    `${result.name} ${result.line}:${result.column} ${JSON.stringify(result.message)}`
            )
            .join('; ')
    )
    const positions = results.map((result) => `${result.line}:${result.column}`)
    check(
        `${one.name}: five processes report ${one.line}:${one.column}`,
        positions.every((position) => position === `${one.line}:${one.column}`),
        positions.join(', ')
    )
}

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(
        `${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`
    )
}
process.stdout.write(`expression-nesting: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)