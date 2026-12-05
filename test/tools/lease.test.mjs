// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The lease's policy against a pool that is made up here: the run asks for its whole width at once and
// is served all of it or waits in the queue, the width is counted in cores, and the tail of the run gives
// back what its remaining cases can no longer use. What `Slots` does with a case that asks for several
// cores or for the whole run is checked here too. The helper process is not started: its protocol is
// checked by `internal/tools/host-tokens.sh self-test`.

import assert from 'node:assert/strict'
import { Lease, coresPerJob, Slots } from './lease.mjs'

let checks = 0
const check = (name, fn) => {
    return Promise.resolve(fn()).then(() => {
        checks += 1
        console.log(`ok    ${name}`)
    })
}

/**
 * A pool the lease is the only reader of: `others` hold tokens. `hold(width)` is the serve's `hold N` --
 * the whole width now, or a wait that ends when the tokens are free -- and `close` is the helper going
 * away, which is how the kernel gives every token back.
 */
class FakePool {
    constructor(size) {
        this.size = size
        this.mine = 0
        this.others = 0
        this.queued = 0
        this.waiting = null
        this.noFirst = false
        this.holds = 0
    }
    free() {
        return this.size - this.mine - this.others
    }
    hold(width = 1) {
        this.holds += 1
        if (this.noFirst) return Promise.resolve({ got: false, held: 0, nice: 0, waitMs: 30 })
        if (width <= this.free()) {
            this.mine += width
            return Promise.resolve({ got: true, held: this.mine, nice: 10, waitMs: 5 })
        }
        this.queued += 1
        return new Promise((resolve) => {
            this.waiting = { width, resolve }
        })
    }
    /** Tokens held by other runs come back: what is waiting for them is served. */
    release(n) {
        this.others -= n
        this.drain()
    }
    drain() {
        const wait = this.waiting
        if (wait === null || wait.width > this.free()) return
        this.waiting = null
        this.queued = 0
        this.mine += wait.width
        wait.resolve({ got: true, held: this.mine, nice: 10, waitMs: 7 })
    }
    drop(n) {
        this.mine -= n
        return Promise.resolve(this.mine)
    }
    close() {
        this.mine = 0
        this.drain()
    }
}

function fixture({ size = 24, jobs = 8, demand = 100, others = 0, cores = 1 } = {}) {
    const pool = new FakePool(size)
    pool.others = others
    const slots = new Slots(0)
    const clock = { at: 0 }
    const want = { demand }
    const lease = new Lease({
        helper: pool,
        slots,
        jobs,
        cores,
        demand: () => want.demand,
        now: () => clock.at,
    })
    return { pool, slots, clock, want, lease }
}

await check('the run asks for its whole width in one request, and the slots are exactly that width', async () => {
    const f = fixture()
    await f.lease.start()
    assert.equal(f.pool.holds, 1, 'one request for the pool, not a token and then growth')
    assert.equal(f.pool.mine, 8)
    assert.equal(f.slots.capacity, 8)
    assert.equal(f.slots.ceiling, 8)
    f.lease.close()
})

await check('a run of three cases asks for three, not for its width and five back', async () => {
    const f = fixture({ demand: 3 })
    await f.lease.start()
    assert.equal(f.pool.mine, 3)
    assert.equal(f.slots.capacity, 3)
    f.lease.close()
})

await check('a width the pool cannot give is waited for whole, not taken in part', async () => {
    // Four tokens free of twenty-four: a run of eight is not served four and left to grow.
    const f = fixture({ others: 20 })
    const started = f.lease.start()
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(f.pool.mine, 0, 'the run holds nothing while it waits for its width')
    assert.equal(f.pool.queued, 1, 'the run is visible in the queue')
    assert.equal(f.slots.capacity, 0, 'no case starts on a width the pool has not served')
    f.pool.release(16)
    await started
    assert.equal(f.pool.mine, 8, 'the whole width, served at once')
    assert.equal(f.slots.capacity, 8)
    f.lease.close()
})

await check('two runs of twenty cores on a pool of thirty: the second is served when the first returns', async () => {
    const pool = new FakePool(30)
    const first = new Lease({ helper: pool, slots: new Slots(0), jobs: 20, demand: () => 1000 })
    const second = new Lease({ helper: pool, slots: new Slots(0), jobs: 20, demand: () => 1000 })
    await first.start()
    assert.equal(pool.mine, 20)
    const waiting = second.start()
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(pool.mine, 20, 'the second run holds nothing while it waits')
    assert.equal(pool.queued, 1)
    first.close()
    await waiting
    assert.equal(pool.mine, 20, 'the second run has the twenty cores the first returned')
    second.close()
})

await check('a GPU job counts two cores, so four jobs ask for eight', async () => {
    const f = fixture({ jobs: 4, cores: 2 })
    await f.lease.start()
    assert.equal(f.pool.mine, 8)
    assert.equal(f.slots.capacity, 8)
    f.lease.close()
    assert.equal(coresPerJob({}), 1)
    assert.equal(coresPerJob({ CAMEL_TOKEN_CORES_PER_JOB: '2' }), 2)
    assert.equal(coresPerJob({ CAMEL_TOKEN_CORES_PER_JOB: 'nonsense' }), 1)
})

await check('the tail of the run gives back the cores its cases left cannot use, at once', async () => {
    const f = fixture()
    await f.lease.start()
    assert.equal(f.pool.mine, 8)
    f.want.demand = 3
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 3)
    assert.equal(f.slots.capacity, 3)
    assert.equal(f.lease.stats.tailTokens, 5)
    f.lease.close()
})

await check('no growth back into a width the run gave back: the pool decides, not a second reading', async () => {
    const f = fixture()
    await f.lease.start()
    f.want.demand = 2
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 2)
    f.want.demand = 100
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 2, 'the width is what the pool served; the tail does not grow back')
    assert.equal(f.pool.holds, 1, 'still the one request it started with')
    f.lease.close()
})

await check('a case that asks for four cores starts when four slots are free', async () => {
    const f = fixture({ jobs: 8, demand: 20 })
    await f.lease.start()
    const taken = await f.slots.acquire(4)
    assert.equal(taken, 4)
    assert.equal(f.slots.free, 4)
    const rest = f.slots.acquire(4)
    assert.equal(await rest, 4)
    f.lease.close()
})

await check('a request for more than the served width is satisfied with the width', async () => {
    const f = fixture({ jobs: 4, demand: 100 })
    await f.lease.start()
    const taken = await f.slots.acquire(8)
    assert.equal(taken, 4)
    f.lease.close()
})

await check('a serial case holds every permit there is, and the capacity does not change under it', async () => {
    const f = fixture({ jobs: 4, demand: 20 })
    await f.lease.start()
    const taken = await f.slots.acquire(8, false, true)
    assert.equal(taken, 4)
    f.want.demand = 2
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 4, 'a serial case is not shrunk under')
    f.slots.release(taken, true)
    f.clock.at += 1000
    await f.lease.step()
    assert.equal(f.pool.mine, 2)
    f.lease.close()
})

await check('a run the pool never serves has no capacity limit and says so', async () => {
    const f = fixture()
    f.pool.noFirst = true
    await f.lease.start()
    assert.equal(f.lease.failed, true)
    const taken = await f.slots.acquire(1)
    assert.equal(taken, 1)
    f.lease.close()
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

console.log(`lease: ${checks} checks, 0 failed`)