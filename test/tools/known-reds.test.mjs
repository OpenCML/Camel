// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The evidence a merge reading is judged by, read from the records this repository holds.
 *
 * `camel-read/<sha>.lane` is what a plan run left behind: the plans it read (`plans=`) and the cases it
 * found red (`red=`). Two of these records are evidence a merge may hold a red known: the reading of
 * the tree the batch is merged into (a red it found was there before the batch) and, through the
 * tables, the newest promotion. A lane's own reading is not: the lane's change may be exactly what
 * makes a case red, so all it can say is which plans were read at all -- the range in which a red with
 * no reading behind it is `new` rather than `gap`.
 *
 * Two things here are easy to get wrong and are what these checks pin: the paths a record keeps are the
 * build host's (`/home/<user>/<root>/<seat>/test/plans/...`), so they have to be cut back to the tree's
 * own shape before a plan can be found by them; and a reading taken on a dirty checkout is not a
 * reading of that commit, so it may not excuse a red or claim a plan.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { planPathOf, readingOfCommit, readingsOfCommits, splitReds } from '../../scripts/lib/known-reds.mjs'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'known-reds-'))
const write = (name, text) => fs.writeFileSync(path.join(dir, name), text, 'utf8')

const clean = 'a'.repeat(40)
const dirty = 'b'.repeat(40)
write(
    `${clean}.lane`,
    [
        `commit=${clean}`,
        'dirty=0',
        'plans=/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml,/home/someone/camel-work/seat-1/test/plans/feat/exemplars.plan.toml',
        'tier=fast,slow',
        'red=opt.inline\tloop_wait_after_inline.non_contiguous_loop.refused\t/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml\t',
        '',
    ].join('\n'),
)
write(
    `${dirty}.lane`,
    [`commit=${dirty}`, 'dirty=1', 'plans=test/plans/feat/exemplars.plan.toml', 'red=exemplars\t01_scalar_boundary\tx\t', ''].join('\n'),
)

check(
    'a plan path a record keeps is cut back to the tree its run was taken on',
    planPathOf('/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml') === 'test/plans/feat/opt/inline.plan.toml',
    planPathOf('/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml'),
)
check(
    'a name that carries no plan path is taken as it stands',
    planPathOf('test/plans/feat/exemplars.plan.toml') === 'test/plans/feat/exemplars.plan.toml',
    planPathOf('test/plans/feat/exemplars.plan.toml'),
)

const one = readingOfCommit(dir, clean)
check(
    'the reading of a clean tree is read: its plans and its reds, as a plan id and a case',
    one !== null &&
        one.plans.length === 2 &&
        one.reds.has('opt.inline\tloop_wait_after_inline.non_contiguous_loop.refused'),
    JSON.stringify(one === null ? null : { plans: one.plans, reds: [...one.reds] }),
)
check('the reading of a dirty checkout speaks for nothing', readingOfCommit(dir, dirty) === null, 'dirty record was read')
check('a commit with no record answers nothing', readingOfCommit(dir, 'c'.repeat(40)) === null, 'a missing record was read')

const together = readingsOfCommits(dir, [clean, dirty, 'c'.repeat(40)])
check(
    'the readings of several commits are one list of reds and one list of covered plans, and a dirty or missing one adds neither',
    together.names.length === 1 &&
        together.plans.length === 2 &&
        together.plans.every((plan) => plan.startsWith('test/plans/')) &&
        !together.reds.has('exemplars\t01_scalar_boundary'),
    JSON.stringify({ names: together.names, plans: together.plans, reds: [...together.reds] }),
)

