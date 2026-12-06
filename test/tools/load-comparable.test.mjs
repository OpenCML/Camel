// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The one judgement the three callers share : `loadClassOf` reading the 1-minute load
// average against the host's core count. A reading taken with more work on the host than it has cores
// is not comparable -- the CPU time then states the scheduling the case got, not the work it did.
import assert from 'node:assert/strict'
import test from 'node:test'

import { loadClassOf, readDeviceInputs, readLoadInputs } from './load-comparable.mjs'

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
// The anchor half: the ratio gate's stability check is the same judgement, so a window whose anchor
// moved is not comparable either, and `reason` says which half decided it.
const withDrift = (load1, nproc, drift, limit) => loadClassOf({ load1, nproc, anchorDrift: { drift, limit } })

test('a quiet host with a steady anchor is comparable and names no reason', () => {
    const verdict = withDrift(3, 8, 0.05, 0.2)
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.reason, null)
    assert.equal(verdict.drift, 0.05)
    assert.equal(verdict.driftLimit, 0.2)
    assert.equal(loadClassOf({ load1: 3, nproc: 8 }).reason, null)
})

test('a quiet host whose anchor moved is not comparable, and the reason names the anchor', () => {
    const verdict = withDrift(3, 8, 0.31, 0.2)
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'anchorDrift')
    assert.match(verdict.sentence, /the anchor moved 31\.0% over the window \(limit 20%\)/)
})

test('a busy host is not comparable whatever the anchor did; both bad is the load, by the fixed order', () => {
    assert.equal(withDrift(40, 8, 0.01, 0.2).reason, 'load')
    const both = withDrift(40, 8, 0.5, 0.2)
    assert.equal(both.comparable, false)
    assert.equal(both.reason, 'load')
    assert.match(both.sentence, /carrying more work than it has cores/)
    assert.match(both.sentence, /and the anchor moved 50\.0% over the window/)
})

test('an unreadable host with a moved anchor is not comparable either, and says both', () => {
    const verdict = loadClassOf({ load1: null, nproc: 8, anchorDrift: { drift: 0.4, limit: 0.2 } })
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'anchorDrift')
    assert.match(verdict.sentence, /reports no 1-minute load average, and the anchor moved/)
})

// The host half: a reading taken on a machine other than the table's is a different measurement, not
// a slower one, so it is the same judgement and the same `reason`.
test('a reading taken on the table\'s own host, quiet, is comparable and names no reason', () => {
    const verdict = loadClassOf({ load1: 3, nproc: 8, host: { now: 'tangshan88', table: 'tangshan88' } })
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.reason, null)
    assert.match(verdict.sentence, /load 3\.00 of 8 cores/)
})

test('a reading taken on another host is not comparable, and the reason names the host', () => {
    const verdict = loadClassOf({
        load1: 3,
        nproc: 8,
        anchorDrift: { drift: 0.01, limit: 0.2 },
        host: { now: 'workstation', table: 'tangshan88' },
    })
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'host')
    assert.match(verdict.sentence, /the table records `tangshan88` and this reading was taken on `workstation`/)
})

// The device half: a CUDA card is shared hardware. A card another process holds memory on, or is
// running kernels on, makes what a case on it states a reading of the machine rather than of the
// code -- the same judgement the load half makes, applied to the other shared resource.
const card = (ordinal, { utilPct = 1, foreign = [] } = {}) => ({
    ordinal,
    utilPct,
    memoryUsedMiB: 100,
    memoryTotalMiB: 24576,
    foreign,
})

test('a card nothing else is using keeps a quiet host comparable, and the sentence says so', () => {
    const verdict = loadClassOf({ load1: 3, nproc: 8, device: { asked: true, cards: [card(0)] } })
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.reason, null)
    assert.match(verdict.sentence, /card\(s\) 0 were held by no other process/)
    assert.deepEqual(verdict.device.busy, [])
    assert.equal(verdict.device.asked, true)
})

test('a card another process holds memory on is not comparable, and the reason is `device busy`', () => {
    const verdict = loadClassOf({
        load1: 3,
        nproc: 8,
        device: { asked: true, cards: [card(0, { utilPct: 78, foreign: [{ pid: 12345, usedMiB: 19000 }] })] },
    })
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'device busy')
    assert.deepEqual(verdict.device.busy, [0])
    assert.match(verdict.sentence, /card 0 \(.*pid 12345 holding 19000 MiB, 78% utilization\)/)
    assert.match(verdict.sentence, /co-tenant/)
})

test('a card busy only by utilization is busy too: a process that names no memory is still running kernels', () => {
    const verdict = loadClassOf({ load1: 3, nproc: 8, device: { asked: true, cards: [card(2, { utilPct: 40 })] } })
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'device busy')
    assert.match(verdict.sentence, /card 2 \(.*40% utilization\)/)
})

