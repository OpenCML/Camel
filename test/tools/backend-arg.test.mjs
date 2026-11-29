// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// An entry that runs over several back ends must put `${backend}` in its command.
//
// `backends` expands an entry into one test per back end, and `${backend}` in `args` is what makes
// the copies differ. An entry that writes its own `args` replaces the plan's default, so it can
// leave the variable out: it then runs once per back end, every copy the same command with no back
// end pass, and the plan stays green without ever running the case on most of them. The loader
// refuses such an entry, naming the plan file, the entry and the back ends.
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { limitBackends, loadPlanTests } from './run-tests.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..', '..')
const WORK = path.join(ROOT, 'test', 'results', 'backend-arg-selftest')
let checks = 0
let failed = 0

function check(name, ok, detail) {
    checks++
    if (ok) {
        console.log(`ok    ${name}`)
    } else {
        failed++
        console.log(`FAIL  ${name}${detail ? `: ${detail}` : ''}`)
    }
}

function plan(entryArgs) {
    return [
        'id = "self.backend_arg"',
        '',
        '[defaults]',
        'kind = "behavior"',
        'args = ["${case}", "${backend}"]',
        'backends = ["nvm", "fvm"]',
        'expect_exit = 0',
        '',
        '[[tests]]',
        'name = "entry"',
        'case = "case.cml"',
        ...(entryArgs === null ? [] : [`args = ${entryArgs}`]),
        '',
    ].join('\n')
}

function load(name, text) {
    const file = path.join(WORK, `${name}.plan.toml`)
    fs.writeFileSync(file, text)
    try {
        return { tests: loadPlanTests(file).tests, file }
    } catch (error) {
        return { error: String(error.message), file }
    }
}

fs.mkdirSync(WORK, { recursive: true })

const bad = load('without', plan('["${case}"]'))
check('an entry over two back ends without ${backend} is refused', bad.error !== undefined, 'it loaded')
check(
    'the refusal names the plan file, the entry and the back ends',
    bad.error !== undefined &&
        bad.error.includes('without.plan.toml') && bad.error.includes('entry') &&
        bad.error.includes('nvm') && bad.error.includes('fvm') && bad.error.includes('${backend}'),
    bad.error,
)

const good = load('with', plan('["${case}", "${backend}"]'))
check('the same entry with ${backend} loads', good.error === undefined, good.error)
check('it loads one test per back end', good.tests !== undefined && good.tests.length === 2)

const inherited = load('inherited', plan(null))
check('an entry that keeps the default args loads', inherited.error === undefined, inherited.error)

// `--backends` keeps the listed back ends of an entry that expands, in the entry's own order, and leaves
// an entry without a back end list alone. A back end is also listed by a word of its name.
function manyPlan() {
    return [
        'id = "self.backend_filter"',
        '',
        '[defaults]',
        'kind = "behavior"',
        'args = ["${case}", "${backend}"]',
        'expect_exit = 0',
        '',
        '[[tests]]',
        'name = "wide"',
        'case = "case.cml"',
        'backends = ["nvm", "fvm", "jit", "prl", "inline_jit", "prl_fanout_all"]',
        'backends_agree = ["exit_code"]',
        '',
        '[[tests]]',
        'name = "plain"',
        'case = "case.cml"',
        'backends = false',
        'args = ["${case}"]',
        '',
        '[[tests]]',
        'name = "late"',
        'case = "case.cml"',
        'backends = ["jit", "fvm"]',
        'backends_agree = ["exit_code"]',
        '',
    ].join('\n')
}
const namesOf = (loaded) => loaded.tests.map((test) => test.name).join(',')
const unlimited = load('filter_all', manyPlan())
limitBackends(['nvm', 'fvm'])
const defaultTwo = load('filter_two', manyPlan())
limitBackends(['nvm', 'fvm', 'jit'])
const withJit = load('filter_jit', manyPlan())
limitBackends(['prl'])
const onlyPrl = load('filter_prl', manyPlan())
limitBackends(null)
check('no list keeps every back end', unlimited.tests.length === 6 + 1 + 2, namesOf(unlimited))
check(
    'a list keeps the listed back ends and leaves an entry with no back end list alone',
    namesOf(defaultTwo) === 'wide.nvm,wide.fvm,plain,late.fvm',
    namesOf(defaultTwo),
)
check(
    'a back end is listed by a word of its name (jit keeps inline_jit, prl keeps prl_fanout_all), and an entry none of whose back ends is listed runs as written',
    namesOf(withJit) === 'wide.nvm,wide.fvm,wide.jit,wide.inline_jit,plain,late.jit,late.fvm' &&
        namesOf(onlyPrl) === 'wide.prl,wide.prl_fanout_all,plain,late.jit,late.fvm',
    `${namesOf(withJit)} | ${namesOf(onlyPrl)}`,
)
const refOf = (loaded, name) => loaded.tests.find((test) => test.name === name)?.__backendReference ?? null
check(
    'the reference of the kept back ends is the first one kept, also when the entry\'s own first was dropped',
    refOf(defaultTwo, 'wide.fvm') === 'wide.nvm' && refOf(defaultTwo, 'late.fvm') === null && refOf(onlyPrl, 'wide.prl_fanout_all') === 'wide.prl' && refOf(onlyPrl, 'wide.prl') === null,
    `${refOf(defaultTwo, 'wide.fvm')} ${refOf(defaultTwo, 'late.fvm')} ${refOf(onlyPrl, 'wide.prl_fanout_all')} ${refOf(onlyPrl, 'wide.prl')}`,
)

console.log(`backend-arg: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
