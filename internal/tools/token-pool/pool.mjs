#!/usr/bin/env node
// Copyright (c) 2026 The Camel Authors. All rights reserved.
// Use of this source code is governed by the Apache License 2.0.
//
// The build host's token pool: one token is one core, held by one process. SPEC.cn.md beside this file
// states what the pool guarantees; this file is the one implementation of it, and
// `internal/tools/host-tokens.sh` is the command every caller runs.
//
// There is no daemon. Every invocation reads the newest committed state and advances it with the same
// function -- take back what dead processes held, serve the queue in order, apply its own change, serve
// the queue again -- and commits the result as the next numbered file. A commit is a hard link of a
// complete file onto the next number: it happens whole or it loses to another commit of the same number,
// and the loser reads again. Nothing is locked, so nothing can be left locked.

import crypto from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import readline from 'node:readline'
import { fileURLToPath, pathToFileURL } from 'node:url'

export const FORMAT = 1
export const RANK = Object.freeze({ funnel: 0, build: 1, test: 2, batch: 3 })
export const CLASSES = Object.freeze(Object.keys(RANK))
const RANK_NAMES = ['funnel', 'build', 'test', 'batch']
// The kernel's one-minute load is an exponential average with a time constant of sixty seconds; the
// pool averages its own holding the same way, so the two can be subtracted.
const LOAD_TAU_MS = 60_000
// Committed states kept on disk: the newest is the state, the rest are what a slow reader may still be
// reading and what a post-mortem looks at.
const KEEP_STATES = 16
// How often a waiter that is not being served says so.
const NOTE_EVERY_MS = 30_000

/** A request the pool cannot act on: the command was asked something wrong. Exit 2. */
export class UsageError extends Error {}

// --- configuration -------------------------------------------------------------------------------

export function hostCores() {
    const n = typeof os.availableParallelism === 'function' ? os.availableParallelism() : os.cpus().length
    return Number.isInteger(n) && n > 0 ? n : 32
}

/** The pool's numbers, from the environment. Every number is checked; a malformed one is refused. */
export function readConfig(env = process.env, facts = {}) {
    const cores = facts.cores ?? hostCores()
    const whole = (name, fallback, min) => {
        const raw = env[name]
        if (raw === undefined || raw === '') return fallback
        const text = String(raw).trim()
        if (!/^\d+$/.test(text)) throw new UsageError(`${name} is not a whole number: '${raw}'`)
        const n = Number(text)
        if (n < min) throw new UsageError(`${name} is ${n}; it has to be at least ${min}`)
        return n
    }
    const size = whole('CAMEL_TOKENS', Math.max(1, cores - 2), 1)
    const third = Math.max(1, Math.floor(size / 3))
    const cls = env.CAMEL_TOKEN_CLASS || 'test'
    if (!Object.hasOwn(RANK, cls)) throw new UsageError(`CAMEL_TOKEN_CLASS is '${cls}', not one of ${CLASSES.join(', ')}`)
    const wholeWidth = env.CAMEL_TOKEN_WHOLE ?? ''
    if (!['', '0', '1'].includes(wholeWidth)) throw new UsageError(`CAMEL_TOKEN_WHOLE is '${wholeWidth}', not 1 (whole width or wait) or 0`)
    return {
        size,
        // The funnel reserve, the funnel share and the build limit are named in tokens of a pool at its
        // full capacity; `limitsOf` scales them to the capacity of the moment.
        reserve: Math.min(size - 1, whole('CAMEL_TOKEN_FUNNEL_RESERVE', third, 0)),
        share: whole('CAMEL_TOKEN_FUNNEL_SHARE', Math.max(1, Math.floor(size / 2)), 0),
        buildMax: Math.min(size, whole('CAMEL_TOKEN_BUILD_MAX', third, 1)),
        floor: whole('CAMEL_TOKEN_CAPACITY_FLOOR', 8, 1),
        waitS: whole('CAMEL_TOKEN_WAIT_S', 300, 0),
        ageS: whole('CAMEL_TOKEN_AGE_S', 300, 1),
        pollMs: whole('CAMEL_TOKEN_POLL_MS', 1000, 10),
        staleS: whole('CAMEL_TOKEN_QUEUE_STALE_S', 30, 1),
        silenceS: whole('CAMEL_LEASE_SILENCE_S', 60, 1),
        // How long a live process may hold tokens before `show` names it: a run of cases is done in
        // hours, a funnel run that builds and reads a whole layer in a few more.
        holdAlarmS: whole('CAMEL_TOKEN_HOLD_ALARM_S', 3 * 3600, 1),
        holdAlarmFunnelS: whole('CAMEL_TOKEN_HOLD_ALARM_FUNNEL_S', 6 * 3600, 1),
        whole: wholeWidth === '1',
        cls,
        dir: env.CAMEL_TOKEN_DIR || '/tmp/camel-tokens',
        lane: env.CAMEL_LANE || path.basename(process.cwd()),
        who: env.CAMEL_TOKEN_WHO || '',
        quiet: env.CAMEL_TOKEN_QUIET === '1',
        noteFile: env.CAMEL_TOKEN_NOTE_FILE || '',
        report: env.CAMEL_TOKEN_REPORT || '',
        hostHome: env.CAMEL_HOST_HOME || path.join(env.HOME || os.homedir(), '.cache', 'camel-host'),
    }
}

// --- the policy: pure functions of a state and a reading of the machine ---------------------------

export function emptyState() {
    return { format: FORMAT, nextId: 1, holders: [], queue: [], ema: { value: 0, held: 0, at: 0 }, peak: 0, committedAt: 0 }
}

function normalize(state) {
    const base = emptyState()
    return {
        ...base,
        ...state,
        holders: Array.isArray(state.holders) ? state.holders : [],
        queue: Array.isArray(state.queue) ? state.queue : [],
        ema: state.ema && typeof state.ema === 'object' ? { ...base.ema, ...state.ema } : base.ema,
    }
}

const clone = (value) => JSON.parse(JSON.stringify(value))
export const same = (a, b) => a.pid === b.pid && a.start === b.start
const isFunnel = (x) => x.class === 'funnel'
export const heldOf = (state, keep = () => true) => state.holders.reduce((n, h) => (keep(h) ? n + h.tokens : n), 0)

/** The pool's own share of the one-minute load at `now`: what it held, averaged as the kernel averages. */
export function poolLoadAt(ema, now) {
    if (!ema || !(ema.at > 0)) return 0
    const dt = Math.max(0, now - ema.at)
    return ema.held + (ema.value - ema.held) * Math.exp(-dt / LOAD_TAU_MS)
}

