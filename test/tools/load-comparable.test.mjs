// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The one judgement the three callers share : `loadClassOf` reading the 1-minute load
// average against the host's core count. A reading taken with more work on the host than it has cores
// is not comparable -- the CPU time then states the scheduling the case got, not the work it did.
import assert from 'node:assert/strict'
import test from 'node:test'

import { loadClassOf, readLoadInputs } from './load-comparable.mjs'

const at = (load1, nproc, availableCores = null) => loadClassOf({ load1, nproc, availableCores })

test('a host below its core count is comparable, whatever the absolute figure', () => {
    const verdict = at(3, 8)
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.load1, 3)
    assert.equal(verdict.nproc, 8)
    assert.match(verdict.sentence, /load 3\.00 of 8 cores/)
})

test('the same load on a host with more cores is comparable: the judgement is load against nproc', () => {
    assert.equal(at(30, 32).comparable, true)
    assert.equal(at(30, 8).comparable, false)
})

test('the line itself is not comparable: comparable needs load1 < nproc', () => {
    assert.equal(at(7.99, 8).comparable, true)
    assert.equal(at(8, 8).comparable, false)
    assert.equal(at(8.01, 8).comparable, false)
})

test('not comparable says which two figures decided it, and does not say "busy"', () => {
    const verdict = at(40, 8)
    assert.equal(verdict.comparable, false)
    assert.match(verdict.sentence, /load 40\.00 of 8 cores/)
    assert.match(verdict.sentence, /carrying more work than it has cores/)
})

test('a missing reading is not a busy host', () => {
    for (const verdict of [at(null, 8), at(3, null), at(null, null)]) {
        assert.equal(verdict.comparable, true)
        assert.match(verdict.sentence, /reports no (1-minute load average|core count)/)
    }
})

test('available cores are recorded beside the reading and do not decide it', () => {
    const under = at(3, 8, 2)
    assert.equal(under.comparable, true)
    assert.equal(under.availableCores, 2)
    assert.match(under.sentence, /2 available to this run/)
    // A run given four of eight cores is still comparable at load 6: the host's own load decides.
    assert.equal(at(6, 8, 4).comparable, true)
    assert.equal(at(10, 8, 4).comparable, false)
})

test('strings are read as the numbers they are, and a nonsense figure is a missing one', () => {
    assert.equal(at('3', '8').comparable, true)
    assert.equal(at('busy', 8).comparable, true)
    assert.equal(at('busy', 8).load1, null)
})

test('readLoadInputs pins both host figures for the self-test', () => {
    const pinned = readLoadInputs({ env: { CAMEL_RUNNER_LOAD_FOR_SELFTEST: '40', CAMEL_RUNNER_NPROC_FOR_SELFTEST: '8' } })
    assert.deepEqual(pinned, { load1: 40, nproc: 8, availableCores: null })
    assert.equal(loadClassOf(pinned).comparable, false)
    const quiet = readLoadInputs({ env: { CAMEL_RUNNER_LOAD_FOR_SELFTEST: '3', CAMEL_RUNNER_NPROC_FOR_SELFTEST: '8' } })
    assert.equal(loadClassOf(quiet).comparable, true)
})

test('readLoadInputs records the invoice width, and a pinned "none" is an unreadable load', () => {
    const inputs = readLoadInputs({
        env: { CAMEL_RUNNER_LOAD_FOR_SELFTEST: 'none', CAMEL_RUNNER_NPROC_FOR_SELFTEST: '8', CAMEL_AVAILABLE_CORES: '6' },
    })
    assert.equal(inputs.load1, null)
    assert.equal(inputs.availableCores, 6)
    const verdict = loadClassOf(inputs)
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.availableCores, 6)
})