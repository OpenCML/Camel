// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The evidence a merge reading is judged by, from the tables and the readings it is given.
 *
 * `splitReds` is the three-way judgement: a red the evidence lists is known, a red whose plan the
 * evidence's range covers and does not name is new, and a red in a plan no reading read is set apart
 * as a gap rather than called new -- a merge is not where a case no reading covered is judged. The
 * records this used to be exercised through -- a `.lane` file per commit, holding `plans=` and one
 * `red=` line per case -- are gone: the record of a reading has one producer now
 * (`scripts/lib/read-record.mjs`), it keeps the summary beside it, and the merge no longer judges a
 * batch by a lane's own reading.
 *
 * Two things here are easy to get wrong and are what these checks pin: the paths a record keeps are
 * the build host's (`/home/<user>/<root>/<seat>/test/plans/...`), so they have to be cut back to the
 * tree's own shape before a plan can be found by them; and a reading taken on a dirty checkout is not
 * a reading of that commit, so it may not excuse a red or claim a plan.
 */

import { planPathOf, splitReds } from '../../scripts/lib/known-reds.mjs'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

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

// The evidence a merge's known set is built by: the base tip's own reading says what was already red
// and which plans it read. The middle case below is the one that rule was made for: a case green on
// the base and red on the lane's tree is the lane's, and calling it known would land exactly the red
// the batch brought in.
const baseReds = new Set(['linear.var_reference\tvar_param_jit'])
const coveredPlans = new Set(['linear.var_reference'])
const byRule = splitReds(
    [
        { plan: 'linear.var_reference', test: 'var_param_jit' },
        { plan: 'linear.var_reference', test: 'a_case_only_the_lane_found' },
    ],
    { known: new Set([...baseReds]), covered: coveredPlans },
)
check(
    "a red the base tip's own reading found red is known",
    !byRule.newReds.some((one) => one.case === 'var_param_jit'),
    JSON.stringify(byRule.newReds),
)
check(
    "a red only a lane's own reading found is new, not known: the lane's change may be what makes it red",
    byRule.newReds.length === 1 && byRule.newReds[0].case === 'a_case_only_the_lane_found' && byRule.intermittent.length === 0,
    JSON.stringify(byRule),
)
check(
    "the reading still says the plan was read, so its red is new rather than a gap",
    byRule.gap.length === 0,
    JSON.stringify(byRule.gap),
)

const rows = [
    { plan: 'opt.inline', test: 'loop_wait_after_inline.non_contiguous_loop.refused' },
    { plan: 'opt.inline', test: 'a_case_the_reading_read_and_did_not_find_red' },
    { plan: 'linear.var_reference', test: 'var_pipelines' },
    { plan: 'exemplars', test: '01_scalar_boundary' },
]
const covered = new Set(['opt.inline', 'linear.var_reference'])
const known = new Set(['opt.inline\tloop_wait_after_inline.non_contiguous_loop.refused', 'linear.var_reference\tvar_pipelines'])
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

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`known-reds: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)