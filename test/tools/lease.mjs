// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// How a test run holds the host's tokens: one lease for the whole run. The run asks the pool for its
// width -- `--jobs` in cores -- in one request (`hold N`) and waits its turn in the pool's queue; at its
// turn the pool issues the width, or as much of it as there is room for when that is less
// (internal/tools/token-pool/SPEC.cn.md, section 6). A run served part of its width grows toward the rest
// once a second, and the pool grants growth only while nobody is waiting: a run never widens past
// another run that is queued.
//
// GPU work counts two cores per job (`coresPerJob`, `CAMEL_TOKEN_CORES_PER_JOB`): a job there is a host
// thread plus the device it drives, so one token per job would over-subscribe the machine the pool is
// counting. The width is cut to the pool by the pool, with a line that says so.
//
// The runner's parallel slots are the tokens in hand: `Slots` has exactly that many permits, and a case
// starts when it holds the permits it asks for (`cores = N` asks for N). Once a second the lease looks at
// the cases left: the tail of the run gives back what they can no longer use, at once, and a width given
// back is never grown back into. The tokens are held by the helper process
// (`internal/tools/host-tokens.sh lease`), so the pool takes them back when it ends or the runner dies;
// nothing here cleans up after a crash.
//
// The numbers are in `LEASE_TUNING`, each with the reason it has the value it has.

import { spawn } from '../../scripts/lib/child-process.mjs'

export const LEASE_TUNING = {
    // How often the tail of the run is met. A second is short enough that a token the remaining cases
    // cannot use goes back while another run is waiting for it, and long enough that reading what the
    // remaining cases need is a small part of a busy host's work.
    tickMs: 1000,
}

