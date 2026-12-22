// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The reading's back ends: the default back end alone, every back end when the change touches one of
// them, and a case written for one back end running as written. Three situations, one case each, and
// each names the rule it is about:
//
//   * a change that touches no back end -- documentation, the kernel, the passes -- is read on the
//     default back end (`default_backend` of test/vars.toml, the back end `std::run` takes when no
//     pass is written), and the reading's header line says `default (<name>)`;
//   * a change that touches a path a back end is implemented in is read on every back end, because
//     the back ends are compared against each other and the edit is in what they are compared on. The
//     header line says `all (because <path> (<back end>) changed)`;
//   * a case that declares its own back end runs as declared whatever the answer is: a case written
//     for `nvm` is still listed (and so still runs) when the default names `fvm`. The header line is
//     the answer's; the copies that ran are the reading's own business, and `backendsRead` names them.
//
// The first two are asked of the selector (`backendsForChanges`) the merge and promotion tools ask;
// the third is asked of the runner's case listing, which is where a declaration becomes a copy. No
// install and no build: the listing reads plan files and executes nothing.

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const TEST = path.join(ROOT, 'test')
const load = (rel) => import(pathToFileURL(path.join(ROOT, rel)).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const { defaultBackend } = await load('scripts/lib/plan-scope.mjs')
const { backendsForChanges } = await import(pathToFileURL(path.join(TEST, 'runner.mjs')).href)
const defaultName = defaultBackend()
const vars = (await import(pathToFileURL(path.join(TEST, 'tools', 'toml-lite.mjs')).href)).parseTomlFile
    ? (await import(pathToFileURL(path.join(TEST, 'tools', 'toml-lite.mjs')).href)).parseTomlFile(path.join(TEST, 'vars.toml'))
    : {}

// ---- the default back end is the one the configuration names ---------------------------------------
check(
    'the default back end is a back end the tree can run',
    typeof defaultName === 'string' && defaultName !== '' && vars[`run_${defaultName}`] !== undefined,
    `${defaultName} has no run_${defaultName} in test/vars.toml`,
)
check(
    'a change that touches no back end is read on the default back end alone',
    (() => {
        const answer = backendsForChanges(['docs/test-plans.md', 'src/kernel/diagnostics/render.cpp', 'test/cases/linear/fib.cml'])
        return Array.isArray(answer.backends) && answer.backends.length === 1 && answer.backends[0] === defaultName && answer.why === `default (${defaultName})`
    })(),
    JSON.stringify(backendsForChanges(['docs/test-plans.md'])),
)
check(
    'a documentation path that used to widen the answer does not: docs touch no back end',
    (() => {
        const answer = backendsForChanges(['docs/technical/jit/overview.md'])
        return Array.isArray(answer.backends) && answer.backends[0] === defaultName
    })(),
    JSON.stringify(backendsForChanges(['docs/technical/jit/overview.md'])),
)

// ---- a change to a back end is read on every back end ---------------------------------------------
{
    const cases = [
        ['src/stdlib/std/fvm/bytecode.cpp', 'fvm'],
        ['src/stdlib/std/nvm/nodevm.cpp', 'nvm'],
        ['src/stdlib/std/prl/prl_sched.cpp', 'prl'],
        ['src/stdlib/std/gir/printer.cpp', 'gir'],
        ['src/stdlib/jit/src/compile_pass.cpp', 'jit'],
        ['src/stdlib/std/cxx/inline.cpp', 'cxx'],
        ['src/stdlib/std/cpp/program_emitter.cpp', 'cpp'],
        ['src/stdlib/std/cml/cml.cpp', 'cml'],
        ['src/kernel/execute/executor.cpp', 'exec'],
        ['src/kernel/ops/operator_registry.cpp', 'operators'],
        ['src/kernel/core/resource_semantics.cpp', 'shared'],
        ['src/kernel/core/type/composite/func.cpp', 'shared'],
        ['src/compile/src/module_source.cpp', 'shared'],
    ]
    for (const [file, name] of cases) {
        const answer = backendsForChanges([file])
        check(
            `a change to ${name}'s sources is read on every back end`,
            answer.backends === null && answer.why === `all (because ${file} (${name}) changed)`,
            JSON.stringify(answer),
        )
    }
    const declared = backendsForChanges(['src/stdlib/std/cml/include/camel/passes/trans/cml/cml.h'])
    check(
        'the pass declarations are in the map, because rewiring the pass set changes what a back end runs',
        declared.backends === null && declared.why.includes('(cml)'),
        JSON.stringify(declared),
    )
    const several = backendsForChanges(['src/stdlib/std/fvm/bytecode.cpp', 'src/stdlib/jit/src/module.cpp'])
    check(
        'two back ends in one change are both named, and the answer is still every back end',
        several.backends === null && several.why.startsWith('all (because ') && several.why.includes('src/stdlib/jit/src/module.cpp'),
        JSON.stringify(several),
    )
    const mixed = backendsForChanges(['docs/test-plans.md', 'src/stdlib/std/fvm/bytecode.cpp'])
    check('one back end path anywhere in the change is enough', mixed.backends === null, JSON.stringify(mixed))
}

// ---- the two ways the map can be written wrong ------------------------------------------------
{
    // A path is in the map when a change to it can change what some back end actually runs. The
    // operators under `src/kernel/ops/` are one such path, and the answer must name them; prose
    // under `docs/` is not, however many files of it a change touches.
    const ops = backendsForChanges(['src/kernel/ops/operator_registry.cpp'])
    check(
        'a change to the built-in operators is read on every back end, named as operators',
        ops.backends === null && ops.why === 'all (because src/kernel/ops/operator_registry.cpp (operators) changed)',
        JSON.stringify(ops),
    )
    const prose = backendsForChanges([
        'docs/test-plans.md',
        'docs/technical/jit/overview.md',
        'docs/design-principles.cn.md',
    ])
    check(
        'no path under docs/ touches the map, however many of them a change edits',
        Array.isArray(prose.backends) && prose.backends.length === 1 && prose.backends[0] === defaultName && prose.why === `default (${defaultName})`,
        JSON.stringify(prose),
    )
}

// ---- a case written for one back end runs as written ----------------------------------------------
{
    // `test/plans/feat/compile/array_alias.plan.toml` declares `backends = ["nvm"]` on every entry, and
    // the default names another back end on purpose: the listing has to keep the declared copies.
    const run = spawnSync(
        process.execPath,
        [path.join(TEST, 'tools', 'run-tests.mjs'), '--list-cases', path.join(TEST, 'plans', 'feat', 'compile', 'array_alias.plan.toml')],
        { cwd: ROOT, encoding: 'utf8', timeout: 120000 },
    )
    const rows = (run.stdout || '')
        .split(/\r?\n/)
        .filter((line) => line.trim().startsWith('{'))
        .map((line) => JSON.parse(line))
    const copies = [...new Set(rows.map((row) => row.name.split('.').pop()))]
    check(
        'a plan that declares its own back end keeps it: its copies are listed with the default naming another',
        run.status === 0 && rows.length > 0 && copies.includes('nvm') && !copies.includes(defaultName),
        `exit ${run.status}, copies ${JSON.stringify(copies)}`,
    )
    const declaredPlan = fs.readFileSync(path.join(TEST, 'plans', 'feat', 'compile', 'array_alias.plan.toml'), 'utf8')
    check(
        'the plan the case is about still declares that back end (the case is asking what it thinks it asks)',
        /backends = \["nvm"\]/.test(declaredPlan),
    )
}

console.log(`\nbackends-default: ${checks} check(s), ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)