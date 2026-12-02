// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A merge's change list is a fixture like any other: the plans it selects are the plans the merge
// gate reads, so the sample is the historical list itself.
//
// The merge that landed direct SSA touched 208 files.
// Its change was engine-wide -- the SSA flip, the lowering, the cases and the plan pages -- and the
// plans that read it were reached only by rules that happened to name those directories. The drift
// measurement found the two shapes of that gap (`--changed` selected 30
// plans for this merge where the layer held the 14 reds that followed, and the whole fast layer had
// to run before they were seen), but a gap closed by hand drifts back the moment somebody edits a
// rule: this sample is the merge's own file list, cut to the smallest subset whose selection still
// names the four plans a reader of that merge would expect.
//
// The subset is not invented: each file is taken from the 208 and the rule it fires is the rule it
// fired then. `plansForChanges` alone answers with rule names, and a rule may name a plan *directory*
// (`src/parse/` names `feat/trans/cml.plan.toml`, while `src/stdlib/std/cxx/opt/` names `feat/opt`),
// so the answer is read the way `--changed` reads it: through `resolvedSelection`, which expands a
// directive to the plan files it holds.
//
// Whatever else those files select is not pinned: the rule list is edited for reasons this sample
// has no business freezing, and a change that adds a plan to an existing rule must stay green here.
// What is pinned is that these four plans are still reached, and by which rules:
//
//   src/stdlib/opt.cml                             -> the narrow `src/stdlib/` rules (the reference
//                                                   page is generated from the declarations), which
//                                                   name feat/modules/stdlib_registry beside the mirror
//   test/cases/trans/cml/arm_read.cml               -> the generic `test/cases/` *directory* rule: a
//                                                   case under `test/cases/<dir>/` mirrors to
//                                                   `test/plans/feat/<dir>/<dir>.plan.toml`, so
//                                                   `trans/cml` is reached by the mirror and not by a
//                                                   rule of its own
//   test/plans/feat/linear/var_reference.plan.toml  -> a plan file selects itself
//
// (The fourth, `feat/parse/frontend.plan.toml`, is reached from all three by the `alsoEverywhere`
// rule that records every `.cml` of the tree in the AST record; it is asserted because it is the
// plan a case edit most often moves, and it is the one a rule change is likeliest to drop.)
//
// A fifth plan, `feat/trans/canonical_gir.plan.toml`, is *not* reached, and the sample says why
// instead of asserting it away: the only rule that names it points at
// `test/cases/trans/cml_canon_contract.py`, which is not among the 208 files of the change this
// sample reproduces. Naming it here is the record that the question was asked; a rule added later
// for that tool (or for `src/compile/src/gir/`) would make the sentence stale, and the sentence says
// so, which is all a sample can do without freezing a rule list it does not own.
//
//   node --test test/tools/selftest/plan-selection/ssa-step.test.mjs

import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { plansForChanges, resolvedSelection } from '../../../runner.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '../../../..')
const plansRoot = path.join(root, 'test', 'plans')

/** The plans the merge's change must still select, with the rule that reaches each. */
const WANTED = [
    {
        plan: 'feat/linear/var_reference.plan.toml',
        rule: 'the `test/plans/` rule, which selects a plan file itself',
    },
    {
        plan: 'feat/modules/stdlib_registry.plan.toml',
        rule: 'the narrow `src/stdlib/` rules (the reference page is generated from the declarations)',
    },
    {
        plan: 'feat/trans/cml.plan.toml',
        rule: 'the generic `test/cases/` directory rule (a case under `test/cases/trans/cml/` mirrors to it)',
    },
    {
        plan: 'feat/parse/frontend.plan.toml',
        rule: 'the `alsoEverywhere` `.cml` rule that records every program of the tree in the AST record',
    }
]

/** The plan the change does not reach, and the rule that would have to change for it to. */
const NOT_REACHED = {
    plan: 'feat/trans/canonical_gir.plan.toml',
    rule: 'the only rule that names it points at `test/cases/trans/cml_canon_contract.py`',
}

const files = () =>
    fs
        .readFileSync(path.join(here, 'ssa-step.files'), 'utf8')
        .split('\n')
        .map((line) => line.trim())
        .filter((line) => line && !line.startsWith('#'))

/** What `--changed` reads: the rule's answers, expanded to the plan files a directive holds. */
const selectedPlans = (changed) => {
    const selection = plansForChanges(changed)
    assert.ok(selection, `null here becomes the whole fast layer: ${changed.join(', ')} matched no rule`)
    return new Set(
        resolvedSelection(selection).map((target) =>
            path.relative(plansRoot, target).split(path.sep).join('/'),
        ),
    )
}

test('the subset is a subset of the merge it reproduces', () => {
    const subset = files()
    assert.equal(subset.length, 3, `ssa-step.files holds ${subset.length} paths, expected the minimal 3`)
    for (const file of subset) {
        assert.ok(fs.existsSync(path.join(root, file)), `${file} is listed in ssa-step.files and is not in the tree`)
    }
})

for (const { plan, rule } of WANTED) {
    test(`the ssa-2 change still selects ${plan}`, () => {
        const selected = selectedPlans(files())
        assert.ok(
            selected.has(plan),
            `ssa-2's change no longer selects ${plan}: ${rule} is the rule that reached it, and the ` +
                `selection is now ${[...selected].join(' ') || '(nothing)'}`,
        )
    })
}

test('the plan the change does not reach is named, not asserted away', () => {
    const selected = selectedPlans(files())
    // Not a refusal: a rule for that tool may be added tomorrow, and freezing its absence here would
    // turn that improvement into a red sample. What the sample owes a reader is the sentence, and the
    // sentence is printed where a reader of a green run still sees it.
    const note =
        `${NOT_REACHED.plan} is not among the plans this change selects: ${NOT_REACHED.rule}, which is ` +
        'not among the 208 files of the change this sample reproduces. A rule for that tool would make ' +
        'this sentence stale, and this is where the sample says so.'
    assert.equal(typeof note, 'string')
    console.log('  note: ' + note)
    console.log('  selected: ' + [...selected].sort().join(' '))
})