/** The cores one job of this run counts as: one, or two for work that drives a device. */
export function coresPerJob(env = process.env) {
    const named = env.CAMEL_TOKEN_CORES_PER_JOB
    const n = Number(named)
    return Number.isInteger(n) && n >= 1 ? n : 1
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
        // The most permits held at once, over this semaphore's life.
        this.peak = 0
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
        // The widest this semaphore was ever used at once. A run reports it beside the lease width,
        // because the two are the two numbers the rule "a run holds at most its own width" is read
        // from: the width it was granted, and the most it ever had in hand.
        if (this.inUse() > this.peak) this.peak = this.inUse()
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
 * The runner's end of `host-tokens.sh lease`: one process for the whole run, asked one question at a
 * time over its standard input and answering on its standard output (the protocol is in
 * internal/tools/token-pool/SPEC.cn.md, section 8). A runner that dies ends the pipe, which ends the
 * lease and returns the tokens; the lease is the holder, and the runner that started it is its owner, so
 * everything the runner starts is covered by it.
 */
export class Helper {
    constructor(script, env = process.env) {
        this.pending = []
        this.buffer = ''
        this.gone = false
        // How the child went, when it went: an answer that says `gone` is not an answer about the pool,
        // and a run that prints "no token within the wait" for it claims a wait that never happened.
        this.exitCode = null
        this.exitSignal = null
        this.chain = Promise.resolve()
        this.ready = null
        this.child = spawn('bash', [script, 'lease'], {
            stdio: ['pipe', 'pipe', 'inherit'],
            env: { ...env, CAMEL_TOKEN_QUIET: '1' },
        })
        this.child.stdin.on('error', () => {})
        this.child.stdout.setEncoding('utf8')
        this.child.stdout.on('data', (chunk) => this.onData(chunk))
        this.child.on('close', (code, signal) => this.onGone(code, signal))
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

    onGone(code = null, signal = null) {
        this.gone = true
        this.exitCode = code
        this.exitSignal = signal
        // A lease that exits 0 is still a lease that left: its `trap 'exit 0' TERM` makes "I was stopped"
        // look like "I finished", so the one thing the record can say that a reader can act on is whether
        // a request was waiting when it went.
        this.closedWhileWaiting = this.pending.length > 0
        this.ready()
        for (const settle of this.pending) settle(['gone'])
        this.pending = []
    }

    /**
     * Why the helper is not there, in the words a reader can check: the exit code the helper chose (the
     * taker's refusals are 3, 4 and 6), or the signal that stopped it. Nothing here says anything about
     * the pool -- a helper that exited before it answered never asked for a token, so a run that reports
     * this must not report a wait either.
     */
    goneReason() {
        if (!this.gone) return ''
        const how = this.exitSignal
            ? `killed by signal ${this.exitSignal}`
            : this.exitCode === null || this.exitCode === undefined
            ? 'its pipe closed'
            : `exit code ${this.exitCode}`
        return this.closedWhileWaiting ? `${how} while a request was waiting` : how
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

    async hold(width = 1) {
        const a = await this.request(`hold ${width}`)
        if (a[0] === 'held') return { got: true, held: Number(a[1]), nice: Number(a[2]) || 0, waitMs: Number(a[3]) || 0 }
        if (a[0] === 'covered') return { got: true, covered: true, held: 0, nice: 0, waitMs: 0 }
        // `gone` is the helper leaving, not the pool answering: the request was never put to the pool, so
        // the caller must not turn this into a wait of zero seconds (see `goneReason`).
        if (a[0] === 'gone') return { got: false, gone: true, why: this.goneReason(), held: 0, nice: 0, waitMs: 0 }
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
 * The run's lease on the pool: the width it asked for, the tokens it was served, and the tail it gives
 * back. `demand()` answers the permits the cases that have not finished still need; `jobs` is the run's
 * width, `cores` how many cores one job counts as. The `Slots` it is given are the slots of the run, and
 * their capacity is the tokens held.
 */
export class Lease {
    constructor({ helper, slots, jobs, demand, cores = 1, now = () => performance.now(), tuning = LEASE_TUNING }) {
        this.helper = helper
        this.slots = slots
        this.jobs = jobs
        this.coresPerJob = cores
        this.demand = demand
        // The widest this lease may grow to: the width it asked for, lowered by every width it gave back.
        this.width = 0
        this.now = now
        this.tuning = tuning
        this.held = 0
        this.nice = 0
        this.failed = false
        // `wait` is the pool answering none after the wait; `gone` is the helper leaving before it was
        // asked. The two are different readings and the run prints them differently (see `start`).
        this.failure = null
        this.failureWhy = ''
        this.covered = false
        this.firstWaitMs = 0
        this.busy = false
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

    /**
     * Asks the pool for the run's width and waits its turn. The width is `jobs` jobs in cores
     * (`coresPerJob` each), cut at the permits the cases still need: a run of three cases asks for
     * three, not for eight and then give five back. The pool issues the width, or what there is room for
     * at the run's turn; `step` grows toward the rest.
     */
    async start() {
        const cores = Math.max(1, Math.min(this.jobs, this.demand()) * this.coresPerJob)
        this.width = cores
        const answer = await this.ask('hold', cores)
        this.firstWaitMs = answer.waitMs
        if (!answer.got) {
            this.failed = true
            // The helper leaving is not the pool saying no: no token was asked for, so there is no wait to
            // report either. Keeping the two apart is what stops a dead helper being read as a zero-second
            // wait on a pool that had free tokens.
            this.failure = answer.gone ? 'gone' : 'wait'
            this.failureWhy = answer.why || ''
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
        this.slots.ceiling = answer.held
        this.slots.setCapacity(answer.held)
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

    async tick() {
        if (this.busy || this.failed || this.covered) return
        this.busy = true
        try {
            await this.step()
        } finally {
            this.busy = false
        }
    }

    /**
     * The tail of the run, and a width not yet served. The permits the cases left can no longer use go
     * back at once, so a run in its last few cases does not hold a width the machine could use, and a
     * width given back is not grown back into. A run that was served less than it asked for asks to
     * grow toward its width; the pool grants growth only while nobody waits, so the pool's queue, not
     * this reading, decides who has tokens.
     */
    async step() {
        this.stats.ticks += 1
        const demand = Math.max(1, this.demand())
        const capacity = Math.min(this.held, demand)
        this.slots.setCapacity(capacity)
        const excess = this.held - Math.max(capacity, this.slots.inUse())
        if (excess > 0) {
            const held = await this.ask('drop', excess)
            if (held !== null) {
                this.stats.tail += 1
                this.stats.tailTokens += excess
                this.account(held)
                this.width = Math.min(this.width, held)
            }
            return
        }
        const target = Math.min(this.width, demand)
        if (target > this.held) {
            const held = await this.ask('grow', target - this.held)
            if (held !== null && held > this.held) {
                this.stats.grows += 1
                this.stats.grown += held - this.held
                this.account(held)
                this.slots.ceiling = held
                this.slots.setCapacity(Math.min(held, demand))
            }
        }
    }

    /** A permit came back: if the run is in its tail, give back the tokens nothing can use now. */
    kick() {
        if (this.busy || this.failed || this.covered) return
        if (!(this.held > Math.max(1, this.demand()))) return
        this.busy = true
        this.step().catch(() => {}).finally(() => {
            this.busy = false
        })
    }

    /** Sets the capacity to what is held and wanted, and gives back the tokens nothing runs on. */
    async settle() {
        await this.step()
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
            failure: this.failure,
            failureWhy: this.failureWhy,
            helperMs: this.helperMs,
            calls: this.calls,
        }
    }

    close() {
        if (this.timer) clearInterval(this.timer)
        this.helper.close()
    }
}
