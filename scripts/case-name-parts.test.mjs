// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A case that runs over back ends is measured as `<plan id>/<entry name>.<back end>`, and the
 * moved-entries table records the entry alone (`<plan id>/<entry name>`). Asking the table for the
 * measured name asks with the back end attached, so an entry that changed plan id was read as `lost`
 * -- and a promotion refuses on a lost case. This pins the two-part lookup: the failing shape is an
 * entry whose own name carries a dot (`editview.block_type_not_a_function`) and that runs over four
 * back ends, so the split has to be made on the runner's back end vocabulary and never on the last
 * dot of the name.
 *
 * The back ends come from the entry the plan tree declares, and the vocabulary comes from
 * `isBackEndName` (the `run_<name>` keys of test/vars.toml), so the test reads the same two things the
 * promotion reads.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import path from 'node:path'
import fs from 'node:fs'
import { fileURLToPath } from 'node:url'
import { movedTarget, splitCaseName } from './lib/case-name-parts.mjs'
import { isBackEndName, loadPlanEntries } from '../test/tools/run-tests.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const NEW_PLAN = 'compile.edit_view_semantics'
const ENTRY = 'editview.block_type_not_a_function'
const OLD_PLAN = 'probe.editview'
const PLAN_FILE = path.join(ROOT, 'test', 'plans', 'feat', 'compile', 'edit_view_semantics.plan.toml')

function declaredBackEnds() {
    const { entries } = loadPlanEntries(PLAN_FILE)
    const entry = entries.find((one) => one.name === ENTRY)
    assert.ok(entry, `the plan tree no longer declares ${ENTRY}; this test needs an entry whose name carries a dot`)
    assert.ok(entry.name.includes('.'), `${ENTRY} is supposed to carry a dot of its own`)
    assert.ok(Array.isArray(entry.backends) && entry.backends.length > 0, `${ENTRY} is supposed to run over back ends`)
    return entry.backends
}

/** What the promotion's comparison does with one absent case name, in its own three branches. */
function classify(moved, present, name) {
    const to = movedTarget(moved, name, isBackEndName)
    if (to && present.has(to.replace('/', '\t'))) return { kind: 'renamed', to }
    return { kind: 'lost', to }
}

test('every back end copy of a dotted entry that changed plan id is renamed, not lost', () => {
    const backEnds = declaredBackEnds()
    assert.ok(backEnds.length >= 2, `the entry runs over ${backEnds.length} back end(s); the case needs more than one`)
    const moved = new Map([[`${OLD_PLAN}/${ENTRY}`, `${NEW_PLAN}/${ENTRY}`]])
    const present = new Set(backEnds.map((backEnd) => `${NEW_PLAN}/${ENTRY}.${backEnd}`.replace('/', '\t')))
    for (const backEnd of backEnds) {
        const name = `${OLD_PLAN}/${ENTRY}.${backEnd}`
        // What the promotion did before: the table was asked for the whole measured name, so the
        // back end was part of the question and the answer was always "not there".
        assert.equal(moved.get(name), undefined, `${name} is not the table's spelling; the lookup must split it`)
        const verdict = classify(moved, present, name)
        assert.equal(verdict.kind, 'renamed', `${name} was read as ${verdict.kind}`)
        assert.equal(verdict.to, `${NEW_PLAN}/${ENTRY}.${backEnd}`)
    }
})

test('the split keeps the plan id whole and takes off only a back end the vocabulary knows', () => {
    assert.ok(isBackEndName('fvm'), 'fvm is not read as a back end')
    assert.ok(!isBackEndName('fvmish'), 'a word that only looks like a back end must not be taken for one')
    assert.deepEqual(splitCaseName(`${OLD_PLAN}/${ENTRY}.fvm`, isBackEndName), { entry: `${OLD_PLAN}/${ENTRY}`, backEnd: 'fvm' })
    // The plan id carries a dot of its own: the split is at the first `/`, not at the last dot.
    assert.equal(splitCaseName(`${OLD_PLAN}/${ENTRY}.fvm`, isBackEndName).entry.split('/')[0], OLD_PLAN)
    // A dotted suffix that is no back end leaves the name as the table spells it -- and a table that
    // does not hold it under that name does not hold it at all: nothing is guessed off the dot.
    const onlyTheEntry = new Map([[`${OLD_PLAN}/${ENTRY}`, `${NEW_PLAN}/${ENTRY}`]])
    assert.deepEqual(splitCaseName(`${OLD_PLAN}/${ENTRY}.fvmish`, isBackEndName), {
        entry: `${OLD_PLAN}/${ENTRY}.fvmish`,
        backEnd: null,
    })
    assert.equal(movedTarget(onlyTheEntry, `${OLD_PLAN}/${ENTRY}.fvmish`, isBackEndName), undefined)
})

test('a case that carries no back end is still looked up under its whole name', () => {
    const moved = new Map([['docs.links/docs.snippets_compile', 'perf.docs_links/docs.snippets_compile']])
    assert.equal(
        movedTarget(moved, 'docs.links/docs.snippets_compile', isBackEndName),
        'perf.docs_links/docs.snippets_compile'
    )
    assert.equal(movedTarget(new Map(), 'docs.links/docs.snippets_compile', isBackEndName), undefined)
})