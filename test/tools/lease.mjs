// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// How a test run holds the host's tokens: one lease for the whole run, sized to the parallelism the run
// can use, instead of one token asked for and given back per case.
//
// A run takes one token (it must wait for it), then as many more as it can without waiting, up to a
// target: the run's `--jobs`, the permits its remaining cases still need, and its fair share of the pool
// (the pool's size over the processes that hold tokens or wait for them, at least one). The runner's
// parallel slots are the tokens in hand: `Slots` has exactly that many permits, and a case starts when
// it holds the permits it asks for (`cores = N` asks for N). Every second the lease reads the pool and
// moves toward the target in both directions: it grows when tokens are free and nobody is queued, it
// gives back what exceeds the share when somebody has been queued for a while, and it gives back what
// the tail of the run no longer needs. The tokens are locked by the helper process
// (`internal/tools/host-tokens.sh serve`), so the kernel returns them when the runner dies; nothing here
// cleans up after a crash.
//
// The numbers are in `LEASE_TUNING`, each with the reason it has the value it has.

import { spawn } from 'node:child_process'

export const LEASE_TUNING = {
    // How often the pool is read. A second is short enough that a token another run lets go of is
    // taken within the second (a run must not sit on one or two tokens for long), and long enough that
    // a state read -- a few forks in the helper -- is a small part of a busy host's work.
    tickMs: 1000,
    // How long somebody must have been queued, in a row, before the lease gives back what exceeds its
    // share. A taker that arrives and is served within two seconds was not waiting for us: shrinking for
    // it would give tokens back that nobody takes, and a burst of short queues would shake the lease.
    queuedBeforeShrinkMs: 2000,
    // The least time between two shrinks for the share. A share that moves (another run joins, another
    // leaves) is followed, but a lease that gave back at one reading and is already giving back again at
    // the next is chasing a number that has not settled; growing has no such gap, because a free token
    // nobody wants is not worth waiting for.
    shrinkGapMs: 4000,
}

/**
 * A counting semaphore with FIFO order whose capacity can change while it runs. A normal test holds
 * one permit; one that says how many cores it keeps busy holds that many, never more than the run is
 * allowed (`ceiling`); a test marked `parallel = false` holds every permit there is, so nothing else
 * runs while it does and the capacity does not grow under it. A test waiting for another test's
 * result (`priority`) goes to the front of the queue: it must follow its reference, not the whole run.
 * A capacity that shrinks below what is in use leaves `free` negative: nothing new starts until enough
 * permits have come back.
 */
export class Slots {
    constructor(capacity) {
        this.capacity = capacity
        this.free = capacity
        // The most permits a request may ask for: the fair share of the lease, or the capacity when
        // there is no lease. A request for more is satisfied with this many.
        this.ceiling = capacity
        this.exclusive = false
        this.queue = []
        this.onRelease = null
    }

    /** What a request for `count` permits (`all`: every one there is) needs right now. */
    need(count, all) {
        if (all) return Math.max(1, this.capacity)
        // A request for several cores waits for that many permits, whatever the capacity is now: the lease
        // grows toward the ceiling while it waits.
        return Math.min(count, Math.max(1, this.ceiling))
    }

    inUse() {
        return this.capacity - this.free
    }

    /** Resolves with the number of permits taken: pass it back to `release`. */
    acquire(count, priority = false, all = false) {
        if (this.queue.length === 0 && !this.exclusive) {
            const need = this.need(count, all)
            if (need <= this.free && (!all || this.free === this.capacity)) {
                this.take(need, all)
                return Promise.resolve(need)
            }
        }
        return new Promise((resolve) => {
            const item = { count, all, resolve }
            if (priority) this.queue.unshift(item)
            else this.queue.push(item)
        })
    }

    take(need, all) {
        this.free -= need
        if (all) this.exclusive = true
    }

    release(taken, all = false) {
        this.free += taken
        if (all) this.exclusive = false
        this.pump()
        if (this.onRelease) this.onRelease()
    }

    setCapacity(capacity) {
        this.free += capacity - this.capacity
        this.capacity = capacity
        this.pump()
    }

    pump() {
        while (this.queue.length > 0 && !this.exclusive) {
            const head = this.queue[0]
            const need = this.need(head.count, head.all)
            if (need > this.free || (head.all && this.free !== this.capacity)) break
            this.queue.shift()
            this.take(need, head.all)
            head.resolve(need)
        }
    }
}

