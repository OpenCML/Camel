// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The batch ratchet judges each guard's count against the tip the batch merged onto. A guard the
// batch itself brings has no count at the tip: the tree it pushes states the first number, its own
// baseline row, and a count at or under that row passes (the row is lowered to the count). Without
// the row, or above it, there is nothing to measure against, and the batch is refused. A guard the
// tip already counts is held to the tip, as before.

import assert from 'node:assert/strict'
import { test } from 'node:test'

import { compareToTip } from '../../scripts/guards.mjs'
import { ratchet, sentence } from '../../scripts/lib/guards-ratchet.mjs'

const judge = (was, counts, baseline) => ratchet({ before: { counts: was }, after: { counts, baseline } })

test('a guard the batch brings, at its own baseline row, passes', () => {
    const { red, lower } = judge({ old: 3 }, { old: 3, fresh: 62 }, { old: 3, fresh: 62 })
    assert.deepEqual(red, [])
    assert.deepEqual(lower, [])
})

test('a guard the batch brings, under its own baseline row, passes and lowers the row', () => {
    const { red, lower } = judge({ old: 3 }, { old: 3, fresh: 0 }, { old: 3, fresh: 62 })
    assert.deepEqual(red, [])
    assert.deepEqual(lower, [{ name: 'fresh', from: 62, to: 0 }])
})

test('a guard the batch brings, above its own baseline row, is refused and says so', () => {
    const { red } = judge({ old: 3 }, { old: 3, fresh: 70 }, { old: 3, fresh: 62 })
    assert.equal(red.length, 1)
    assert.equal(red[0].phase, 'not-at-the-tip')
    assert.match(sentence({ red }), /fresh is 70, above 62, the baseline row the tree brings/)
})

test('a guard the batch brings with no baseline row is refused', () => {
    const { red } = judge({ old: 3 }, { old: 3, fresh: 0 }, { old: 3 })
    assert.equal(red.length, 1)
    assert.match(sentence({ red }), /carries no baseline row for it/)
})

test('a guard the tip counts is still held to the tip', () => {
    const { red } = judge({ old: 3 }, { old: 4 }, { old: 9 })
    assert.equal(red.length, 1)
    assert.equal(red[0].phase, 'rose')
})

test('the per-guard reading in batch mode makes the same judgement', () => {
    assert.equal(compareToTip(0, undefined, 62), 'introduced')
    assert.equal(compareToTip(62, undefined, 62), 'introduced')
    assert.equal(compareToTip(70, undefined, 62), 'not-at-the-tip')
    assert.equal(compareToTip(0, undefined, undefined), 'not-at-the-tip')
    assert.equal(compareToTip(4, 3, 9), 'rose')
})

test('a ruled rise passes, only with the same two numbers', () => {
    const raised = [{ guard: 'layer', from: 22, to: 31, ruling: 'D-1218-64', why: 'the new rules count edges the old ones could not see' }]
    assert.equal(judge({ layer: 22 }, { layer: 31 }, { layer: 31, _raised: raised }).red.length, 0)
    const later = judge({ layer: 31 }, { layer: 32 }, { layer: 31, _raised: raised })
    assert.equal(later.red.length, 1)
    assert.equal(later.red[0].phase, 'rose')
    const other = judge({ layer: 22 }, { layer: 33 }, { layer: 31, _raised: raised })
    assert.equal(other.red.length, 1)
    const unnamed = judge({ layer: 22 }, { layer: 31 }, { layer: 31, _raised: [{ guard: 'layer', from: 22, to: 31 }] })
    assert.equal(unnamed.red.length, 1, 'an entry without a ruling is no decision')
})