/**
 * The capacity new tokens may be issued into: the pool's size less the work outside the pool, never
 * below the floor and never above the size. Outside work is the one-minute load less the pool's own
 * average holding, rounded to the nearest whole core.
 */
export function capacityOf(cfg, { load1, poolLoad }) {
    const outside = Math.max(0, Math.round(load1 - poolLoad))
    const low = Math.min(cfg.floor, cfg.size)
    const capacity = Math.min(cfg.size, Math.max(low, cfg.size - outside))
    return { capacity, outside, atFloor: capacity < cfg.size && cfg.size - outside <= low }
}

/** The class limits at a capacity: the named numbers scaled by capacity / size. */
export function limitsOf(cfg, capacity) {
    const scale = (n) => Math.floor((n * capacity) / cfg.size)
    const reserve = Math.max(0, Math.min(capacity - 1, scale(cfg.reserve)))
    return {
        capacity,
        reserve,
        nonFunnel: capacity - reserve,
        share: cfg.share === 0 ? 0 : Math.max(1, scale(cfg.share)),
        buildMax: Math.max(1, scale(cfg.buildMax)),
    }
}

/** The rank a ticket is ordered by now: funnel while funnel holders are below the share, else aged. */
export function effectiveRank(ticket, { now, ageMs, funnelHeld, share }) {
    const rank = Object.hasOwn(RANK, ticket.class) ? RANK[ticket.class] : RANK.test
    if (rank === RANK.funnel) return funnelHeld < share ? RANK.funnel : RANK.build
    const steps = Math.floor(Math.max(0, now - ticket.since) / ageMs)
    return Math.max(RANK.build, rank - steps)
}

/** The queue in the order it is served: effective rank, then arrival. */
export function orderOf(state, ctx) {
    const funnelHeld = heldOf(state, isFunnel)
    const keyed = state.queue.map((t) => ({ t, rank: effectiveRank(t, { now: ctx.now, ageMs: ctx.ageMs, funnelHeld, share: ctx.lim.share }) }))
    keyed.sort((a, b) => a.rank - b.rank || a.t.n - b.t.n)
    return keyed
}

/** What a ticket of `cls` could be issued now, and which limit says so. */
export function roomOf(cls, state, ctx) {
    const total = ctx.lim.capacity - heldOf(state) - (ctx.legacy || 0)
    if (cls === 'funnel') return { room: total, by: 'capacity' }
    const others = ctx.lim.nonFunnel - heldOf(state, (h) => !isFunnel(h))
    return others < total ? { room: others, by: 'reserve' } : { room: total, by: 'capacity' }
}

export const wantOf = (ticket, lim) => (ticket.class === 'build' ? Math.min(ticket.want, lim.buildMax) : ticket.want)

/** The most a ticket of `cls` could ever be issued at this capacity: all of it for funnel, else less the reserve. */
export const ceilingOf = (cls, lim) => (cls === 'funnel' ? lim.capacity : lim.nonFunnel)

/** A whole-width ticket the capacity of the moment cannot carry: it stands aside rather than hold the queue. */
export const standsAside = (ticket, lim) => Boolean(ticket.whole) && wantOf(ticket, lim) > ceilingOf(ticket.class, lim)

function grantTicket(state, ticket, k, ctx) {
    state.queue = state.queue.filter((t) => t !== ticket)
    const holder = {
        id: ticket.id,
        pid: ticket.pid,
        start: ticket.start,
        tokens: k,
        want: ticket.want,
        class: ticket.class,
        verb: ticket.verb,
        lane: ticket.lane,
        who: ticket.who,
        since: ticket.since,
        grantedAt: ctx.now,
    }
    if (ticket.owner) holder.owner = ticket.owner
    if (ticket.whole) holder.whole = true
    state.holders.push(holder)
    return holder
}

/**
 * Serve the queue in order. The ticket at the head is issued what it asks for, or as much of it as there
 * is room for, as soon as there is room for one; a ticket that cannot be issued anything stops the queue
 * behind it. The one ticket that may pass it is a funnel ticket behind a ticket the other classes' limit
 * holds back, and only from the funnel reserve, which that ticket could never have used.
 *
 * A whole-width ticket (`CAMEL_TOKEN_WHOLE=1`) is issued its width at once or nothing. At the head, with
 * less room than its width, it holds the queue as a ticket with no room does; a width the capacity of the
 * moment cannot carry at all stands aside instead, so the queue behind it is served while it waits.
 */
export function schedule(state, ctx) {
    const grants = []
    for (;;) {
        let picked = null
        let heldBack = false
        for (const { t } of orderOf(state, ctx)) {
            const { room, by } = roomOf(t.class, state, ctx)
            const want = wantOf(t, ctx.lim)
            if (!heldBack) {
                if (t.whole && room < want) {
                    if (standsAside(t, ctx.lim)) continue
                } else if (room >= 1) {
                    picked = { t, k: Math.min(want, room) }
                    break
                }
                if (by !== 'reserve') break
                heldBack = true
                continue
            }
            if (!isFunnel(t)) continue
            const k = Math.min(want, room, ctx.lim.reserve - heldOf(state, isFunnel))
            if (t.whole ? k >= want : k >= 1) picked = { t, k }
            break
        }
        if (!picked) break
        const heldBefore = heldOf(state) + (ctx.legacy || 0)
        const holder = grantTicket(state, picked.t, picked.k, ctx)
        grants.push({ ticket: picked.t, holder, granted: picked.k, heldBefore })
    }
    return grants
}

/** Take back what dead processes hold and drop the tickets of dead waiters. Returns what was removed. */
export function reap(state, alive) {
    const gone = []
    const keep = (x) => {
        if (alive(x.pid, x.start)) return true
        gone.push(x)
        return false
    }
    state.holders = state.holders.filter(keep)
    state.queue = state.queue.filter(keep)
    return gone
}

/** Where a ticket is now: issued (`holder`), still waiting (`queued`), or gone (its waiter died). */
export function locate(state, id) {
    const holder = state.holders.find((h) => h.id === id)
    if (holder) return { holder }
    const ticket = state.queue.find((t) => t.id === id)
    if (ticket) return { queued: ticket }
    return { gone: true }
}

/**
 * More tokens for a holder, never waiting: none while anybody is queued, only into its room, and a build
 * holder no further than the build limit.
 */
