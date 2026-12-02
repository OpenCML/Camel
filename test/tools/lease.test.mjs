// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The lease's policy against a pool that is made up here: what it holds at the start, how it grows when
// tokens come free, how it shrinks for somebody queued and for the tail of the run, and what `Slots`
// does with a case that asks for several cores or for the whole run. The helper process is not started:
// its protocol is checked by `internal/tools/host-tokens.sh self-test`.

import assert from 'node:assert/strict'
import { Lease, LEASE_TUNING, Slots } from './lease.mjs'

let checks = 0
const check = (name, fn) => {
    return Promise.resolve(fn()).then(() => {
        checks += 1
        console.log(`ok    ${name}`)
    })
}

/** A pool the lease is the only reader of: `others` hold tokens, `queued` processes wait. */
class FakePool {
    constructor(size) {
        this.size = size
        this.mine = 0
        this.others = 0
        this.queued = 0
        this.otherHolders = 0
        this.noFirst = false
    }
    free() {
        return this.size - this.mine - this.others
    }
    async hold() {
        if (this.noFirst) return { got: false, held: 0, nice: 0, waitMs: 30 }
        this.mine = 1
        return { got: true, held: 1, nice: 10, waitMs: 5 }
    }
    async grow(n) {
        if (this.queued > 0) return this.mine
        this.mine += Math.min(n, this.free())
        return this.mine
    }
    async drop(n) {
        this.mine -= n
        return this.mine
    }
    async state() {
        return {
            held: this.mine,
            free: this.free(),
            queued: this.queued,
            holders: this.otherHolders + (this.mine > 0 ? 1 : 0),
            pool: this.size,
        }
    }
    close() {}
}

function fixture({ size = 24, jobs = 8, demand = 100, others = 0, otherHolders = 0 } = {}) {
    const pool = new FakePool(size)
    pool.others = others
    pool.otherHolders = otherHolders
    const slots = new Slots(0)
    const clock = { at: 0 }
    const want = { demand }
    const lease = new Lease({ helper: pool, slots, jobs, demand: () => want.demand, now: () => clock.at })
    return { pool, slots, clock, want, lease }
}

// Start without the timer: the first reading is `start`'s, the following ones are driven by hand.
async function begin(f) {
    const answer = await f.lease.ask('hold')
    f.lease.firstWaitMs = answer.waitMs
    f.lease.nice = answer.nice
    f.lease.account(answer.held)
    await f.lease.step()
}

await check('the first token is waited for, and the rest are taken at once up to the target', async () => {
    const f = fixture()
    await begin(f)
    assert.equal(f.pool.mine, 8)
    assert.equal(f.slots.capacity, 8)
})

await check('a pool that has one token free starts the run with one, and the run grows when tokens come free', async () => {
    const f = fixture({ others: 23, otherHolders: 2 })
    await begin(f)
    assert.equal(f.pool.mine, 1)
    assert.equal(f.slots.capacity, 1)
    f.pool.others = 18
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 6)
    f.pool.others = 0
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8, 'the target is the run\'s width, not more')
    assert.equal(f.slots.capacity, 8)
})

await check('the target is never above the fair share: with five other processes the share of 24 is four', async () => {
    const f = fixture({ others: 10, otherHolders: 5 })
    await begin(f)
    assert.equal(f.pool.mine, 4)
    assert.equal(f.slots.ceiling, 4)
})

await check('somebody queued shrinks the run to its share, but only after two seconds and not at every reading', async () => {
    const f = fixture({ others: 14, otherHolders: 2 })
    await begin(f)
    assert.equal(f.pool.mine, 8)
    f.pool.queued = 1
    f.pool.others = 16
    f.pool.otherHolders = 2
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8, 'queued for one second is not a queue')
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8, 'two seconds, but the readings were one second apart: the first reading was at 1000')
    f.clock.at += 1000
    await f.lease.step()
    // holders = 2 others + this one, queued = 1: the share of 24 over 4 is 6.
    assert.equal(f.pool.mine, 6)
    assert.equal(f.slots.capacity, 6)
    f.pool.queued = 1
    f.pool.otherHolders = 3
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 6, 'a second shrink waits for the gap')
    f.clock.at += LEASE_TUNING.shrinkGapMs
    await f.lease.step()
    assert.equal(f.pool.mine, 4, 'the share fell to 24 / 5 = 4, and the gap has passed')
})

