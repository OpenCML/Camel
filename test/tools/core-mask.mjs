// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The cores a test process is pinned to. A test that declares `cores = N` keeps N cores busy, and its
// process starts with an affinity mask of N cores taken from the cores this runner may use, so the
// scheduler inside it sees N hardware threads (`Context::hardwareThreadCount()` reads the mask). The
// cores are held for as long as the process lives and handed back when it ends; a test that declares
// nothing is not pinned and keeps the mask the runner has.

import fs from 'fs'

/** `0-3,6` -> `[0, 1, 2, 3, 6]`; null for text that is not a CPU list. */
export function parseCpuList(text) {
    const cores = []
    for (const part of String(text).trim().split(',')) {
        const range = part.trim().match(/^(\d+)(?:-(\d+))?$/)
        if (!range) return null
        const from = Number(range[1])
        const to = range[2] === undefined ? from : Number(range[2])
        if (to < from) return null
        for (let core = from; core <= to; core++) cores.push(core)
    }
    return cores
}

/** `[0, 1, 2, 3, 6]` -> `0,1,2,3,6`: the form `taskset -c` reads. */
export function formatCpuList(cores) {
    return cores.join(',')
}

/** The cores this process may run on, from `Cpus_allowed_list`; null where the host has no such record. */
export function readAllowedCores(statusPath = '/proc/self/status') {
    let text
    try {
        text = fs.readFileSync(statusPath, 'utf8')
    } catch {
        return null
    }
    const line = text.match(/^Cpus_allowed_list:\s*(\S+)/m)
    return line ? parseCpuList(line[1]) : null
}

/**
 * The command that starts `command` pinned to `cores`: `taskset -c <list> <command> <args...>`.
 * The cores are an ordinary argument list, so the pinned process keeps every descriptor and
 * environment variable the unpinned one would have had.
 */
export function pinnedLaunch(command, args, cores, tasksetPath = 'taskset') {
    return { command: tasksetPath, args: ['-c', formatCpuList(cores), command, ...args] }
}

/** A set of cores handed out to the processes that declare how many they keep busy. */
export class CorePool {
    constructor(cores) {
        this.cores = [...cores]
        this.free = [...cores]
        this.waiting = []
    }

    /**
     * Resolves with `count` cores (every core there is, when the pool has fewer than `count`); waits
     * while other processes hold them.
     */
    acquire(count) {
        const need = Math.max(1, Math.min(count, this.cores.length))
        if (this.waiting.length === 0 && this.free.length >= need) return Promise.resolve(this.free.splice(0, need))
        return new Promise((resolve) => this.waiting.push({ need, resolve }))
    }

    release(cores) {
        this.free.push(...cores)
        this.free.sort((a, b) => a - b)
        while (this.waiting.length > 0 && this.free.length >= this.waiting[0].need) {
            const head = this.waiting.shift()
            head.resolve(this.free.splice(0, head.need))
        }
    }
}

/** The cores the kernel has online (`/sys/devices/system/cpu/online`); null where the host has no such record. */
export function readOnlineCores(onlinePath = '/sys/devices/system/cpu/online') {
    try {
        return parseCpuList(fs.readFileSync(onlinePath, 'utf8'))
    } catch {
        return null
    }
}

/**
 * The cores a pinned case may be given: every online core the host lets a process of this run be
 * pinned to, which can be more than the runner's own mask (a run started at `-Jobs 1` has a one-core
 * mask, and an entry that declares eight cores needs eight). `effectiveMaskOf(cores)` starts a
 * process pinned to `cores` and answers the mask it really had, or null when the host refused; the
 * runner's own cores are the answer when it refused.
 */
export function pinnableCores(allowed, online, effectiveMaskOf) {
    const wanted = [...new Set([...(allowed || []), ...(online || [])])].sort((a, b) => a - b)
    if (wanted.length <= (allowed || []).length) return allowed
    return effectiveMaskOf(wanted) || allowed
}

/**
 * The sentence that says a case ran narrower than it declared, or null when it did not (or declared
 * nothing, or the mask is unknown). A case with a sentence is not passed: its reading is not taken.
 */
export function narrowMaskReason(declared, mask) {
    if (!Number.isInteger(declared) || declared < 1) return null
    if (!Number.isInteger(mask) || mask >= declared) return null
    return `mask has ${mask} core(s), fewer than the ${declared} declared`
}