export function growHolder(state, me, n, ctx) {
    if (state.queue.length > 0) return { granted: 0, why: 'queue' }
    const { room } = roomOf(me.class, state, ctx)
    const mine = heldOf(state, (h) => same(h, me))
    const ceiling = me.class === 'build' ? ctx.lim.buildMax : ctx.size
    const k = Math.max(0, Math.min(n, room, ceiling - mine))
    if (k > 0) {
        state.holders.push({
            id: `g-${state.nextId++}`,
            pid: me.pid,
            start: me.start,
            tokens: k,
            want: n,
            class: me.class,
            verb: 'grow',
            lane: me.lane,
            who: me.who,
            since: ctx.now,
            grantedAt: ctx.now,
            ...(me.owner ? { owner: me.owner } : {}),
        })
    }
    return { granted: k, why: k > 0 ? 'room' : 'no-room', room }
}

/** Give `n` of a holder's tokens back, the newest first. Returns what it holds afterwards. */
export function dropHolder(state, me, n) {
    let left = n
    for (let i = state.holders.length - 1; i >= 0 && left > 0; i--) {
        const h = state.holders[i]
        if (!same(h, me)) continue
        const d = Math.min(h.tokens, left)
        h.tokens -= d
        left -= d
    }
    state.holders = state.holders.filter((h) => h.tokens > 0)
    return heldOf(state, (h) => same(h, me))
}

/** Everything a process holds or waits for, given back. */
export function releaseAll(state, me) {
    state.holders = state.holders.filter((h) => !same(h, me))
    state.queue = state.queue.filter((t) => !same(t, me))
}

/** The holder whose token covers a process: one on its ancestry, or a lease owned by one on it. */
export function coverOf(state, chain) {
    const on = (who) => who && chain.some((c) => c.pid === who.pid && c.start === who.start)
    for (const h of state.holders) {
        if (on(h)) return { holder: h, via: 'holder' }
        if (on(h.owner)) return { holder: h, via: 'owner' }
    }
    return null
}

/**
 * The pool's own alarm: a ticket that could have been issued something has waited, and no waiting
 * process has looked at the pool for as long. Every waiter advances the state every poll, so this holds
 * only when every waiter is stopped or wedged. A pool whose capacity is held -- by its own holders or by
 * work outside it -- is not in this state, whatever its size says.
 */
export function alarmOf(stored, ctx, { quietMs, staleMs }) {
    const probe = clone(stored)
    reap(probe, ctx.alive)
    const grants = schedule(probe, ctx)
    if (grants.length === 0) return null
    const oldest = grants.reduce((a, g) => Math.max(a, ctx.now - g.ticket.since), 0)
    if (quietMs < staleMs || oldest < staleMs) return null
    const g = grants[0]
    const quiet = Number.isFinite(quietMs) ? `${Math.round(quietMs / 1000)} s` : 'ever'
    return (
        `ALARM ticket ${g.ticket.id} (class ${g.ticket.class}, want ${g.ticket.want}, waited ${Math.round(oldest / 1000)} s) ` +
        `could be issued ${g.granted} token(s) within capacity ${ctx.capacity}, and no waiting process has looked at the pool for ${quiet}: ` +
        `the waiter of pid ${g.ticket.pid} is stopped or wedged`
    )
}

const fixed = (x) => (Number.isFinite(x) ? x.toFixed(2) : '?')
const span = (ms) => {
    if (ms < 3_600_000) return `${Math.round(ms / 1000)} s`
    const m = Math.floor(ms / 60_000)
    return `${Math.floor(m / 60)}h${String(m % 60).padStart(2, '0')}m`
}

/**
 * The processes that have held tokens past the time a holder of their class is expected to take
 * (`CAMEL_TOKEN_HOLD_ALARM_S`, 3 h; funnel `CAMEL_TOKEN_HOLD_ALARM_FUNNEL_S`, 6 h), longest first. They
 * are alive -- a dead one is already taken back -- and the pool does not end them; it names them.
 */
export function longHoldersOf(state, ctx, cfg) {
    const byProcess = new Map()
    for (const h of state.holders) {
        const key = `${h.pid}:${h.start}`
        const p = byProcess.get(key) ?? { pid: h.pid, lane: h.lane, class: h.class, tokens: 0, since: h.grantedAt }
        p.tokens += h.tokens
        p.since = Math.min(p.since, h.grantedAt)
        byProcess.set(key, p)
    }
    const long = []
    for (const p of byProcess.values()) {
        const limitMs = (p.class === 'funnel' ? cfg.holdAlarmFunnelS : cfg.holdAlarmS) * 1000
        const heldMs = ctx.now - p.since
        if (heldMs > limitMs) long.push({ ...p, heldMs, limitMs })
    }
    return long.sort((a, b) => b.heldMs - a.heldMs)
}

/** The alarm a holder past its time raises: who it is, and how long it has held. */
export function longHolderAlarm(p) {
    return (
        `ALARM pid ${p.pid} (lane ${p.lane}, class ${p.class}) has held ${p.tokens} token(s) for ${span(p.heldMs)}, ` +
        `past the ${span(p.limitMs)} a holder of its class is expected to take; it is alive, and the pool does not end it`
    )
}

/** One sentence that says why the pool is as it is. */
export function statusOf(state, ctx, cfg) {
    const held = heldOf(state) + (ctx.legacy || 0)
    const outside =
        ctx.capacity < cfg.size
            ? `capacity ${ctx.capacity} of ${cfg.size} (1m load ${fixed(ctx.load1)}: about ${ctx.outside} core(s) of work outside the pool` +
              (ctx.atFloor ? `, so the capacity is at its floor of ${Math.min(cfg.floor, cfg.size)})` : ')')
            : `capacity ${ctx.capacity} of ${cfg.size}`
    const long = longHoldersOf(state, ctx, cfg)
    const longText =
        long.length === 0
            ? ''
            : `; held past their time: ${long.map((p) => `pid ${p.pid} (lane ${p.lane}, class ${p.class}, ${p.tokens} token(s), ${span(p.heldMs)})`).join(', ')}`
    if (state.queue.length === 0) return `${outside}; ${held} held; nobody waits${longText}`
    const order = orderOf(state, ctx).map(({ t }) => t)
    const aside = order.filter((t) => standsAside(t, ctx.lim))
    const head = order.find((t) => !standsAside(t, ctx.lim))
    let why
    if (!head) why = `every waiting ticket asks for a whole width the capacity of ${ctx.capacity} cannot carry now`
    else {
        const { room, by } = roomOf(head.class, state, ctx)
        const want = wantOf(head, ctx.lim)
        if (head.whole && room >= 1 && room < want) why = `${head.id} waits for its whole width of ${want} (room for ${room}), and the tickets behind it wait with it`
        else if (room >= 1) why = `room for ${room} more`
        else if (by === 'reserve') why = `the classes other than funnel hold their limit of ${ctx.lim.nonFunnel} (${ctx.lim.reserve} kept for funnel)`
        else if (ctx.capacity < cfg.size) why = `${outside}, and all of it is held (${held})`
        else why = `the pool is full (${held} of ${cfg.size} held)`
    }
    const first = head ?? order[0]
    const waited = Math.round((ctx.now - first.since) / 1000)
    const asideText =
        aside.length === 0
            ? ''
            : `; standing aside until the capacity can carry them: ${aside.map((t) => `${t.id} (whole width ${wantOf(t, ctx.lim)})`).join(', ')}`
    return (
        `${why}; ${state.queue.length} ticket(s) wait, first ${first.id} (class ${first.class}, want ${first.want}${first.whole ? ' whole' : ''}, waited ${waited} s)` +
        asideText +
        longText
    )
}