const rows = [
    { plan: 'opt.inline', test: 'loop_wait_after_inline.non_contiguous_loop.refused' },
    { plan: 'opt.inline', test: 'a_case_the_reading_read_and_did_not_find_red' },
    { plan: 'linear.var_reference', test: 'var_pipelines' },
    { plan: 'exemplars', test: '01_scalar_boundary' },
]
const covered = new Set(['opt.inline', 'linear.var_reference'])
const known = new Set([...together.reds, 'linear.var_reference\tvar_pipelines'])
const split = splitReds(rows, { known, covered })
check(
    'a red the evidence lists is known',
    split.newReds.every((one) => one.case !== 'loop_wait_after_inline.non_contiguous_loop.refused'),
    JSON.stringify(split.newReds),
)
check(
    'a red whose plan a reading read and did not find is new',
    split.newReds.length === 1 && split.newReds[0].case === 'a_case_the_reading_read_and_did_not_find_red',
    JSON.stringify(split.newReds),
)
check(
    'a red in a plan no reading read is set apart, not called new',
    split.gap.length === 1 && split.gap[0].plan === 'exemplars',
    JSON.stringify(split.gap),
)
const withoutRange = splitReds(rows, { known })
check(
    'with no reading to state a range, every red outside the evidence is new, as before',
    withoutRange.newReds.length === 2 && withoutRange.gap.length === 0,
    JSON.stringify({ newReds: withoutRange.newReds, gap: withoutRange.gap }),
)
check(
    'a row an old reading marked intermittent is neither new nor a gap: it keeps its own row',
    splitReds([{ plan: 'exemplars', test: 'an_unsteady_case', flaky: 'its own defect' }], { known: new Set(), covered: new Set() }).intermittent
        .length === 1,
    'a row an old reading marked intermittent was judged as new',
)

// The rule a merge's known set is built by: the base tip's own reading says what was already red; a
// lane's own reading says only that somebody read the plan. The case that rule was made for is the
// middle one below: a case green on the base and red on the lane's tree is the lane's, and calling it
// known would land exactly the red the batch brought in.
const atBase = 'd'.repeat(40)
const atLane = 'e'.repeat(40)
write(
    `${atBase}.lane`,
    [
        `commit=${atBase}`,
        'dirty=0',
        'plans=/home/someone/camel-work/seat-1/test/plans/feat/linear/var_reference.plan.toml',
        'tier=fast,slow',
        'red=linear.var_reference\tvar_param_jit\t/home/someone/camel-work/seat-1/test/plans/feat/linear/var_reference.plan.toml\t',
        '',
    ].join('\n'),
)
write(
    `${atLane}.lane`,
    [
        `commit=${atLane}`,
        'dirty=0',
        'plans=/home/someone/camel-work/seat-1/test/plans/feat/linear/var_reference.plan.toml',
        'tier=fast,slow',
        'red=linear.var_reference\ta_case_only_the_lane_found\t/home/someone/camel-work/seat-1/test/plans/feat/linear/var_reference.plan.toml\t',
        '',
    ].join('\n'),
)
const baseReading = readingsOfCommits(dir, [atBase])
const laneReading = readingsOfCommits(dir, [atLane])
const ruleRange = new Set([...baseReading.plans, ...laneReading.plans].map(() => 'linear.var_reference'))
const byRule = splitReds(
    [
        { plan: 'linear.var_reference', test: 'var_param_jit' },
        { plan: 'linear.var_reference', test: 'a_case_only_the_lane_found' },
    ],
    { known: new Set([...baseReading.reds]), covered: ruleRange },
)
check(
    'a red the base tip\'s own reading found red is known',
    !byRule.newReds.some((one) => one.case === 'var_param_jit'),
    JSON.stringify(byRule.newReds),
)
check(
    'a red only a lane\'s own reading found is new, not known: the lane\'s change may be what makes it red',
    byRule.newReds.length === 1 && byRule.newReds[0].case === 'a_case_only_the_lane_found' && byRule.intermittent.length === 0,
    JSON.stringify(byRule),
)
check(
    'the lane\'s reading still says the plan was read, so its red is new rather than a gap',
    byRule.gap.length === 0,
    JSON.stringify(byRule.gap),
)

fs.rmSync(dir, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`known-reds: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)