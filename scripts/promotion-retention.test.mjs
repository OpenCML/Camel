// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The publish step keeps the last two promotions' records -- the current one and the one before it
 * -- and the rule lives in the tool rather than in whoever remembers to clean the reports directory.
 * These tests build report directories in a temporary tree, so the repository's own reports are not
 * touched, and they pin the two things a wrong retention gets wrong: which set goes, and whether a
 * second run is quiet.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { dropOldPromotionRecords } from './lib/promotion-retention.mjs'

const SUFFIXES = ['-durations.tsv', '-reds.tsv', '.record.json']

/** One promotion's three files, with the date prefix the real ones carry. */
function writeSet(dir, number) {
    for (const suffix of SUFFIXES) fs.writeFileSync(path.join(dir, `2026-12-05-promotion-${number}${suffix}`), `${number}\n`)
}

function scratch(t) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-retention-'))
    t.after(() => fs.rmSync(dir, { recursive: true, force: true }))
    return dir
}

function present(dir) {
    return fs.readdirSync(dir).sort()
}

function numbersIn(dir) {
    return [...new Set(present(dir).map((name) => Number(/-promotion-(\d+)/.exec(name)?.[1])).filter(Number.isInteger))].sort((a, b) => a - b)
}

test('five promotions and the fifth publishing: the three oldest sets go, the last two stay whole', (t) => {
    const dir = scratch(t)
    for (const number of [1, 2, 3, 4, 5]) writeSet(dir, number)
    const first = dropOldPromotionRecords(dir, 5)
    assert.deepEqual(first.dropped, [1, 2, 3])
    assert.deepEqual(first.kept, [5, 4])
    for (const suffix of SUFFIXES) {
        for (const number of [1, 2, 3]) {
            assert.equal(fs.existsSync(path.join(dir, `2026-12-05-promotion-${number}${suffix}`)), false, `promotion ${number}${suffix} is still there`)
        }
    }
    assert.deepEqual(numbersIn(dir), [4, 5])
    // The two kept sets are whole: a set is one promotion, and half of one left behind is a count a
    // reader cannot reconcile.
    for (const number of [4, 5]) {
        for (const suffix of SUFFIXES) {
            assert.equal(fs.existsSync(path.join(dir, `2026-12-05-promotion-${number}${suffix}`)), true, `promotion ${number}${suffix} was removed`)
        }
    }
    assert.equal(present(dir).length, 6)
})

test('a second run on the same directory drops nothing and says nothing', (t) => {
    const dir = scratch(t)
    for (const number of [1, 2, 3, 4, 5]) writeSet(dir, number)
    dropOldPromotionRecords(dir, 5)
    const before = present(dir)
    const again = dropOldPromotionRecords(dir, 5)
    assert.deepEqual(again.dropped, [])
    assert.deepEqual(again.kept, [5, 4])
    assert.deepEqual(present(dir), before)
})

test('four sets at publish: the two oldest go', (t) => {
    const dir = scratch(t)
    for (const number of [1, 2, 3, 4]) writeSet(dir, number)
    const result = dropOldPromotionRecords(dir, 4)
    assert.deepEqual(result.dropped, [1, 2])
    assert.deepEqual(result.kept, [4, 3])
    assert.deepEqual(numbersIn(dir), [3, 4])
})

test('the publish counts as present even before its record lands in this tree', (t) => {
    const dir = scratch(t)
    for (const number of [1, 2, 3, 4]) writeSet(dir, number)
    // The fifth promotion's records are committed on the measured tip, not here: the sets older than
    // the current one and the one before it still go.
    const result = dropOldPromotionRecords(dir, 5)
    assert.deepEqual(result.dropped, [1, 2, 3])
    assert.deepEqual(result.kept, [5, 4])
    assert.deepEqual(numbersIn(dir), [4])
})

test('a run behind by more than one drops every set beyond the kept two', (t) => {
    const dir = scratch(t)
    for (const number of [1, 2, 3, 4, 5, 6]) writeSet(dir, number)
    const result = dropOldPromotionRecords(dir, 7)
    assert.deepEqual(result.dropped, [1, 2, 3, 4, 5])
    assert.deepEqual(result.kept, [7, 6])
    assert.deepEqual(numbersIn(dir), [6])
})

test('nothing but a promotion record set is touched, and a set missing a file still goes', (t) => {
    const dir = scratch(t)
    fs.writeFileSync(path.join(dir, 'README.md'), 'the directory rules\n')
    fs.writeFileSync(path.join(dir, '2026-12-05-daily-all-6189227241.record.json'), '{}\n')
    fs.writeFileSync(path.join(dir, '2026-12-05-daily-all-6189227241-reds.tsv'), 'x\n')
    for (const number of [1, 2, 3]) writeSet(dir, number)
    // Promotion 1 lost its record but kept its durations table: a set that is not whole is still
    // that promotion's, and half of it left behind is a count a reader cannot reconcile.
    fs.rmSync(path.join(dir, '2026-12-05-promotion-1.record.json'))
    const result = dropOldPromotionRecords(dir, 4)
    assert.deepEqual(result.dropped, [1, 2])
    assert.equal(fs.existsSync(path.join(dir, '2026-12-05-promotion-1-durations.tsv')), false)
    assert.equal(fs.existsSync(path.join(dir, '2026-12-05-promotion-1-reds.tsv')), false)
    assert.equal(fs.existsSync(path.join(dir, 'README.md')), true)
    assert.equal(fs.existsSync(path.join(dir, '2026-12-05-daily-all-6189227241.record.json')), true)
    assert.equal(fs.existsSync(path.join(dir, '2026-12-05-daily-all-6189227241-reds.tsv')), true)
})

test('a directory that is not there is nothing to drop, not an error', (t) => {
    const dir = scratch(t)
    assert.deepEqual(dropOldPromotionRecords(path.join(dir, 'no-such-reports'), 6), { dropped: [], kept: [] })
})
test('the newest promotion that read every back end stays under narrower ones published after it', (t) => {
    const dir = scratch(t)
    const read = { 1: 'all', 2: 'all', 3: 'fvm', 4: 'fvm', 5: 'fvm' }
    for (const number of [1, 2, 3, 4, 5]) {
        writeSet(dir, number)
        fs.writeFileSync(path.join(dir, `2026-12-05-promotion-${number}.record.json`), JSON.stringify({ backends: { read: read[number] } }))
    }
    const result = dropOldPromotionRecords(dir, 5)
    assert.deepEqual(result.dropped, [1, 3, 4])
    assert.deepEqual(result.kept, [5, 2])
    assert.deepEqual(numbersIn(dir), [2, 5])
})
