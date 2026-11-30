// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the two autodiff tools share: where a case's expectation is written (the `[[tests]]` table
// of the plan that names it), the pass that table runs it with, and the rewrite that moves a case
// from the engine's `autodiff` to the `vjp` library. `scripts/autodiff-migration-ledger.mjs` asks
// "does the library pass the case's own expectation"; `scripts/autodiff-parity.mjs` asks "does the
// library print what the engine prints". Both read the case the same way, so the reading lives here.

import fs from 'node:fs'
import path from 'node:path'
import { expandArgs, expandTextTokens, loadPlanEntries } from '../../test/tools/run-tests.mjs'
import { scopeFor } from './plan-scope.mjs'

// The names the library owns. Every other name an `import ... from autodiff` brings stays on
// `autodiff`, which still has them (`add_tangent`, `zero_tangent`, ...).
export const LIBRARY_NAMES = new Set(['vjp', 'grad', 'with_grad'])

export function camelBinary(root) {
    const home = process.env.CAMEL_HOME || path.join(root, 'out', 'latest')
    const exe = process.platform === 'win32' ? 'camel.exe' : 'camel'
    return path.join(home, 'bin', exe)
}

// --- reading the expectations out of the plans ---------------------------------------------------
//
// A test is an entry of a plan, read through the runner's own loader (`loadPlanEntries`): `[defaults]`
// merged in, the schema checked, a plan that cannot be read an error that names it. Its arguments are
// expanded by the runner's `expandArgs` against the variables of test/vars.toml (see plan-scope.mjs),
// so `${backend}`, `${run_nvm}` and every other name mean here what they mean in a run. A test's
// pass is the first `std::` word of its expanded arguments after the case.

function readTests(file) {
    const { entries } = loadPlanEntries(file)
    const tests = []
    for (const entry of entries) {
        if (typeof entry.case !== 'string') continue
        tests.push({
            name: entry.name || '',
            case: entry.case,
            entry,
            expectExit: entry.expect_exit ?? 0,
            contains: Array.isArray(entry.expect_output_contains) ? entry.expect_output_contains : [],
        })
    }
    return tests
}

// Every case file the plan tree names, mapped to the test that describes it, together with the plan
// file it came from. A case with several tests is represented by the first that names it. The plans
// of `homeDir` are read first, in readdir order, so the cases it already covers keep the exact test
// they had before the scan widened; the rest follow by path.
export function loadExpectations(planRoot, homeDir) {
    const planFiles = []
    const collect = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) collect(full)
            else if (entry.name.endsWith('.plan.toml')) planFiles.push(full)
        }
    }
    collect(planRoot)
    const home = planFiles.filter((file) => path.dirname(file) === homeDir)
    const others = planFiles.filter((file) => path.dirname(file) !== homeDir).sort()
    const expectations = new Map()
    for (const file of [...home, ...others]) {
        for (const test of readTests(file)) {
            const target = path.resolve(path.dirname(file), test.case)
            if (!expectations.has(target)) expectations.set(target, { test, plan: file })
        }
    }
    return expectations
}

// The arguments of a test as a run spells them, for `file` as the case and `tmp` as the scratch directory.
function spelled(test, file, tmp) {
    return expandArgs(test.entry.args || [], scopeFor(test.entry, { casePath: file, tmp }))
}

export function passOf(test) {
    for (const word of spelled(test, test.case, 'tmp').slice(1)) {
        if (word.startsWith('std::')) return word
    }
    return defaultPass()
}

/** The pass a command with no pass of its own runs under: the default back end's. */
export function defaultPass() {
    return scopeFor(null, { casePath: '', tmp: '' }).backend[0]
}

// The probe: the library's transform names come from `vjp`, every other name stays on `autodiff`.
// A case that names none of the library's transforms is returned untouched (`migrated: false`).
export function rewriteImports(source) {
    const line = /^import\s*\{([^}]*)\}\s*from\s*autodiff\s*$/m.exec(source)
    if (!line) return { source, migrated: false }
    const names = line[1]
        .split(',')
        .map((n) => n.trim())
        .filter(Boolean)
    const mine = names.filter((n) => LIBRARY_NAMES.has(n))
    const theirs = names.filter((n) => !LIBRARY_NAMES.has(n))
    const replacement = []
    if (mine.length) replacement.push(`import { ${mine.join(', ')} } from vjp`)
    if (theirs.length) replacement.push(`import { ${theirs.join(', ')} } from autodiff`)
    return { source: source.replace(line[0], replacement.join('\n')), migrated: mine.length > 0 }
}

// The command the plan runs the case with: the arguments as the runner expands them (options before
// the case, a pass with its options as one word) and the environment its `envs` set.
export function commandOf(test, file, tmp) {
    const scope = scopeFor(test.entry, { casePath: file, tmp })
    const argv = expandArgs(test.entry.args || [], scope)
    const env = {}
    for (const text of test.entry.envs || []) {
        const entry = expandTextTokens(text, scope)
        const cut = entry.indexOf('=')
        env[entry.slice(0, cut)] = entry.slice(cut + 1)
    }
    return { argv: argv.length > 0 ? argv : [file, defaultPass()], env }
}
