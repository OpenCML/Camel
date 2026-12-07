// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The runner's parallel slots: a counting semaphore with FIFO order whose capacity can change while it
// runs. A normal test holds one permit; one that says how many cores it keeps busy holds that many, never
// more than the run is allowed (`ceiling`); a test marked `parallel = false` holds every permit there is,
// so nothing else runs while it does and the capacity does not grow under it. A test waiting for another
// test's result (`priority`) goes to the front of the queue: it must follow its reference, not the whole run.
//
// The permits are `--jobs`, and nothing hands them out but this file: the host's token pool that used to
// issue them one case at a time is gone, and how many runs are on the host at once is a file lock taken by
// `camel-remote` (`internal/tools/host-slots.sh`), not a ticket the runner asks for.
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