// --- the machine -----------------------------------------------------------------------------------

/** `pid (comm) state ppid pgrp session ... starttime`: the fields after the last `)`, or null. */
export function parseStat(text) {
    const close = text.lastIndexOf(')')
    if (close < 0) return null
    const f = text.slice(close + 2).trim().split(/\s+/)
    if (f.length < 20) return null
    return { state: f[0], ppid: Number(f[1]), session: Number(f[3]), start: Number(f[19]) }
}

/** The host as the pool reads it. Every reading the tests replace is here. */
export function systemFor(env = process.env) {
    const procs = fs.existsSync('/proc/self/stat')
    const identity = (pid) => {
        if (!Number.isInteger(pid) || pid <= 0) return null
        if (procs) {
            let text
            try {
                text = fs.readFileSync(`/proc/${pid}/stat`, 'utf8')
            } catch {
                return null
            }
            const s = parseStat(text)
            // A zombie has exited: whatever it held is the pool's again.
            if (!s || s.state === 'Z' || s.state === 'X' || s.state === 'x') return null
            return { pid, ...s }
        }
        try {
            process.kill(pid, 0)
        } catch (e) {
            if (e.code !== 'EPERM') return null
        }
        return { pid, state: '?', ppid: 0, session: 0, start: 0 }
    }
    return {
        now: () => Date.now(),
        identity,
        alive(pid, start) {
            const id = identity(pid)
            return id !== null && (start === undefined || start === null || id.start === start)
        },
        load1() {
            let text = env.CAMEL_TOKEN_LOAD_NOW || ''
            if (!text && env.CAMEL_TOKEN_LOAD_FILE) {
                try {
                    text = fs.readFileSync(env.CAMEL_TOKEN_LOAD_FILE, 'utf8')
                } catch {
                    text = ''
                }
            }
            if (!text) {
                try {
                    text = fs.readFileSync('/proc/loadavg', 'utf8')
                } catch {
                    text = ''
                }
            }
            const n = Number(String(text).trim().split(/\s+/)[0])
            return Number.isFinite(n) && n >= 0 ? n : 0
        },
        legacyHeld: (dir) => legacyHeld(dir),
        hostname: () => os.hostname(),
        cores: hostCores,
    }
}

/**
 * The tokens an earlier pool in the same directory still holds: `token-NN.lock` files with a flock the
 * kernel lists. Those holders run code from before this pool and are counted against its capacity until
 * they let go; no file, no cost but a directory listing.
 */
export function legacyHeld(dir) {
    let names
    try {
        names = fs.readdirSync(dir)
    } catch {
        return []
    }
    const files = names.filter((n) => /^token-\d+\.lock$/.test(n)).sort()
    if (files.length === 0) return []
    let table
    try {
        table = fs.readFileSync('/proc/locks', 'utf8')
    } catch {
        return []
    }
    const locked = new Set()
    for (const line of table.split('\n')) {
        const f = line.trim().split(/\s+/)
        if (f[1] !== 'FLOCK') continue
        const ino = String(f[5] || '').split(':').pop()
        if (ino) locked.add(ino)
    }
    if (locked.size === 0) return []
    const held = []
    for (const name of files) {
        try {
            if (locked.has(fs.statSync(path.join(dir, name), { bigint: true }).ino.toString())) held.push(name)
        } catch {
            // gone between the listing and the stat: not held
        }
    }
    return held
}

/** The serve an earlier pool ran, if it is still running: it retires itself once its tokens are back. */
function legacyBroker(cfg, sys) {
    let pid
    try {
        pid = Number(fs.readFileSync(path.join(cfg.hostHome, 'tokens', 'serve.lock', 'pid'), 'utf8').trim())
    } catch {
        return null
    }
    if (!sys.identity(pid)) return null
    let cmd = ''
    try {
        cmd = fs.readFileSync(`/proc/${pid}/cmdline`, 'utf8').split('\0').join(' ')
    } catch {
        return null
    }
    return /host-tokens\.sh/.test(cmd) && /\bserve\b/.test(cmd) ? pid : null
}

/** The ancestry of `pid`, itself first, up to (not including) init. */
export function chainOf(sys, pid) {
    const chain = []
    let p = pid
    for (let i = 0; i < 512 && p > 1; i++) {
        const id = sys.identity(p)
        if (!id) break
        chain.push({ pid: id.pid, start: id.start })
        p = id.ppid
    }
    return chain
}

// --- the committed state ---------------------------------------------------------------------------

export class Store {
    constructor(dir) {
        this.dir = dir
        this.stateDir = path.join(dir, 'state')
    }

    file(seq) {
        return path.join(this.stateDir, `s-${String(seq).padStart(12, '0')}.json`)
    }

    prepare() {
        fs.mkdirSync(this.stateDir, { recursive: true })
    }

