// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the two autodiff tools share: where a case's expectation is written (the `[[tests]]` table
// of the plan that names it), the pass that table runs it with, and the rewrite that moves a case
// from the engine's `autodiff` to the `vjp` library. `scripts/autodiff-migration-ledger.mjs` asks
// "does the library pass the case's own expectation"; `scripts/autodiff-parity.mjs` asks "does the
// library print what the engine prints". Both read the case the same way, so the reading lives here.

import fs from 'node:fs'
import path from 'node:path'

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
// Each `[[tests]]` table is a flat run of `key = value` lines; `args` is the only list. A test's pass
// is the first word of `args` that is not the case itself, with `${run_nvm}` and friends spelled out.
const PASS_WORDS = {
    '${run_nvm}': 'std::nvm',
    '${run_fvm}': 'std::fvm',
    '${run_jit}': 'std::jit',
    '${run_prl}': 'std::prl',
    '${run_macro}': 'std::macro',
}

function tomlStrings(list) {
    return [...list.matchAll(/"((?:[^"\\]|\\.)*)"|'([^']*)'/g)].map((m) =>
        m[2] !== undefined ? m[2] : m[1].replace(/\\(.)/g, '$1'),
    )
}

function readTests(file) {
    const text = fs.readFileSync(file, 'utf8')
    const tests = []
    for (const block of text.split(/^\[\[tests\]\]$/m).slice(1)) {
        const test = { name: '', case: '', args: [], expectExit: 0, contains: [] }
        const name = /^name = "([^"]*)"/m.exec(block)
        if (name) test.name = name[1]
        const kase = /^case = "([^"]*)"/m.exec(block)
        if (!kase) continue
        test.case = kase[1]
        const run = /^args = \[(.*)\]/m.exec(block)
        if (run) {
            test.args = [...run[1].matchAll(/"([^"]*)"/g)].map((m) => m[1].replace('${case}', test.case))
        }
        // The command line as written, for `commandOf`: a word is a TOML string in either quote style.
        test.rawArgs = run ? tomlStrings(run[1]) : []
        const envs = /^envs = \[(.*)\]/m.exec(block)
        test.envs = envs ? tomlStrings(envs[1]) : []
        const exit = /^expect_exit = (-?\d+)/m.exec(block)
        if (exit) test.expectExit = Number(exit[1])
        const contains = /^expect_output_contains = \[(.*)\]/m.exec(block)
        test.contains = contains ? [...contains[1].matchAll(/"([^"]*)"/g)].map((m) => m[1]) : []
        tests.push(test)
    }
    return tests
}

// Every case file the plan tree names, mapped to the test that describes it, together with the plan
// file it came from. A case with several tests (one per backend) is represented by its `nvm` test
// when it has one; when it has none, by its first test. The plans of `homeDir` are read first, in
// readdir order, so the cases it already covers keep the exact test they had before the scan widened;
// the rest follow by path.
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
            const seen = expectations.get(target)
            if (!seen) expectations.set(target, { test, plan: file })
            else if (test.name.endsWith('.nvm') && !seen.test.name.endsWith('.nvm'))
                expectations.set(target, { test, plan: file })
        }
    }
    return expectations
}

export function passOf(test) {
    for (const word of test.args.slice(1)) {
        if (PASS_WORDS[word]) return PASS_WORDS[word]
        if (word.startsWith('std::')) return word
    }
    return 'std::nvm'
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

// The command the plan runs the case with: the arguments as the plan writes them (options before the
// case, a pass with its options as one word), with the case, `${run_nvm}`, `${backend}` and
// `${test_tmp}` spelled out -- the parity script is one run per side, so one backend -- and the
// environment its `envs` set.
export function commandOf(test, file, tmp) {
    const spell = (word) => {
        if (word === '${backend}') return 'std::nvm'
        if (PASS_WORDS[word]) return PASS_WORDS[word]
        return word.replaceAll('${case}', file).replaceAll('${test_tmp}', tmp)
    }
    const argv = test.rawArgs.map(spell)
    const env = {}
    for (const entry of test.envs) {
        const cut = entry.indexOf('=')
        env[entry.slice(0, cut)] = spell(entry.slice(cut + 1))
    }
    return { argv: argv.length > 0 ? argv : [file, 'std::nvm'], env }
}