await check('tokens in use are not given back: the excess goes when the cases that hold it have ended', async () => {
    const f = fixture({ others: 14, otherHolders: 2 })
    await begin(f)
    // Six permits are in use by running cases.
    for (let i = 0; i < 6; i++) await f.slots.acquire(1)
    f.pool.queued = 1
    f.clock.at += 1000
    await f.lease.step()
    f.clock.at += 1000
    await f.lease.step()
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.slots.capacity, 6, 'the capacity follows the share at once')
    assert.equal(f.pool.mine, 8 - 2, 'only the two idle tokens went back')
    f.slots.release(1)
    f.lease.kick()
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(f.pool.mine, 6)
})

await check('the tail of the run gives back what the cases left cannot use, at once', async () => {
    const f = fixture()
    await begin(f)
    assert.equal(f.pool.mine, 8)
    f.want.demand = 3
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 3)
    assert.equal(f.slots.capacity, 3)
    assert.equal(f.lease.stats.tailTokens, 5)
})

await check('a case that asks for four cores starts when four permits are free, and a run of one waits and then grows', async () => {
    const f = fixture({ others: 23, otherHolders: 2, demand: 10 })
    await begin(f)
    assert.equal(f.slots.capacity, 1)
    let started = false
    const wide = f.slots.acquire(4).then((taken) => {
        started = true
        return taken
    })
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(started, false)
    f.pool.others = 18
    f.clock.at += 1000
    await f.lease.step()
    const taken = await wide
    assert.equal(taken, 4)
    assert.equal(f.slots.free, f.slots.capacity - 4)
})

await check('a request for more than the share is satisfied with the share', async () => {
    const f = fixture({ others: 14, otherHolders: 5, demand: 100 })
    await begin(f)
    assert.equal(f.slots.ceiling, 4)
    const taken = await f.slots.acquire(8)
    assert.equal(taken, 4)
})

await check('a serial case holds every permit there is, and the capacity does not grow under it', async () => {
    const f = fixture({ others: 23, otherHolders: 2, demand: 20 })
    await begin(f)
    assert.equal(f.slots.capacity, 1)
    const taken = await f.slots.acquire(8, false, true)
    assert.equal(taken, 1)
    f.pool.others = 0
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 1, 'no growth while the serial case runs')
    f.slots.release(taken, true)
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8)
})

await check('a run that got no first token has no capacity limit and says so', async () => {
    const f = fixture()
    f.pool.noFirst = true
    await f.lease.start()
    assert.equal(f.lease.failed, true)
    const taken = await f.slots.acquire(1)
    assert.equal(taken, 1)
})

await check('without a pool the slots are the run\'s width and nothing changes', async () => {
    const slots = new Slots(8)
    const taken = await slots.acquire(3)
    assert.equal(taken, 3)
    assert.equal(slots.free, 5)
    const all = slots.acquire(8, false, true)
    let started = false
    all.then(() => {
        started = true
    })
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(started, false)
    slots.release(3)
    assert.equal(await all, 8)
    assert.equal(slots.free, 0)
})

await check('growth stops at the cases left and at the width, and waits while somebody is queued', async () => {
    const f = fixture({ others: 23, otherHolders: 2, demand: 3 })
    await begin(f)
    assert.equal(f.pool.mine, 1)
    f.pool.queued = 1
    f.pool.others = 0
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 1, 'a free token is not taken from under a queued taker')
    f.pool.queued = 0
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 3, 'the run asks for the three permits its cases still need, not the width of eight')
    f.want.demand = 100
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8)
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 8, 'the width is a ceiling')
})

console.log(`lease: ${checks} checks, 0 failed`)