    /**
     * The newest state that reads. `top` is the newest number on disk, which the next commit follows even
     * when that file does not read (it cannot be a half-written one: a commit is a link of a whole file).
     */
    latest() {
        for (let attempt = 0; ; attempt++) {
            let names
            try {
                names = fs.readdirSync(this.stateDir)
            } catch (e) {
                if (e.code !== 'ENOENT') throw e
                this.prepare()
                names = []
            }
            const seqs = []
            for (const name of names) {
                const m = /^s-(\d+)\.json$/.exec(name)
                if (m) seqs.push(Number(m[1]))
            }
            seqs.sort((a, b) => b - a)
            const top = seqs.length > 0 ? seqs[0] : 0
            const problems = []
            let vanished = false
            for (const seq of seqs) {
                let text
                try {
                    text = fs.readFileSync(this.file(seq), 'utf8')
                } catch (e) {
                    if (e.code === 'ENOENT') {
                        vanished = true
                        break
                    }
                    throw e
                }
                let state
                try {
                    state = JSON.parse(text)
                } catch {
                    problems.push(`state ${path.basename(this.file(seq))} does not read as JSON`)
                    continue
                }
                if (Number(state.format) > FORMAT) {
                    throw new UsageError(`the pool state ${this.file(seq)} was written by a newer token pool (format ${state.format}; this one reads ${FORMAT})`)
                }
                return { base: seq, top, state: normalize(state), names, problems }
            }
            // A file that was listed and is gone was collected under a reader this slow: list again.
            if (vanished && attempt < 100) continue
            return { base: 0, top, state: emptyState(), names, problems }
        }
    }

    /** Commit `state` as number `top + 1`. False when another commit took that number first. */
    commit(top, state) {
        const tmp = path.join(this.stateDir, `tmp-${process.pid}-${crypto.randomBytes(6).toString('hex')}.json`)
        fs.writeFileSync(tmp, JSON.stringify(state))
        try {
            fs.linkSync(tmp, this.file(top + 1))
            return true
        } catch (e) {
            if (e.code === 'EEXIST') return false
            throw e
        } finally {
            try {
                fs.unlinkSync(tmp)
            } catch {
                // already gone
            }
        }
    }

    /** Remove the states past the ones kept, and the temporary files of writers that died. */
    collect(names, newest, alive) {
        for (const name of names) {
            const s = /^s-(\d+)\.json$/.exec(name)
            const t = /^tmp-(\d+)-[0-9a-f]+\.json$/.exec(name)
            const old = s && Number(s[1]) <= newest - KEEP_STATES
            const orphan = t && Number(t[1]) !== process.pid && !alive(Number(t[1]))
            if (!old && !orphan) continue
            try {
                fs.unlinkSync(path.join(this.stateDir, name))
            } catch {
                // somebody else collected it
            }
        }
    }
}

const sameCore = (a, b) =>
    JSON.stringify([a.nextId, a.holders, a.queue]) === JSON.stringify([b.nextId, b.holders, b.queue])

const iso = (ms) => new Date(ms).toISOString().replace(/\.\d+Z$/, 'Z')

/** The pool: a store, the numbers it runs by, and the machine it reads. */
export class Pool {
    constructor(cfg, sys = systemFor()) {
        this.cfg = cfg
        this.sys = sys
        this.store = new Store(cfg.dir)
        this.stampFile = path.join(cfg.dir, 'poll.stamp')
    }

    /** The reading one advance is made against: the time, the load, the capacity and the limits. */
    context(state) {
        const now = this.sys.now()
        const load1 = this.sys.load1()
        const legacyFiles = this.sys.legacyHeld(this.cfg.dir)
        const poolLoad = poolLoadAt(state.ema, now)
        const cap = capacityOf(this.cfg, { load1, poolLoad })
        const memo = new Map()
        const alive = (pid, start) => {
            const key = `${pid}:${start}`
            if (!memo.has(key)) memo.set(key, this.sys.alive(pid, start))
            return memo.get(key)
        }
        return {
            now,
            load1,
            poolLoad,
            legacy: legacyFiles.length,
            legacyFiles,
            ...cap,
            lim: limitsOf(this.cfg, cap.capacity),
            ageMs: this.cfg.ageS * 1000,
            size: this.cfg.size,
            alive,
        }
    }

    /**
     * One advance of the state: take back what dead processes hold, serve the queue, apply `change`,
     * serve the queue again, and commit if anything changed. `change(state, ctx)` may run more than once
     * (a commit that lost is read and made again), so it must depend on nothing but its arguments.
     */
    transact(change) {
        for (let attempt = 0; attempt < 10_000; attempt++) {
            const read = this.store.latest()
            const before = read.state
            const ctx = this.context(before)
            const next = clone(before)
            const reaped = reap(next, ctx.alive)
            const grants = schedule(next, ctx)
            const result = change ? change(next, ctx) : undefined
            grants.push(...schedule(next, ctx))
            const out = { result, state: next, before, ctx, reaped, grants, problems: read.problems, seq: read.base, committed: false }
            if (sameCore(before, next)) return out
            next.committedAt = ctx.now
            next.ema = { value: poolLoadAt(before.ema, ctx.now), held: heldOf(next) + ctx.legacy, at: ctx.now }
            next.peak = Math.max(Number(before.peak) || 0, heldOf(next) + ctx.legacy)
            let won
            try {
                won = this.store.commit(read.top, next)
            } catch (e) {
                if (e.code === 'EACCES' || e.code === 'EROFS' || e.code === 'EPERM') return { ...out, readOnly: e.code }
                throw e
            }
            if (!won) continue
            this.after(before, next, ctx, grants, reaped)
            this.store.collect(read.names, read.top + 1, (pid) => ctx.alive(pid))
            return { ...out, committed: true, seq: read.top + 1 }
        }
        throw new Error('the pool state could not be committed in 10000 attempts')
    }

    /** What a commit leaves beside the state: the peak markers and the issuance log. */
    after(before, next, ctx, grants, reaped) {
        if (next.peak > (Number(before.peak) || 0)) {
            try {
                fs.writeFileSync(path.join(this.cfg.dir, `peak-${next.peak}`), '')
            } catch {
                // the marker is a reading for other tools; the state holds the peak
            }
        }
        const lines = []
        for (const g of grants) lines.push(this.issueLine(g.ticket.verb, g.ticket.want, g.granted, ctx, g.heldBefore, g.ticket, ctx.now - g.ticket.since))
        for (const x of reaped) {
            const kind = x.tokens === undefined ? 'ticket' : 'holder'
            lines.push(`${iso(ctx.now)} reap ${kind} ${x.id} pid=${x.pid} tokens=${x.tokens ?? 0} class=${x.class} lane=${x.lane}: its process is gone`)
        }
        this.log(lines)
    }

    issueLine(verb, want, granted, ctx, inuse, who, waitedMs) {
        return (
            `${iso(ctx.now)} ${verb} want=${want} granted=${granted} capacity=${ctx.capacity} max=${this.cfg.size} ` +
            `load1=${fixed(ctx.load1)} outside=${ctx.outside} inuse=${inuse} lane=${who.lane} class=${who.class} pid=${who.pid}` +
            (waitedMs === undefined ? '' : ` waited=${Math.round(waitedMs)}ms`)
        )
    }