test('a card at the floor is idle and one above it is not', () => {
    assert.equal(loadClassOf({ load1: 3, nproc: 8, device: { asked: true, cards: [card(0, { utilPct: 9 })] } }).comparable, true)
    assert.equal(loadClassOf({ load1: 3, nproc: 8, device: { asked: true, cards: [card(0, { utilPct: 10 })] } }).comparable, false)
})

test('only the cards the cases named are judged: a busy card this run never touched says nothing', () => {
    const verdict = loadClassOf({
        load1: 3,
        nproc: 8,
        device: { asked: true, cards: [card(0), card(1, { utilPct: 90, foreign: [{ pid: 7, usedMiB: 1000 }] })] },
    })
    // Card 1 is in the figure because the caller asked about it; a caller that did not ask does not
    // see it at all, which is the case below.
    assert.equal(verdict.comparable, false)
    const unasked = loadClassOf({ load1: 3, nproc: 8 })
    assert.equal(unasked.comparable, true)
    assert.equal(unasked.device.asked, false)
    assert.doesNotMatch(unasked.sentence, /card/)
})

test('the cards were not read is not "the cards are idle": it decides nothing, like a missing load', () => {
    const verdict = loadClassOf({ load1: 3, nproc: 8, device: { asked: false, cards: [], readError: 'nvidia-smi: ENOENT' } })
    assert.equal(verdict.comparable, true)
    assert.equal(verdict.reason, null)
    assert.equal(verdict.device.asked, false)
})

test('a busy host with a busy card is the load by the fixed order, and the sentence still names the card count', () => {
    const verdict = loadClassOf({
        load1: 40,
        nproc: 32,
        device: { asked: true, cards: [card(0, { foreign: [{ pid: 9, usedMiB: 100 }] })] },
    })
    assert.equal(verdict.reason, 'load')
    assert.match(verdict.sentence, /carrying more work than it has cores/)
})

test('readDeviceInputs reads the cards the caller named, and its two figures are the ones it reports', () => {
    const answers = {
        '--query-gpu=index,uuid,memory.used,memory.total,utilization.gpu':
            '0, GPU-aaa, 512, 24576, 2\n1, GPU-bbb, 20000, 24576, 77\n',
        '--query-compute-apps=gpu_uuid,pid,used_memory': 'GPU-bbb, 4242, 19000\nGPU-bbb, 99, 500\n',
    }
    const device = readDeviceInputs({
        ordinals: [0, 1],
        run: (args) => ({ status: 0, stdout: answers[args[0]] ?? '', stderr: '' }),
    })
    assert.equal(device.asked, true)
    assert.deepEqual(device.cards.map((entry) => entry.ordinal), [0, 1])
    assert.deepEqual(device.cards[0].foreign, [])
    assert.deepEqual(device.cards[1].foreign, [
        { pid: 4242, usedMiB: 19000 },
        { pid: 99, usedMiB: 500 },
    ])
    const verdict = loadClassOf({ load1: 3, nproc: 8, device })
    assert.equal(verdict.comparable, false)
    assert.equal(verdict.reason, 'device busy')
})

test('readDeviceInputs skips this run\'s own pids, so its own cases do not read as a co-tenant', () => {
    const device = readDeviceInputs({
        ordinals: [0],
        ownPids: [4242],
        run: (args) =>
            args[0] === '--query-gpu=index,uuid,memory.used,memory.total,utilization.gpu'
                ? { status: 0, stdout: '0, GPU-aaa, 512, 24576, 2\n' }
                : { status: 0, stdout: 'GPU-aaa, 4242, 400\n' },
    })
    assert.deepEqual(device.cards[0].foreign, [])
    assert.equal(loadClassOf({ load1: 3, nproc: 8, device }).comparable, true)
})

test('a host without nvidia-smi is "not read", never "idle"', () => {
    const device = readDeviceInputs({ ordinals: [0], run: () => ({ error: new Error('spawn nvidia-smi ENOENT'), status: null, stdout: '' }) })
    assert.equal(device.asked, false)
    assert.match(device.readError, /nvidia-smi/)
    assert.equal(loadClassOf({ load1: 3, nproc: 8, device }).comparable, true)
})

test('an ordinal no card answers for is not silently judged idle', () => {
    const device = readDeviceInputs({
        ordinals: [7],
        run: (args) =>
            args[0] === '--query-gpu=index,uuid,memory.used,memory.total,utilization.gpu'
                ? { status: 0, stdout: '0, GPU-aaa, 1, 2, 0\n' }
                : { status: 0, stdout: '' },
    })
    assert.equal(device.asked, false)
    assert.match(device.readError, /7 named no card/)
})