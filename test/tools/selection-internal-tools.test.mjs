// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A change to the gate's own scripts still selects a plan, and it selects the plan that runs their
// self-checks.
//
// The failure this pins down is a selection that names a plan nobody can use in the layer the merge
// gate reads: `internal/tools/` was mapped to `feat/docs_links.plan.toml` alone, and every case of
// that plan is `tier = "slow"`, so a merge that touched only a gate script selected a plan whose
// cases the fast layer does not contain. Two merges read that as `[tier] fast: 0 plan file(s)` and
// exited 2 -- the same shape as "no plan selected", with a plan named in the record: a merge that
// cannot be measured, wearing the name of one that can.
//
// The rules are asserted as data, not by running a merge: the fixture is a change list, the answer is
// what the selector returns for it, and no build, host or plan run is involved.
//
//   node --test test/tools/selection-internal-tools.test.mjs

import { test } from 'node:test'
import assert from 'node:assert/strict'
import { plansForChanges } from '../runner.mjs'

/** The plan that runs the self-checks of the gate's own tools, and the fast layer's answer for them. */
const SELFTEST = 'feat/tools/selftest'
/** What the rule reached before: the walks of the pages, which read these `.ps1` and `.mjs` files. */
const DOCS = 'feat/docs_links'

const joined = (selection) => [...selection.names, ...selection.targets].join(' ')

for (const changed of [
    ['internal/tools/camel-remote.ps1'],
    ['internal/tools/push-hooks-guard.ps1'],
    ['internal/tools/camel-remote-args.test.ps1'],
    ['internal/tools/new-worktree.ps1', 'test/plans/feat/tools/selftest.plan.toml'],
]) {
    test(`a change to ${changed.join(', ')} selects the tool self-check plan`, () => {
        const selection = plansForChanges(changed)
        assert.ok(selection, 'null here becomes the whole fast layer: a gate-script change must select a plan')
        assert.ok(
            joined(selection).includes(SELFTEST),
            `${SELFTEST} is the plan that reads the gate's self-checks, and ${joined(selection) || '(nothing)'} is not it`,
        )
    })
}

test('the documentation walks the rule reached before are not dropped', () => {
    // Not a courtesy: `scripts/conflict-markers.mjs` and `check-doc-links.mjs --citations` read these
    // `.ps1` files, so a merge that lands the leftovers of an unfinished merge in one of them is
    // reported by docs_links and by nothing else. Keeping both is the whole point of the rule change.
    const selection = plansForChanges(['internal/tools/camel-remote.ps1'])
    assert.ok(selection, 'a gate-script change must select a plan at all')
    assert.ok(joined(selection).includes(DOCS), `docs_links reads these files and is no longer selected: ${joined(selection)}`)
})

test('no file of the change is left unmatched', () => {
    const selection = plansForChanges(['internal/tools/camel-remote.ps1'])
    assert.ok(selection, 'a gate-script change must select a plan at all')
    assert.deepEqual(selection.unmatched, [], 'every changed file is read by the rule that selected it')
})

test('the selection is plans, not the fast layer under another name', () => {
    // The widening path is what this refuses: if a future edit turned the rule into "run everything",
    // the assertions above would still pass on the name while the cost is a layer.
    const selection = plansForChanges(['internal/tools/camel-remote.ps1'])
    assert.ok(selection, 'a gate-script change must select a plan at all')
    const names = [...selection.names, ...selection.targets]
    assert.ok(names.length <= 3, `one gate script selected ${names.length} plans: ${names.join(', ')}`)
})