    log(lines) {
        if (lines.length === 0) return
        try {
            fs.appendFileSync(path.join(this.cfg.dir, 'issue.log'), lines.join('\n') + '\n')
        } catch {
            // evidence, not state
        }
    }

    /** A waiter was here: the alarm reads this to tell a wedged queue from a queue being served. */
    touch() {
        const now = new Date()
        try {
            fs.utimesSync(this.stampFile, now, now)
        } catch {
            try {
                fs.writeFileSync(this.stampFile, '')
            } catch {
                // a pool this process cannot write is read only
            }
        }
    }

    quietMs() {
        try {
            return this.sys.now() - fs.statSync(this.stampFile).mtimeMs
        } catch {
            return Infinity
        }
    }

    /**
     * Wait until ticket `id` is issued, its waiter is gone, the deadline passes or `cancelled()` says so.
     * Every pass advances the state, so a waiter serves the whole queue, not only itself.
     */
    async waitFor(id, { deadline, cancelled = () => false, note = () => {} }) {
        const waker = new Waker(this.store.stateDir)
        let lastNote = -Infinity
        try {
            for (;;) {
                const r = this.transact()
                this.touch()
                const at = locate(r.state, id)
                if (at.holder) return { granted: at.holder.tokens, r }
                if (at.gone) return { gone: true, r }
                const now = this.sys.now()
                const stop = cancelled()
                if (now >= deadline || stop) {
                    // Withdrawn in the same advance that could have issued it: issued wins.
                    const w = this.transact((s) => {
                        const a = locate(s, id)
                        if (a.queued) s.queue = s.queue.filter((t) => t.id !== id)
                        return a
                    })
                    const after = locate(w.state, id)
                    if (after.holder) return { granted: after.holder.tokens, r: w }
                    // The reading the waiter last saw, with its own ticket still in it: that is what kept it.
                    return { timeout: !stop, cancelled: stop, r }
                }
                if (now - lastNote >= NOTE_EVERY_MS) {
                    lastNote = now
                    note(r)
                }
                await waker.wait(Math.max(1, Math.min(this.cfg.pollMs, deadline - now)))
            }
        } finally {
            waker.close()
        }
    }
}

/** Wakes a waiter when a state is committed, and at the latest after `ms`. */
class Waker {
    constructor(dir) {
        this.pending = null
        try {
            this.watcher = fs.watch(dir, { persistent: false }, () => this.fire())
            this.watcher.on('error', () => {})
        } catch {
            this.watcher = null
        }
    }
    fire() {
        const p = this.pending
        this.pending = null
        if (p) p()
    }
    wait(ms) {
        return new Promise((resolve) => {
            const timer = setTimeout(() => {
                this.pending = null
                resolve()
            }, ms)
            this.pending = () => {
                clearTimeout(timer)
                resolve()
            }
        })
    }
    close() {
        try {
            this.watcher?.close()
        } catch {
            // closed
        }
    }
}

// --- the commands ---------------------------------------------------------------------------------

function say(cfg, line) {
    if (cfg.noteFile) {
        try {
            fs.appendFileSync(cfg.noteFile, line + '\n')
            return
        } catch {
            // fall through to the stream
        }
    }
    process.stderr.write(line + '\n')
}

/** A width the pool can have: at most its size, and a cut is said. */
function widthOf(cfg, raw) {
    const text = raw === undefined || raw === '' ? '1' : String(raw)
    if (!/^\d+$/.test(text)) throw new UsageError(`the width is not a whole number: '${raw}'`)
    let want = Number(text)
    if (want < 1) throw new UsageError('a width of less than one token asks for nothing')
    if (want > cfg.size) {
        process.stderr.write(`[tokens] width ${want} > pool ${cfg.size}: using ${cfg.size} (lane=${cfg.lane})\n`)
        want = cfg.size
    }
    return want
}

function ticketFor(cfg, subject, verb, want, owner) {
    const t = { pid: subject.pid, start: subject.start, want, class: cfg.cls, verb, lane: cfg.lane, who: cfg.who || String(subject.pid) }
    if (owner) t.owner = owner
    if (cfg.whole) t.whole = true
    return t
}

/** Is a claim of `CAMEL_TOKENS_COVERED=1` true for `pid`: does a holder cover it? */
function coverFor(pool, pid) {
    const r = pool.transact()
    return coverOf(r.state, chainOf(pool.sys, pid))
}

/** Ask for tokens for `subject` and wait. Returns { granted, waitMs, want } or { timeout | gone }. */
async function acquire(pool, subject, verb, want, { owner = null, quiet = pool.cfg.quiet, cancelled } = {}) {
    const cfg = pool.cfg
    const t0 = pool.sys.now()
    const e = pool.transact((s, ctx) => {
        const n = s.nextId++
        s.queue.push({ id: `t-${n}`, n, ...ticketFor(cfg, subject, verb, want, owner), since: ctx.now })
        return `t-${n}`
    })
    if (e.readOnly) throw new UsageError(`this process cannot write the pool at ${cfg.dir} (${e.readOnly}), so it cannot ask it for a token`)
    const id = e.result
    const at = locate(e.state, id)
    let result
    if (at.holder) result = { granted: at.holder.tokens }
    else {
        result = await pool.waitFor(id, {
            deadline: t0 + cfg.waitS * 1000,
            cancelled,
            note: (r) => {
                if (quiet) return
                const waited = Math.round((pool.sys.now() - t0) / 1000)
                say(cfg, `host-tokens: waiting for a token: want ${want} of ${cfg.size} (lane=${cfg.lane}, class=${cfg.cls}, waited ${waited}s): ${statusOf(r.state, r.ctx, cfg)}`)
            },
        })
    }
    result.waitMs = pool.sys.now() - t0
    result.want = want
    if (result.granted && cfg.report) {
        try {
            fs.appendFileSync(cfg.report, `${subject.pid} ${Math.round(result.waitMs)} ${result.granted}\n`)
        } catch {
            // a reading the caller asked for; the take stands without it
        }
    }
    return result
}

function noTokenWithin(pool, want, waitMs, r) {
    const cfg = pool.cfg
    process.stderr.write(
        `host-tokens: no ${want} token(s) of ${cfg.size} within ${cfg.waitS} s (${Math.round(waitMs / 1000)} s waited, lane=${cfg.lane}, class=${cfg.cls}): nothing was run, so this exits 6\n`,
    )
    if (r) process.stderr.write(`host-tokens:   ${statusOf(r.state, r.ctx, cfg)}\n`)
}

