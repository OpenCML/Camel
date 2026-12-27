// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-check of `scripts/lib/promotion-reading.mjs`: a `summary.json` taken with another build is
 * refused by name, and the refusal does not turn it into a red or a pass.
 *
 * A refusal here is a sentence and an untouched `rows` array -- the thing being checked is a branch,
 * so the check is a hand-written document rather than a layer run. When a real non-release summary
 * exists under `test/results/fetched/`, it is used as the input for the first two checks as well:
 * a real document is a better input than a written one, and it still costs nothing to read.
 *
 * Run: node scripts/promote.test.mjs
 */
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { readingProblems } from './lib/promotion-reading.mjs'
import { DEFAULT_CLEANUP } from './promote.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..')

let checks = 0
let failed = 0
function check(ok, what) {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${what}`)
}

// A real non-release reading if the tree has one: the build name comes from the runner, so a real
// document exercises the same field the worker reads.
function realNonReleaseSummary() {
    const dir = path.join(ROOT, 'test', 'results', 'fetched')
    let names = []
    try {
        names = fs.readdirSync(dir)
    } catch {
        return null
    }
    for (const name of names) {
        const file = path.join(dir, name, 'summary.json')
        try {
            const doc = JSON.parse(fs.readFileSync(file, 'utf8'))
            if (Array.isArray(doc.test_timings) && doc.test_timings.length > 0 && typeof doc.build === 'string' && doc.build !== 'release') {
                return { file, doc }
            }
        } catch {
            // A directory without a summary is not a candidate.
        }
    }
    return null
}

const real = realNonReleaseSummary()
const rows = [{ plan: 'smoke/core.plan.toml', name: 'a case', status: 'pass' }]

// (1) a build that is not release is refused, with the build named and "not counted as red or green".
{
    const build = real ? real.doc.build : 'RelWithDebInfo'
    const problems = readingProblems({ file: 'summary.json', rows, tier: 'fast', build })
    const said = problems.join('\n')
    check(
        said.includes(`this reading was taken with \`${build}\`, not release: a promotion takes release readings only`) &&
            said.includes('the run is not counted as red or green'),
        `a ${build} reading is refused and says it is neither red nor green${real ? ` (input: ${path.relative(ROOT, real.file)})` : ''}`,
    )
}

// (2) a document that does not say which build it measured is refused for that reason.
{
    const problems = readingProblems({ file: 'summary.json', rows, tier: 'fast', build: null })
    check(
        problems.some((one) => one === 'summary.json does not say which build it measured, so the record could not name the configuration'),
        'a reading with no `build` is refused and names the missing configuration',
    )
}

// (3) the refusal does not touch the counts: the same rows, unchanged, and the same answers as before.
{
    const before = JSON.stringify(rows)
    const problems = readingProblems({ file: 'summary.json', rows, tier: 'fast', build: 'RelWithDebInfo' })
    check(
        problems.length > 0 && JSON.stringify(rows) === before && rows.length === 1 && rows[0].status === 'pass',
        'the refusal leaves `rows` untouched, so it is neither a red nor a pass',
    )
}

// A release reading is accepted: the check must not refuse what it is for.
{
    const problems = readingProblems({ file: 'summary.json', rows, tier: 'fast', build: 'release' })
    check(problems.length === 0, 'a release reading is accepted')
}

// A job that ends early frees the host's checkout before it removes it.
{
    const steps = DEFAULT_CLEANUP.map((line) => line.match(/ -(Cancel|Clean)$/)?.[1])
    check(steps.join(' ') === 'Cancel Clean', 'the default cleanup ends the host run, then removes its checkout')
}

console.log(`\n${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)