/**
 * The runner's end of `host-tokens.sh serve`: one process for the whole run, asked one question at a
 * time over its standard input and answering on its standard output (the protocol is in that script's
 * header). A runner that dies ends the pipe, which ends the script and returns the tokens.
 *
 * Two things this process is not: it is not the host's serve, and it is not the pool's lock holder. The
 * one-serve lock belongs to the daemon `install` starts; a per-run lease asks for its own tokens and
 * holds them on its own descriptors, so it runs with the singleton turned off
 * (`CAMEL_TOKENS_SERVE_SINGLE=0`). Without that the second run of an evening to lease exited at the lock,
 * and its lease reported `no token within the wait` after `tokenWaitSeconds=0.0` -- it never asked --
 * while the pool showed free tokens (D-1204-58).
 */
export class Helper {
    constructor(script, env = process.env) {
        this.pending = []
        this.buffer = ''
        this.gone = false
        this.chain = Promise.resolve()
        this.ready = null
        this.child = spawn('bash', [script, 'serve'], {
            stdio: ['pipe', 'pipe', 'inherit'],
            env: { ...env, CAMEL_TOKEN_QUIET: '1', CAMEL_TOKENS_SERVE_SINGLE: '0' },
        })
        this.child.stdin.on('error', () => {})
        this.child.stdout.setEncoding('utf8')
        this.child.stdout.on('data', (chunk) => this.onData(chunk))
        this.child.on('close', () => this.onGone())
        this.started = new Promise((resolve) => {
            this.ready = resolve
        })
        this.child.unref()
    }

    onData(chunk) {
        this.buffer += chunk
        let at
        while ((at = this.buffer.indexOf('\n')) >= 0) {
            const line = this.buffer.slice(0, at).trim()
            this.buffer = this.buffer.slice(at + 1)
            if (line === 'ready') this.ready()
            else this.pending.shift()?.(line.split(' '))
        }
    }

    onGone() {
        this.gone = true
        this.ready()
        for (const settle of this.pending) settle(['gone'])
        this.pending = []
    }

    /** One request, one answer, in order. */
    request(line) {
        const run = async () => {
            await this.started
            if (this.gone) return ['gone']
            return new Promise((resolve) => {
                this.pending.push(resolve)
                this.child.stdin.write(`${line}\n`)
            })
        }
        const answer = this.chain.then(run, run)
        this.chain = answer.catch(() => {})
        return answer
    }

    async hold() {
        const a = await this.request('hold')
        if (a[0] === 'held') return { got: true, held: Number(a[1]), nice: Number(a[2]) || 0, waitMs: Number(a[3]) || 0 }
        if (a[0] === 'covered') return { got: true, covered: true, held: 0, nice: 0, waitMs: 0 }
        return { got: false, held: 0, nice: 0, waitMs: Number(a[1]) || 0 }
    }

    async grow(n) {
        const a = await this.request(`grow ${n}`)
        return a[0] === 'held' ? Number(a[1]) : null
    }

    async drop(n) {
        const a = await this.request(`drop ${n}`)
        return a[0] === 'held' ? Number(a[1]) : null
    }

    async state() {
        const a = await this.request('state')
        if (a[0] !== 'state') return null
        const [held, free, queued, holders, pool] = a.slice(1).map(Number)
        return { held, free, queued, holders, pool }
    }

    close() {
        if (this.gone) return
        this.child.stdin.end('quit\n')
    }
}

/**
 * The run's lease on the pool: what it holds, what it wants, and the moves between the two.
 *
 * `demand()` answers the permits the cases that have not finished still need; `jobs` is the run's
 * width. The `Slots` it is given are the slots of the run, and their capacity follows the tokens held.
 */
export class Lease {
    constructor({ helper, slots, jobs, demand, now = () => performance.now(), tuning = LEASE_TUNING }) {
        this.helper = helper
        this.slots = slots
        this.jobs = jobs
        this.demand = demand
        this.now = now
        this.tuning = tuning
        this.held = 0
        this.limit = Infinity
        this.nice = 0
        this.failed = false
        this.covered = false
        this.firstWaitMs = 0
        this.queuedSince = null
        this.lastShrinkAt = -Infinity
        this.busy = false
        this.reasonTail = false
        this.firstAt = undefined
        this.timer = null
        this.helperMs = 0
        this.calls = 0
        this.stats = { ticks: 0, grows: 0, grown: 0, shrinks: 0, shrunk: 0, tail: 0, tailTokens: 0, heldMax: 0, heldMs: 0, since: null, queuedTicks: 0 }
    }

    /** One request to the helper, and what it cost: the run's whole price for the tokens. */
    async ask(name, ...args) {
        const began = this.now()
        try {
            return await this.helper[name](...args)
        } finally {
            this.calls += 1
            this.helperMs += this.now() - began
        }
    }