/**
 * `grant VERB WANT PID`: the request of `run`, `run-quiet` and `take-up-to`, for the shell `PID` that will
 * `exec` the command. Prints `GRANTED WAIT_MS COVERED WANT` on one line; exit 6 when the wait ran out.
 */
async function verbGrant(cfg, sys, env, args) {
    const [verb, rawWant, rawPid] = args
    if (!['run', 'run-quiet', 'take-up-to'].includes(verb)) throw new UsageError(`grant is for run, run-quiet and take-up-to, not '${verb}'`)
    const subject = sys.identity(Number(rawPid))
    if (!subject) throw new UsageError(`grant needs the pid of the shell it is for, and '${rawPid}' is not a live process`)
    const pool = new Pool(verb === 'run-quiet' ? { ...cfg, quiet: true } : cfg, sys)
    const want = widthOf(cfg, verb === 'run-quiet' ? '1' : rawWant)
    if (env.CAMEL_TOKENS_COVERED === '1') {
        const cover = coverFor(pool, subject.pid)
        if (cover) {
            let width = 0
            if (verb === 'take-up-to') {
                const held = Number(env.CAMEL_TOKENS_HELD)
                width = Number.isInteger(held) && held >= 1 ? Math.min(held, want) : want
            }
            process.stdout.write(`${width} 0 1 ${want}\n`)
            return 0
        }
        process.stderr.write(`[tokens] COVERED was claimed and is not true: no ancestor holds a token; taking ${verb === 'run-quiet' ? 'one' : 'tokens'} of this process's own (lane=${cfg.lane})\n`)
    }
    const r = await acquire(pool, subject, verb, want)
    if (r.gone) {
        process.stderr.write(`host-tokens: the process the tokens were asked for (pid ${subject.pid}) is gone\n`)
        return 1
    }
    if (!r.granted) {
        noTokenWithin(pool, want, r.waitMs, r.r)
        return 6
    }
    process.stdout.write(`${r.granted} ${Math.round(r.waitMs)} 0 ${want}\n`)
    return 0
}

/** `take N`: take up to N tokens for this process, say so, and give them back as it exits. */
async function verbTake(cfg, sys, env, args) {
    const me = sys.identity(process.pid)
    const pool = new Pool(cfg, sys)
    if (env.CAMEL_TOKENS_COVERED === '1') {
        const cover = coverFor(pool, process.pid)
        if (cover) {
            if (!cfg.quiet) process.stderr.write(`host-tokens: covered by ${cover.holder.id} held by pid ${cover.holder.pid}; taking nothing\n`)
            return 0
        }
        process.stderr.write(`[tokens] COVERED was claimed and is not true: no ancestor holds a token; taking tokens of this process's own (lane=${cfg.lane})\n`)
    }
    const want = widthOf(cfg, args[0])
    const r = await acquire(pool, me, 'take', want)
    if (!r.granted) {
        noTokenWithin(pool, want, r.waitMs, r.r)
        return 6
    }
    if (!cfg.quiet) process.stdout.write(`host-tokens: took ${r.granted} of ${cfg.size} tokens (asked ${want}, lane=${cfg.lane}, waited ${Math.floor(r.waitMs / 1000)}s)\n`)
    pool.transact((s) => releaseAll(s, me))
    return 0
}

/** `show`: the pool as it is, advanced once. */
function verbShow(cfg, sys) {
    const pool = new Pool(cfg, sys)
    const stored = pool.store.latest()
    const alarm = alarmOf(stored.state, pool.context(stored.state), { quietMs: pool.quietMs(), staleMs: cfg.staleS * 1000 })
    const r = pool.transact()
    const { state, ctx } = r
    const out = []
    out.push(`host=${sys.hostname()} nproc=${sys.cores()}`)
    out.push(`pool: ${cfg.dir} size=${cfg.size} lane=${cfg.lane} impl=${implVersion()} state=${r.seq}`)
    out.push(
        `capacity: ${ctx.capacity} of ${cfg.size} cores (1m load ${fixed(ctx.load1)}, the pool's own ${fixed(ctx.poolLoad)}, ` +
            `outside ${ctx.outside}, floor ${Math.min(cfg.floor, cfg.size)})`,
    )
    out.push(`limits: classes other than funnel ${ctx.lim.nonFunnel} (${ctx.lim.reserve} kept for funnel), a build request ${ctx.lim.buildMax}`)
    out.push(`funnel holders: ${heldOf(state, isFunnel)} of share ${ctx.lim.share} (a funnel ticket orders as build at or above the share)`)
    // One row per token, as `held by pid ... record: PID LANE WHO SINCE CLASS ID VERB`: a reader counts
    // a run's tokens by its lane on these rows.
    let number = 0
    for (const h of [...state.holders].sort((a, b) => a.grantedAt - b.grantedAt || a.pid - b.pid)) {
        const age = Math.max(0, Math.round((ctx.now - h.grantedAt) / 1000))
        for (let i = 0; i < h.tokens; i++) {
            number += 1
            out.push(
                `  token ${String(number).padStart(2, '0')} held by pid ${h.pid} (held ${age}s) ` +
                    `record: ${h.pid} ${h.lane} ${h.who} ${iso(h.grantedAt)} ${h.class} ${h.id} ${h.verb}${h.owner ? ` owner=${h.owner.pid}` : ''}`,
            )
        }
    }
    for (const name of ctx.legacyFiles) {
        number += 1
        out.push(`  token ${String(number).padStart(2, '0')} held by an earlier pool (flock on ${name}) record: legacy`)
    }
    out.push('queue: (served in this order)')
    const order = orderOf(state, ctx)
    for (const { t, rank } of order) {
        out.push(
            `  ticket ${t.id} class=${t.class} effective=${RANK_NAMES[rank]} waited=${Math.round((ctx.now - t.since) / 1000)}s ` +
                `want=${t.want} pid=${t.pid} lane=${t.lane} verb=${t.verb}` +
                (t.whole ? (standsAside(t, ctx.lim) ? ' whole (stands aside: the capacity cannot carry it now)' : ' whole') : ''),
        )
    }
    if (order.length === 0) out.push('  (empty)')
    const broker = legacyBroker(cfg, sys)
    if (ctx.legacy > 0 || broker) {
        out.push(
            `legacy: ${ctx.legacy} token(s) held through an earlier pool's lock files` +
                (broker ? `; its serve (pid ${broker}) is still running and retires itself once those are back` : ''),
        )
    }
    out.push(`status: ${statusOf(state, ctx, cfg)}`)
    // Every alarm on one line, the queue's first: the oversight relays the line as it is.
    const alarms = [
        ...(alarm ? [alarm] : []),
        ...(r.problems.length > 0 ? [`ALARM ${r.problems.join('; ')}`] : []),
        ...longHoldersOf(state, ctx, cfg).map(longHolderAlarm),
    ]
    out.push(`alarm: ${alarms.length > 0 ? alarms.join(' | ') : 'none'}`)
    if (r.readOnly) out.push(`note: this process cannot write the pool (${r.readOnly}); what is shown was not committed`)
    const held = heldOf(state) + ctx.legacy
    out.push(`free=${Math.max(0, cfg.size - held)} held=${held} peak=${Math.max(Number(state.peak) || 0, held)}`)
    process.stdout.write(out.join('\n') + '\n')
    return 0
}

