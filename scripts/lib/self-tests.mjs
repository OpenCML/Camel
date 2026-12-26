// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Which self-tests belong to a tool. A test carries the name of the tool it tests, alone
 * (`merge-batch.test.mjs`) or with its subject after it (`merge-batch-split.test.mjs`), beside the
 * tool or under `test/tools/`. When two tools' names fit, the longer one owns the test.
 *
 * Two readers: a merge that is not built runs the tests of the tools it changes, and the ledger of
 * `scripts/plan-inventory.mjs` counts such a test as started.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawn } from './child-process.mjs'
import { DETACH_TREE, killProcessTree } from '../../test/tools/kill-tree.mjs'

const TOOL_ROOT = /^(?:scripts|internal\/tools|test\/tools)\//
export const SELF_TEST = /\.test\.(?:mjs|ps1)$/
const PROGRAM = /\.(?:mjs|js|ps1|sh|py)$/

const nameOf = (file) => path.posix.basename(file).replace(/(?:\.test)?\.[^./]+$/, '')

/** The name of the tool that owns `test`, or null when no tool's name begins it. */
export function ownerName(test, toolNames) {
    let name = nameOf(test)
    while (!toolNames.has(name)) {
        const cut = name.lastIndexOf('-')
        if (cut < 0) return null
        name = name.slice(0, cut)
    }
    return name
}

/** The names of the tools among `files`. */
export function toolNamesOf(files) {
    return new Set(files.filter((file) => TOOL_ROOT.test(file) && PROGRAM.test(file) && !SELF_TEST.test(file)).map(nameOf))
}

/** The tests among `files` to run for `changed`: the changed tests, and those the changed tools own. */
export function selfTestsFor(changed, files) {
    const toolNames = toolNamesOf(files)
    const touched = new Set(changed)
    const names = toolNamesOf(changed)
    return files
        .filter((file) => TOOL_ROOT.test(file) && SELF_TEST.test(file))
        .filter((file) => touched.has(file) || names.has(ownerName(file, toolNames)))
        .sort()
}

// A quarter of the machine, and never fewer than four: a self-test is mostly git and node processes it waits for.
const AT_ONCE = Math.min(8, Math.max(4, Math.floor(os.cpus().length / 4)))
// Only a test that hangs may reach this: on a machine full of other work a test takes ten times what it takes alone.
const LIMIT_MS = 2400_000

/** Runs one test from the repository root; gives its exit code (null when it was ended) and output. */
function runOne(test) {
    const shell = process.platform === 'win32' ? 'powershell' : 'pwsh'
    const [program, args] = test.endsWith('.ps1') ? [shell, ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', test]] : [process.execPath, [test]]
    // Windows PowerShell started below pwsh inherits pwsh's module path and finds modules it cannot load
    // (`Get-FileHash` is then no command). Without the variable it builds its own.
    const env = Object.fromEntries(Object.entries(process.env).filter(([name]) => name.toUpperCase() !== 'PSMODULEPATH'))
    return new Promise((resolve) => {
        const child = spawn(program, args, { env, stdio: ['ignore', 'pipe', 'pipe'], detached: DETACH_TREE })
        let said = ''
        const take = (chunk) => (said = (said + chunk).slice(-2_000_000))
        child.stdout.on('data', take)
        child.stderr.on('data', take)
        const limit = setTimeout(() => {
            said += `\nended after ${LIMIT_MS / 1000} s`
            killProcessTree(child)
        }, LIMIT_MS)
        const done = (code) => {
            clearTimeout(limit)
            resolve({ test, code, said })
        }
        child.on('error', (error) => {
            said += error.message
            done(null)
        })
        child.on('close', done)
    })
}

/** What a failed test is reported by: the checks it names as failed, each with a few lines of what it saw, or its last lines when it names none. */
export function failureLines(said) {
    const lines = said.trim().split('\n')
    const named = lines.flatMap((line, at) => (/^\s*(?:FAIL|not ok)\b/.test(line) ? [lines.slice(at, at + 5)] : [])).flat()
    return named.length > 0 ? named.slice(0, 60) : lines.slice(-8)
}

// `node scripts/lib/self-tests.mjs <test>...` runs the tests, a few at a time. It prints one line for
// each, what failed in each one that did with the file its whole output is kept in, and exits 1 when
// one did.
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    // The largest first: a long test that starts last is waited for alone.
    const sizeOf = (test) => fs.statSync(test, { throwIfNoEntry: false })?.size ?? 0
    const queue = process.argv.slice(2).sort((a, b) => sizeOf(b) - sizeOf(a))
    const failed = []
    const worker = async () => {
        for (let test = queue.shift(); test !== undefined; test = queue.shift()) {
            const from = Date.now()
            const out = await runOne(test)
            process.stdout.write(`self-test ${test}: exit ${out.code} in ${Math.round((Date.now() - from) / 1000)} s\n`)
            if (out.code !== 0) failed.push(out)
        }
    }
    await Promise.all(Array.from({ length: AT_ONCE }, worker))
    for (const { test, said } of failed) {
        const kept = path.join(os.tmpdir(), `self-test-${path.basename(test)}-${process.pid}.log`)
        fs.writeFileSync(kept, said)
        process.stdout.write(`the self-test ${test} fails:\n  ${failureLines(said).join('\n  ')}\n  whole output: ${kept}\n`)
    }
    process.exitCode = failed.length > 0 ? 1 : 0
}