    /** Takes the first token (waiting for it) and as many more as the target allows. */
    async start() {
        const answer = await this.ask('hold')
        this.firstWaitMs = answer.waitMs
        if (!answer.got) {
            this.failed = true
            this.slots.setCapacity(Number.MAX_SAFE_INTEGER)
            return
        }
        if (answer.covered) {
            // Inside a case's own token: the outer run holds what this one needs, and this one runs at
            // its own width.
            this.covered = true
            this.slots.setCapacity(this.jobs)
            this.slots.ceiling = this.jobs
            return
        }
        this.nice = answer.nice
        this.account(answer.held)
        await this.tick()
        this.timer = setInterval(() => {
            this.tick().catch(() => {})
        }, this.tuning.tickMs)
        this.timer.unref()
    }

    account(held) {
        const at = this.now()
        this.firstAt ??= at
        if (this.stats.since !== null) this.stats.heldMs += this.held * (at - this.stats.since)
        this.stats.since = at
        this.held = held
        if (held > this.stats.heldMax) this.stats.heldMax = held
    }

    /** The share of the pool this run is owed, from one reading. */
    static share(state) {
        return Math.max(1, Math.floor(state.pool / Math.max(1, state.holders + state.queued)))
    }

    async tick() {
        if (this.busy || this.failed || this.covered) return
        this.busy = true
        try {
            await this.step()
        } finally {
            this.busy = false
        }
    }

    async step() {
        const state = await this.ask('state')
        if (state === null) return
        this.stats.ticks += 1
        const at = this.now()
        this.account(state.held)
        const share = Lease.share(state)
        // A request for more than the share is satisfied with the share: two runs that each want the
        // whole pool for a serial case would otherwise hold half of it each and wait for ever.
        this.slots.ceiling = Math.min(this.jobs, share)
        const demand = Math.max(1, this.demand())
        const target = Math.max(1, Math.min(this.jobs, demand, share))
        if (state.queued > 0) {
            if (this.queuedSince === null) this.queuedSince = at
            this.stats.queuedTicks += 1
        } else {
            this.queuedSince = null
        }
        if (this.held < target) {
            // Grow: tokens are free and nobody is waiting for them. Not while a serial case holds every
            // permit: the capacity must not change under it.
            if (state.queued === 0 && state.free > 0 && !this.slots.exclusive) {
                const held = await this.ask('grow', target - this.held)
                if (held !== null && held > this.held) {
                    this.stats.grows += 1
                    this.stats.grown += held - this.held
                    this.account(held)
                }
            }
            if (this.held >= target) this.limit = Infinity
        } else if (this.held > target) {
            // Shrink. The tail of the run (fewer permits still needed than held) goes back at once; what
            // exceeds the share goes back only when somebody has been queued for a while, and not again
            // before the gap.
            const tail = demand < Math.min(this.held, share)
            const queuedLong = this.queuedSince !== null && at - this.queuedSince >= this.tuning.queuedBeforeShrinkMs
            const gapOver = at - this.lastShrinkAt >= this.tuning.shrinkGapMs
            if (tail || (queuedLong && gapOver)) {
                this.limit = target
                if (!tail) this.lastShrinkAt = at
                this.reasonTail = tail
            }
        }
        await this.settle()
    }

    /** A permit came back: if the lease owes tokens, give back the ones that are idle now. */
    kick() {
        if (this.busy || this.failed || this.covered || !(this.held > this.limit)) return
        this.busy = true
        this.settle().catch(() => {}).finally(() => {
            this.busy = false
        })
    }

    /** Sets the capacity to what is held and wanted, and gives back the tokens nothing runs on. */
    async settle() {
        // A serial case holds every permit: the capacity does not change under it.
        if (this.slots.exclusive) return
        const capacity = Math.min(this.held, this.limit)
        this.slots.setCapacity(capacity)
        const excess = this.held - Math.max(capacity, this.slots.inUse())
        if (excess > 0) {
            const held = await this.ask('drop', excess)
            if (held !== null) {
                if (this.reasonTail) {
                    this.stats.tail += 1
                    this.stats.tailTokens += excess
                } else {
                    this.stats.shrinks += 1
                    this.stats.shrunk += excess
                }
                this.account(held)
            }
        }
        if (this.held <= capacity) this.reasonTail = false
    }

    summary() {
        const at = this.now()
        const heldMs = this.stats.heldMs + (this.stats.since !== null ? this.held * (at - this.stats.since) : 0)
        const spanMs = this.firstAt !== undefined ? at - this.firstAt : 0
        return {
            ...this.stats,
            heldMs,
            spanMs,
            avgHeld: spanMs > 0 ? heldMs / spanMs : this.held,
            firstWaitMs: this.firstWaitMs,
            helperMs: this.helperMs,
            calls: this.calls,
        }
    }

    close() {
        if (this.timer) clearInterval(this.timer)
        this.helper.close()
    }
}