let implCache = null
function implVersion() {
    if (implCache === null) {
        try {
            implCache = crypto.createHash('sha256').update(fs.readFileSync(fileURLToPath(import.meta.url))).digest('hex').slice(0, 12)
        } catch {
            implCache = 'unknown'
        }
    }
    return implCache
}

/**
 * `lease`: one run's holding, asked one line at a time (SPEC.cn.md section 8). The process is the holder;
 * the process that started it is the owner, so everything that one starts is covered by the lease.
 */
async function verbLease(cfg, sys, env) {
    const pool = new Pool({ ...cfg, quiet: true }, sys)
    const self = sys.identity(process.pid)
    const parent = sys.identity(process.ppid)
    const me = {
        pid: self.pid,
        start: self.start,
        class: cfg.cls,
        lane: cfg.lane,
        who: cfg.who || String(self.pid),
        owner: parent ? { pid: parent.pid, start: parent.start } : null,
    }
    const coveredClaim = env.CAMEL_TOKENS_COVERED === '1'
    const mine = (state) => heldOf(state, (h) => same(h, me))
    let ended = false
    let busy = false
    let silence = null
    const lines = []

    const finish = (code) => {
        try {
            pool.transact((s) => releaseAll(s, me))
        } catch {
            // whatever is left is taken back when this process is gone
        }
        process.exit(code)
    }
    const answer = (line) => {
        try {
            process.stdout.write(line + '\n')
        } catch {
            finish(0)
        }
    }
    const quietFor = () => {
        if (silence) clearTimeout(silence)
        silence = setTimeout(() => finish(0), cfg.silenceS * 1000)
    }

    const handle = async (line) => {
        const [verb, arg] = line.trim().split(/\s+/)
        if (!verb) return false
        if (verb === 'quit') return true
        if (verb === 'hold') {
            if (coveredClaim) {
                const cover = coverFor(pool, process.pid)
                if (cover) {
                    answer('covered')
                    return false
                }
            }
            const want = widthOf(cfg, arg)
            const r = await acquire(pool, me, 'hold', want, { owner: me.owner, cancelled: () => ended })
            if (r.cancelled || r.gone) return true
            if (!r.granted) {
                const t = pool.transact()
                pool.log([pool.issueLine('hold', want, 0, t.ctx, heldOf(t.state) + t.ctx.legacy, me)])
                answer(`none ${Math.round(r.waitMs)}`)
                return false
            }
            answer(`held ${mine(pool.transact().state)} 0 ${Math.round(r.waitMs)}`)
            return false
        }
        if (verb === 'grow') {
            const n = /^\d+$/.test(arg || '') ? Number(arg) : 0
            if (n > 0) {
                // A lease served part of its width asks every second; only a growth that was given is
                // evidence worth a line.
                const r = pool.transact((s, ctx) => growHolder(s, me, n, ctx))
                const given = r.result.granted
                if (given > 0) pool.log([pool.issueLine('grow', n, given, r.ctx, heldOf(r.state) + r.ctx.legacy - given, me)])
                answer(`held ${mine(r.state)}`)
            } else answer(`held ${mine(pool.transact().state)}`)
            return false
        }
        if (verb === 'drop') {
            const n = /^\d+$/.test(arg || '') ? Number(arg) : 0
            const r = pool.transact((s) => dropHolder(s, me, n))
            answer(`held ${mine(r.state)}`)
            return false
        }
        if (verb === 'state') {
            const r = pool.transact()
            const queued = new Set(r.state.queue.filter((t) => !same(t, me)).map((t) => `${t.pid}:${t.start}`))
            const holders = new Set(r.state.holders.map((h) => `${h.pid}:${h.start}`))
            const free = Math.max(0, roomOf(me.class, r.state, r.ctx).room)
            answer(`state ${mine(r.state)} ${free} ${queued.size} ${holders.size} ${cfg.size}`)
            return false
        }
        answer(`error unknown request '${verb}'`)
        return false
    }

    const pump = async () => {
        if (busy) return
        busy = true
        if (silence) clearTimeout(silence)
        while (lines.length > 0) {
            if (await handle(lines.shift())) finish(0)
        }
        busy = false
        if (ended) finish(0)
        quietFor()
    }

    for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP']) process.on(signal, () => finish(0))
    process.stdout.on('error', () => finish(0))
    pool.store.prepare()
    answer('ready')
    quietFor()
    const rl = readline.createInterface({ input: process.stdin, terminal: false })
    rl.on('line', (line) => {
        lines.push(line)
        pump()
    })
    rl.on('close', () => {
        ended = true
        if (!busy) finish(0)
    })
    await new Promise(() => {})
}

export async function main(argv = process.argv.slice(2), env = process.env) {
    const [verb, ...args] = argv
    try {
        const major = Number(process.versions.node.split('.')[0])
        if (major < 18) throw new UsageError(`the pool needs node 18 or newer, and this is ${process.versions.node}`)
        const cfg = readConfig(env)
        const sys = systemFor(env)
        switch (verb ?? 'show') {
            case 'show':
                return verbShow(cfg, sys)
            case 'grant':
                return await verbGrant(cfg, sys, env, args)
            case 'take':
                return await verbTake(cfg, sys, env, args)
            case 'lease':
                return await verbLease(cfg, sys, env)
            case 'serve':
                process.stderr.write(
                    'host-tokens: this pool has no serve: every caller reads and advances one shared state (token-pool/SPEC.cn.md), so there is nothing to start\n',
                )
                return 0
            default:
                throw new UsageError(`unknown command '${verb}' (show, take, run, run-quiet, take-up-to, lease, self-test)`)
        }
    } catch (e) {
        process.stderr.write(`host-tokens: ${e instanceof UsageError ? e.message : e.stack || e}\n`)
        return 2
    }
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    main().then((code) => process.exit(code ?? 0))
}
