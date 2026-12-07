#!/usr/bin/env node
// Copyright (c) 2026 The Camel Authors. All rights reserved.
// Use of this source code is governed by the Apache License 2.0.
//
// The token pool's tests: every guarantee SPEC.cn.md states, checked twice where it can be. Part one is
// the policy as pure functions -- a made-up machine, a made-up clock, made-up processes -- so the order,
// the limits, the capacity and the liveness of the queue are read as facts, not as timings. Part two is
// the pool through `host-tokens.sh` with real processes on a pool of its own (Linux only: it reads
// /proc), so the interface every caller depends on, the reclaiming of a dead holder and the lease are
// read the way a caller meets them.
//
// Every request part two makes names its own short wait. The suite also checks its own length: it has to
// finish within 30 s whatever wait the environment it runs in names (the build host names 300 s).
//
// Run: node internal/tools/token-pool/pool.test.mjs   (or: bash internal/tools/host-tokens.sh self-test)

import assert from 'node:assert/strict'
import { spawn, spawnSync } from '../../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import {
    alarmOf,
    capacityOf,
    chainOf,
    coverOf,
    dropHolder,
    emptyState,
    growHolder,
    heldOf,
    legacyHeld,
    limitsOf,
    locate,
    longHolderAlarm,
    longHoldersOf,
    orderOf,
    parseStat,
    Pool,
    poolLoadAt,
    readConfig,
    reap,
    releaseAll,
    roomOf,
    schedule,
    standsAside,
    statusOf,
    Store,
    systemFor,
    UsageError,
    wantOf,
} from './pool.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const TOOL = path.resolve(HERE, '..', 'host-tokens.sh')
const STARTED = Date.now()
const LIMIT_S = 30

let checks = 0
let failed = 0
async function check(name, fn) {
    checks += 1
    const began = Date.now()
    try {
        await fn()
        const took = (Date.now() - began) / 1000
        console.log(`ok    ${name}${took >= 1 ? ` (${took.toFixed(1)} s)` : ''}`)
    } catch (e) {
        failed += 1
        console.log(`FAIL  ${name}: ${e && e.message ? e.message.split('\n').slice(0, 6).join(' | ') : e}`)
    }
}

// --- part one: the policy -------------------------------------------------------------------------

const T0 = 1_000_000_000_000

function config(over = {}) {
    const { size = 30, ...rest } = over
    return { ...readConfig({ CAMEL_TOKENS: String(size) }, { cores: 32 }), ...rest }
}

/** A reading of a made-up machine: the load, the clock, which processes live. */
function reading(cfg, state, { now = T0, load1 = 0, legacy = 0, dead = new Set() } = {}) {
    const poolLoad = poolLoadAt(state.ema, now)
    const cap = capacityOf(cfg, { load1, poolLoad })
    return {
        now,
        load1,
        poolLoad,
        legacy,
        legacyFiles: [],
        ...cap,
        lim: limitsOf(cfg, cap.capacity),
        ageMs: cfg.ageS * 1000,
        size: cfg.size,
        alive: (pid) => !dead.has(pid),
    }
}

let nextPid = 1000
function ticket(state, cls, want, { since = T0, pid = nextPid++, whole = false } = {}) {
    const n = state.nextId++
    const t = { id: `t-${n}`, n, pid, start: 1, want, class: cls, verb: 'run', lane: 'test', who: String(pid), since }
    if (whole) t.whole = true
    state.queue.push(t)
    return t
}
function holder(state, cls, tokens, { pid = nextPid++, grantedAt = T0 } = {}) {
    const h = { id: `h-${state.nextId++}`, pid, start: 1, tokens, want: tokens, class: cls, verb: 'run', lane: 'test', who: String(pid), since: grantedAt, grantedAt }
    state.holders.push(h)
    return h
}
const ids = (grants) => grants.map((g) => `${g.ticket.id}:${g.granted}`).join(' ')

await check('the pool is the host less two cores, or the number named; a malformed number is refused', () => {
    assert.equal(readConfig({}, { cores: 32 }).size, 30)
    assert.equal(readConfig({}, { cores: 2 }).size, 1)
    assert.equal(readConfig({ CAMEL_TOKENS: '24' }, { cores: 32 }).size, 24)
    assert.throws(() => readConfig({ CAMEL_TOKENS: 'many' }), UsageError)
    assert.throws(() => readConfig({ CAMEL_TOKENS: '0' }), UsageError)
    assert.throws(() => readConfig({ CAMEL_TOKEN_WAIT_S: '1.5' }), UsageError)
    assert.throws(() => readConfig({ CAMEL_TOKEN_CLASS: 'urgent' }), UsageError)
})

await check('the defaults: wait 300 s, floor 8, aging 300 s, a third reserved, half the share, a third per build', () => {
    const c = readConfig({}, { cores: 32 })
    assert.deepEqual(
        [c.waitS, c.floor, c.ageS, c.reserve, c.share, c.buildMax, c.pollMs, c.staleS, c.silenceS],
        [300, 8, 300, 10, 15, 10, 1000, 30, 60],
    )
    assert.equal(readConfig({ CAMEL_TOKENS: '1' }).reserve, 0, 'a reserve never covers the whole pool')
})

await check('capacity: an idle host carries the whole pool, a busy one is cut, never below the floor', () => {
    const cfg = config()
    assert.equal(capacityOf(cfg, { load1: 0, poolLoad: 0 }).capacity, 30)
    assert.equal(capacityOf(cfg, { load1: 12.4, poolLoad: 0 }).capacity, 18)
    const busy = capacityOf(cfg, { load1: 50, poolLoad: 0 })
    assert.equal(busy.capacity, 8)
    assert.equal(busy.atFloor, true)
    assert.equal(capacityOf(config({ size: 3 }), { load1: 50, poolLoad: 0 }).capacity, 3, 'a floor above the pool is the pool')
})

await check('capacity: the pool subtracts its own work averaged as the kernel averages load, so neither lags', () => {
    const cfg = config()
    // Six tokens held for ten minutes: the average is six, and a load of twelve is six cores outside.
    const long = { value: 6, held: 6, at: T0 - 600_000 }
    assert.equal(Math.round(poolLoadAt(long, T0)), 6)
    assert.equal(capacityOf(cfg, { load1: 12, poolLoad: poolLoadAt(long, T0) }).capacity, 24)
    // Six tokens issued a moment ago: their load has not reached the kernel's average yet, and neither has
    // the pool's own, so a load of twelve is twelve cores of work that is not the pool's.
    const fresh = { value: 0, held: 6, at: T0 - 100 }
    assert.equal(capacityOf(cfg, { load1: 12, poolLoad: poolLoadAt(fresh, T0) }).capacity, 18)
    // Thirty tokens held for an hour and all just given back: the load still says thirty for a minute,
    // and so does the pool's own average, so the work that just ended is not read as outside work.
    const ended = { value: 30, held: 0, at: T0 - 100 }
    assert.equal(capacityOf(cfg, { load1: 30, poolLoad: poolLoadAt(ended, T0) }).capacity, 30)
})

await check('limits follow the capacity: reserve, share and build limit are fractions of what the host carries', () => {
    const cfg = config()
    assert.deepEqual(limitsOf(cfg, 30), { capacity: 30, reserve: 10, nonFunnel: 20, share: 15, buildMax: 10 })
    assert.deepEqual(limitsOf(cfg, 8), { capacity: 8, reserve: 2, nonFunnel: 6, share: 4, buildMax: 2 })
    assert.deepEqual(limitsOf(cfg, 1), { capacity: 1, reserve: 0, nonFunnel: 1, share: 1, buildMax: 1 })
})

await check('the head is issued its whole width when the room holds it, and what there is when it does not', () => {
    const cfg = config({ size: 12, reserve: 0 })
    const s = emptyState()
    holder(s, 'test', 4)
    ticket(s, 'test', 6)
    ticket(s, 'test', 6)
    const g = schedule(s, reading(cfg, s))
    assert.equal(ids(g), 't-2:6 t-3:2')
    assert.equal(heldOf(s), 12)
})

await check('a ticket behind the head is never served while the head cannot be, and equal ranks go by arrival', () => {
    const cfg = config({ size: 4, reserve: 0 })
    const s = emptyState()
    holder(s, 'test', 4)
    const a = ticket(s, 'test', 2)
    const b = ticket(s, 'test', 1)
    assert.equal(schedule(s, reading(cfg, s)).length, 0)
    dropHolder(s, s.holders[0], 1)
    assert.equal(ids(schedule(s, reading(cfg, s))), `${a.id}:1`, 'the one token that came back is the head\'s, not the smaller one\'s')
    dropHolder(s, s.holders[0], 3)
    assert.equal(ids(schedule(s, reading(cfg, s))), `${b.id}:1`)
})

await check('the incident of 2026-12-06: capacity at the floor of 8, a funnel run holding 4, nothing starves', () => {
    // Pool of 30, one-minute load 50: capacity 8. The head asks for 8, the whole capacity; behind it a
    // ticket asks for 2. The head is issued the 4 there is room for at once, the small one is served as
    // soon as the funnel run gives its 4 back, no token is held without a holder record, and the pool
    // says the capacity is at its floor rather than raising an alarm.
    const cfg = config()
    const s = emptyState()
    const funnel = holder(s, 'funnel', 4)
    const head = ticket(s, 'test', 8, { since: T0 - 120_000 })
    const small = ticket(s, 'test', 2, { since: T0 - 60_000 })
    const ctx = reading(cfg, s, { load1: 50 })
    assert.equal(ctx.capacity, 8)
    assert.equal(ids(schedule(s, ctx)), `${head.id}:4`)
    assert.equal(s.queue.length, 1)
    assert.ok(s.holders.every((h) => h.tokens >= 1 && h.pid && h.class), 'every token belongs to a record')
    assert.match(statusOf(s, ctx, cfg), /capacity 8 of 30 .*floor of 8/)
    assert.equal(alarmOf(s, ctx, { quietMs: 0, staleMs: 30_000 }), null, 'a waiter that is being served is no alarm')
    assert.equal(alarmOf(s, ctx, { quietMs: Infinity, staleMs: 30_000 }), null, 'a full capacity is no alarm either')
    reap(s, (pid) => pid !== funnel.pid)
    const later = reading(cfg, s, { load1: 50 })
    assert.equal(ids(schedule(s, later)), `${small.id}:2`)
    assert.equal(s.queue.length, 0)
})

await check('the merge seat goes first: a funnel ticket arriving last is served before tickets of other classes', () => {
    const cfg = config({ size: 6, reserve: 0 })
    const s = emptyState()
    holder(s, 'test', 6)
    ticket(s, 'test', 2)
    ticket(s, 'build', 2)
    const f = ticket(s, 'funnel', 2)
    const order = orderOf(s, reading(cfg, s)).map(({ t }) => t.id)
    assert.equal(order[0], f.id)
    assert.deepEqual(order.slice(1), ['t-3', 't-2'], 'build before test, each by arrival')
})

await check('the funnel share: at or above it a funnel ticket orders as build, by arrival', () => {
    const cfg = config({ size: 6, reserve: 0, share: 2 })
    const s = emptyState()
    holder(s, 'funnel', 2)
    holder(s, 'test', 4)
    const b = ticket(s, 'build', 1)
    const f = ticket(s, 'funnel', 1)
    const order = orderOf(s, reading(cfg, s))
    assert.deepEqual(order.map(({ t, rank }) => `${t.id}/${rank}`), [`${b.id}/1`, `${f.id}/1`])
})

await check('aging: a waiting ticket rises one class per step and stops at build, never at funnel', () => {
    const cfg = config({ size: 4, reserve: 0, ageS: 300 })
    const s = emptyState()
    holder(s, 'test', 4)
    const batch = ticket(s, 'batch', 1, { since: T0 - 601_000 })
    const test = ticket(s, 'test', 1, { since: T0 - 10_000 })
    const old = ticket(s, 'test', 1, { since: T0 - 3_600_000 })
    const f = ticket(s, 'funnel', 1, { since: T0 })
    const order = orderOf(s, reading(cfg, s)).map(({ t, rank }) => `${t.id}/${rank}`)
    assert.deepEqual(order, [`${f.id}/0`, `${batch.id}/1`, `${old.id}/1`, `${test.id}/2`])
})

await check('the reserve: other classes together stop at capacity less the reserve, the merge seat takes the rest', () => {
    const cfg = config({ size: 6, reserve: 2 })
    const s = emptyState()
    const t = ticket(s, 'test', 6)
    assert.equal(ids(schedule(s, reading(cfg, s))), `${t.id}:4`)
    const t2 = ticket(s, 'build', 1)
    const f = ticket(s, 'funnel', 2)
    // The build ticket is held back by the other classes' limit; the funnel ticket behind it takes the
    // reserve, which the build ticket could never have used.
    assert.equal(ids(schedule(s, reading(cfg, s))), `${f.id}:2`)
    assert.equal(s.queue[0].id, t2.id)
})

await check('a funnel ticket passes a held-back ticket only from the reserve, never from the shared part', () => {
    const cfg = config({ size: 10, reserve: 2, share: 0 })
    const s = emptyState()
    holder(s, 'test', 8)
    holder(s, 'funnel', 1)
    const held = ticket(s, 'build', 1)
    const f = ticket(s, 'funnel', 5)
    // With a share of 0 the funnel ticket ranks as build, behind the build ticket that arrived first; the
    // other classes hold their limit of 8, so the build ticket is held back, and the funnel ticket is
    // issued the one reserved token that is left -- not the five it asked for.
    const g = schedule(s, reading(cfg, s))
    assert.equal(ids(g), `${f.id}:1`)
    assert.equal(heldOf(s, (h) => h.class === 'funnel'), 2, 'the funnel class is still within its reserve')
    assert.equal(s.queue[0].id, held.id)
})

await check('a build request is held to the build limit; other classes are not', () => {
    const cfg = config({ size: 6, reserve: 0, buildMax: 2 })
    const s = emptyState()
    const b = ticket(s, 'build', 6)
    const t = ticket(s, 'test', 6)
    assert.equal(ids(schedule(s, reading(cfg, s))), `${b.id}:2 ${t.id}:4`)
})

await check('growth: only while nobody waits, only into the room, never past the pool', () => {
    const cfg = config({ size: 6, reserve: 0 })
    const s = emptyState()
    const me = { ...holder(s, 'test', 2), lane: 'test', who: 'x' }
    const other = holder(s, 'test', 2)
    ticket(s, 'test', 3, { pid: 77 })
    assert.equal(growHolder(s, me, 4, reading(cfg, s)).granted, 0, 'a waiting ticket is served first')
    s.queue = []
    assert.equal(growHolder(s, me, 4, reading(cfg, s)).granted, 2)
    assert.equal(heldOf(s, (h) => h.pid === me.pid), 4)
    assert.equal(dropHolder(s, me, 3), 1, 'drop gives back the newest first')
    releaseAll(s, other)
    assert.equal(heldOf(s), 1)
    const b = emptyState()
    const builder = { ...holder(b, 'build', 1), lane: 'test', who: 'x' }
    assert.equal(growHolder(b, builder, 5, reading(config({ size: 6, reserve: 0, buildMax: 2 }), b)).granted, 1, 'a build grows no further than the build limit')
})

await check('reclaiming: a dead holder, a reused pid and a dead waiter are all taken back on the next advance', () => {
    const s = emptyState()
    const a = holder(s, 'test', 3)
    const b = holder(s, 'test', 2)
    const w = ticket(s, 'test', 1)
    const live = new Map([[b.pid, 2]]) // b's pid is alive, but it is another process now (another start)
    const gone = reap(s, (pid, start) => live.get(pid) === start)
    assert.deepEqual(gone.map((x) => x.id).sort(), [a.id, b.id, w.id].sort())
    assert.equal(heldOf(s), 0)
    assert.deepEqual(locate(s, w.id), { gone: true })
})

await check('a zombie is not alive: the stat line of an exited process reads as gone', () => {
    const line = '4242 (sh (x) y) Z 1 4242 4242 0 -1 4194560 82 0 0 0 0 0 0 0 20 0 1 0 987654 0 0'
    const s = parseStat(line)
    assert.equal(s.state, 'Z')
    assert.equal(s.ppid, 1)
    assert.equal(s.start, 987654)
})

await check('cover: a holder on the ancestry, or the owner of a lease on it, covers a process; nothing else does', () => {
    const s = emptyState()
    s.holders.push({ id: 'h-1', pid: 10, start: 5, tokens: 1, class: 'test' })
    s.holders.push({ id: 'h-2', pid: 20, start: 6, tokens: 4, class: 'test', owner: { pid: 30, start: 7 } })
    assert.equal(coverOf(s, [{ pid: 11, start: 1 }, { pid: 10, start: 5 }]).holder.id, 'h-1')
    assert.equal(coverOf(s, [{ pid: 31, start: 1 }, { pid: 30, start: 7 }]).via, 'owner')
    assert.equal(coverOf(s, [{ pid: 10, start: 9 }]), null, 'a pid that was reused is not the holder')
    assert.equal(coverOf(s, [{ pid: 40, start: 1 }]), null)
})

await check('the ancestry a cover is read from runs from the process up, and stops before init', () => {
    const table = { 50: { pid: 50, ppid: 40, start: 5 }, 40: { pid: 40, ppid: 1, start: 4 } }
    assert.deepEqual(chainOf({ identity: (pid) => table[pid] ?? null }, 50), [{ pid: 50, start: 5 }, { pid: 40, start: 4 }])
})

await check('the alarm: only a ticket that could be issued, waited past the limit, with no waiter looking', () => {
    const cfg = config({ size: 4, reserve: 0 })
    const s = emptyState()
    ticket(s, 'test', 2, { since: T0 - 60_000 })
    const ctx = reading(cfg, s)
    assert.match(alarmOf(s, ctx, { quietMs: 45_000, staleMs: 30_000 }), /^ALARM ticket t-1 .* could be issued 2 token/)
    assert.equal(alarmOf(s, ctx, { quietMs: 500, staleMs: 30_000 }), null, 'a waiter looked a moment ago: it is being served')
    const young = emptyState()
    ticket(young, 'test', 2, { since: T0 - 5_000 })
    assert.equal(alarmOf(young, reading(cfg, young), { quietMs: Infinity, staleMs: 30_000 }), null)
    // The false alarm this replaces: a pool of 30 with 22 free and a ticket waiting a minute, while the
    // capacity is 8 and all 8 are held. Nothing could be issued, so nothing is wrong.
    const full = emptyState()
    holder(full, 'test', 8)
    ticket(full, 'test', 2, { since: T0 - 60_000 })
    assert.equal(alarmOf(full, reading(config(), full, { load1: 60 }), { quietMs: Infinity, staleMs: 30_000 }), null)
})

/** A seeded generator, so a failing simulation is the same simulation next time. */
function random(seed) {
    let a = seed >>> 0
    return () => {
        a = (a + 0x6d2b79f5) >>> 0
        let t = a
        t = Math.imul(t ^ (t >>> 15), t | 1)
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61)
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296
    }
}

/**
 * The queue against a made-up host for `steps` seconds: holders finish after random lengths, tickets of
 * every class arrive at random widths, the load swings the capacity between the floor and the pool.
 * After every advance the invariants are checked; when arrivals stop, every ticket must be served.
 */
function simulate({ seed, steps, arrive, classes, size = 30, whole = 0, load = (r) => r() * 60, span = (r) => 1 + Math.floor(r() * 120) }) {
    const r = random(seed)
    const cfg = config({ size, ageS: 300 })
    const s = emptyState()
    const ends = new Map()
    const asked = new Map()
    let now = T0
    let served = 0
    let longest = 0
    let load1 = load(r)
    for (let step = 0; step < steps * 4; step++) {
        now += 1000
        if (step % 30 === 0) load1 = load(r)
        const dead = new Set([...ends].filter(([, end]) => end <= now).map(([pid]) => pid))
        for (const pid of dead) ends.delete(pid)
        if (step < steps && r() < arrive) {
            const roll = r()
            let acc = 0
            const cls = classes.find(([, p]) => (acc += p) >= roll)?.[0] ?? 'test'
            const isWhole = r() < whole
            const want = isWhole ? 1 + Math.floor(r() * 8) : r() < 0.5 ? 1 : 1 + Math.floor(r() * 16)
            const t = ticket(s, cls, want, { since: now, whole: isWhole })
            asked.set(t.id, now)
        }
        const ctx = reading(cfg, s, { now, load1, dead })
        reap(s, ctx.alive)
        const grants = schedule(s, ctx)
        for (const g of grants) {
            assert.ok(g.granted >= 1 && g.granted <= g.ticket.want, `a grant of ${g.granted} for a want of ${g.ticket.want}`)
            if (g.ticket.whole) assert.equal(g.granted, wantOf(g.ticket, ctx.lim), 'a whole-width ticket issued part of its width')
            assert.ok(g.heldBefore + g.granted <= ctx.capacity, `held ${g.heldBefore} + ${g.granted} past capacity ${ctx.capacity}`)
            if (g.ticket.class === 'build') assert.ok(g.granted <= ctx.lim.buildMax, 'a build grant past the build limit')
            ends.set(g.ticket.pid, now + span(r) * 1000)
            served += 1
            longest = Math.max(longest, now - asked.get(g.ticket.id))
        }
        // A pass that issued anything left the classes within their limits: issuing never goes past them,
        // only a capacity that fell afterwards can leave more held than it would issue now.
        if (grants.some((g) => g.ticket.class !== 'funnel')) {
            assert.ok(heldOf(s, (h) => h.class !== 'funnel') <= ctx.lim.nonFunnel, 'the other classes past their limit')
        }
        if (grants.length > 0) assert.ok(heldOf(s) <= ctx.capacity, 'the pool past its capacity')
        if (s.queue.length > 0) {
            // The head is the first ticket that does not stand aside; it has no room for what it is issued.
            const t = orderOf(s, ctx)
                .map(({ t: x }) => x)
                .find((x) => !standsAside(x, ctx.lim))
            if (t) {
                const { room } = roomOf(t.class, s, ctx)
                assert.ok(t.whole ? room < wantOf(t, ctx.lim) : room < 1, `the head ${t.id} has room and was not served`)
            }
        }
        if (step >= steps && s.queue.length === 0) return { served, asked: asked.size, longest, left: 0 }
    }
    return { served, asked: asked.size, longest, left: s.queue.length }
}

await check('liveness: under random load and every class, every ticket is served, and the head never sits on room', () => {
    for (const seed of [1, 2, 3, 4, 5]) {
        const out = simulate({ seed, steps: 1500, arrive: 0.25, classes: [['funnel', 0.15], ['build', 0.25], ['test', 0.5], ['batch', 0.1]] })
        assert.equal(out.left, 0, `seed ${seed}: ${out.left} ticket(s) never served`)
        assert.equal(out.served, out.asked)
    }
})

await check('liveness with whole-width tickets among them: each is issued its whole width, and every ticket is served', () => {
    for (const seed of [6, 7, 8, 9, 10]) {
        const out = simulate({ seed, steps: 1500, arrive: 0.25, whole: 0.2, classes: [['funnel', 0.15], ['build', 0.25], ['test', 0.5], ['batch', 0.1]] })
        assert.equal(out.left, 0, `seed ${seed}: ${out.left} ticket(s) never served`)
        assert.equal(out.served, out.asked)
    }
})

await check('whole width: a ticket the capacity can carry holds the head while the room is short of its width', () => {
    const cfg = config({ size: 10, reserve: 0 })
    const s = emptyState()
    holder(s, 'test', 4)
    const w = ticket(s, 'test', 8, { whole: true })
    const ctx = reading(cfg, s)
    assert.equal(standsAside(w, ctx.lim), false)
    assert.equal(schedule(s, ctx).length, 0, 'six free tokens are not issued as part of a width of eight')
    assert.equal(s.queue[0].id, w.id)
    assert.match(statusOf(s, ctx, cfg), /t-2 waits for its whole width of 8 \(room for 6\)/)
})

await check('whole width: while it holds the head, the tickets behind it are issued nothing, the small ones too', () => {
    const cfg = config({ size: 10, reserve: 0 })
    const s = emptyState()
    holder(s, 'test', 4)
    ticket(s, 'test', 8, { whole: true })
    const small = ticket(s, 'test', 1)
    assert.equal(schedule(s, reading(cfg, s)).length, 0)
    assert.ok(s.queue.some((t) => t.id === small.id), 'the one-token ticket behind it is still waiting')
})

await check('whole width: once the room holds it, it is issued its whole width at once, then the queue goes on', () => {
    const cfg = config({ size: 10, reserve: 0 })
    const s = emptyState()
    const h = holder(s, 'test', 4)
    const w = ticket(s, 'test', 8, { whole: true })
    const small = ticket(s, 'test', 4)
    schedule(s, reading(cfg, s))
    reap(s, (pid) => pid !== h.pid)
    assert.equal(ids(schedule(s, reading(cfg, s))), `${w.id}:8 ${small.id}:2`)
})

await check('whole width: a width the capacity of the moment cannot carry stands aside, and the queue behind it is served', () => {
    // Capacity 8 under a load of 50 on a pool of 30; a whole width of 12 cannot be carried, so it does not
    // hold the queue. Once the load falls it is issued its twelve.
    const cfg = config({ size: 30, reserve: 0 })
    const s = emptyState()
    const w = ticket(s, 'test', 12, { whole: true })
    const small = ticket(s, 'test', 3)
    const busy = reading(cfg, s, { load1: 50 })
    assert.equal(busy.capacity, 8)
    assert.equal(standsAside(w, busy.lim), true)
    assert.equal(ids(schedule(s, busy)), `${small.id}:3`)
    assert.match(statusOf(s, busy, cfg), /standing aside until the capacity can carry them: t-1 \(whole width 12\)/)
    assert.equal(ids(schedule(s, reading(cfg, s, { load1: 0 }))), `${w.id}:12`)
})

await check('a holder past its time is named with its pid, lane, tokens and how long; a funnel one has six hours', () => {
    const cfg = config({ size: 10 })
    const s = emptyState()
    const slow = holder(s, 'test', 2, { grantedAt: T0 - 4 * 3_600_000 })
    holder(s, 'funnel', 3, { grantedAt: T0 - 4 * 3_600_000 })
    const seat = holder(s, 'funnel', 1, { grantedAt: T0 - 7 * 3_600_000 })
    holder(s, 'test', 1, { grantedAt: T0 - 600_000 })
    const ctx = reading(cfg, s)
    const long = longHoldersOf(s, ctx, cfg)
    assert.deepEqual(long.map((p) => p.pid), [seat.pid, slow.pid])
    assert.equal(
        longHolderAlarm(long[1]),
        `ALARM pid ${slow.pid} (lane test, class test) has held 2 token(s) for 4h00m, past the 3h00m a holder of its class is expected to take; it is alive, and the pool does not end it`,
    )
    assert.match(statusOf(s, ctx, cfg), new RegExp(`held past their time: pid ${seat.pid} \\(lane test, class funnel, 1 token\\(s\\), 7h00m\\), pid ${slow.pid} `))
})

await check('liveness: a merge seat that asks for more than the whole capacity, without end, does not starve a test ticket', () => {
    // Three funnel tickets a second, each holding a token for three seconds: nine cores of demand on a
    // capacity of eight, for as long as the simulation runs. The test ticket ranks below every one of them
    // until it has aged to build; then it is ahead of every funnel ticket that came after it, by arrival,
    // whenever the funnel class holds its share.
    const cfg = config({ size: 8, ageS: 300 })
    const s = emptyState()
    const ends = new Map()
    let now = T0
    const victim = ticket(s, 'test', 4, { since: now })
    let servedAt = null
    for (let step = 0; step < 1500 && servedAt === null; step++) {
        now += 1000
        for (let i = 0; i < 3; i++) ticket(s, 'funnel', 1, { since: now })
        const dead = new Set([...ends].filter(([, end]) => end <= now).map(([pid]) => pid))
        for (const pid of dead) ends.delete(pid)
        const ctx = reading(cfg, s, { now, dead })
        reap(s, ctx.alive)
        for (const g of schedule(s, ctx)) {
            ends.set(g.ticket.pid, now + 3000)
            if (g.ticket.id === victim.id) servedAt = now
        }
    }
    assert.ok(servedAt !== null, 'the test ticket was never served')
    assert.ok(servedAt - T0 <= 2 * 300_000 + 60_000, `the test ticket waited ${(servedAt - T0) / 1000} s, past two aging steps`)
})

await check('the store: a commit is whole or lost, two writers of one number cannot both win, a bad file is passed', () => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'token-pool-store-'))
    try {
        const store = new Store(dir)
        const first = store.latest()
        assert.equal(first.top, 0)
        assert.equal(store.commit(first.top, { ...emptyState(), nextId: 2 }), true)
        assert.equal(store.commit(first.top, { ...emptyState(), nextId: 3 }), false, 'the second writer of number 1 lost')
        assert.equal(store.latest().state.nextId, 2)
        fs.writeFileSync(store.file(2), '{ not json')
        const read = store.latest()
        assert.equal(read.base, 1)
        assert.equal(read.top, 2)
        assert.equal(read.problems.length, 1)
        assert.equal(store.commit(read.top, { ...emptyState(), nextId: 4 }), true, 'the next commit follows the newest number')
        assert.equal(store.latest().state.nextId, 4)
        fs.writeFileSync(store.file(9), JSON.stringify({ ...emptyState(), format: 99 }))
        assert.throws(() => store.latest(), UsageError, 'a state of a newer format is refused, not misread')
    } finally {
        fs.rmSync(dir, { recursive: true, force: true })
    }
})

// --- part two: the pool through host-tokens.sh ------------------------------------------------------

const linux = process.platform === 'linux' && fs.existsSync('/proc/self/stat')
const children = new Set()
const roots = []

function poolDir() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'token-pool-test-'))
    roots.push(dir)
    return dir
}

/** The environment of one request: a pool of its own, an idle machine, a short wait and a short poll. */
function envOf(dir, over = {}) {
    const env = { ...process.env }
    for (const name of Object.keys(env)) if (name.startsWith('CAMEL_TOKEN') || name === 'CAMEL_LANE' || name === 'CAMEL_LEASE_SILENCE_S') delete env[name]
    delete env.CAMEL_CASE_READY_FD
    return {
        ...env,
        CAMEL_TOKEN_DIR: path.join(dir, 'pool'),
        CAMEL_TOKENS: '3',
        CAMEL_TOKEN_LOAD_NOW: '0',
        CAMEL_TOKEN_WAIT_S: '5',
        CAMEL_TOKEN_POLL_MS: '100',
        CAMEL_TOKEN_FUNNEL_RESERVE: '0',
        CAMEL_LANE: 'selftest',
        CAMEL_HOST_HOME: path.join(dir, 'home'),
        ...over,
    }
}

/** Run `host-tokens.sh ARGS` to its end. */
function tool(args, env, { cwd = os.tmpdir(), input, stdio } = {}) {
    return new Promise((resolve) => {
        const child = spawn('bash', [TOOL, ...args], { env, cwd, stdio: stdio ?? ['pipe', 'pipe', 'pipe'] })
        children.add(child)
        let stdout = ''
        let stderr = ''
        child.stdout?.on('data', (d) => (stdout += d))
        child.stderr?.on('data', (d) => (stderr += d))
        if (input !== undefined) child.stdin.end(input)
        else child.stdin?.end()
        child.on('close', (code, signal) => {
            children.delete(child)
            resolve({ code, signal, stdout, stderr })
        })
    })
}

/** Start `host-tokens.sh ARGS` and leave it running; its pid is the holder once it has its tokens. */
function begin(args, env, { cwd = os.tmpdir(), detached = false } = {}) {
    const child = spawn('bash', [TOOL, ...args], { env, cwd, stdio: ['pipe', 'pipe', 'pipe'], detached })
    children.add(child)
    child.out = ''
    child.err = ''
    child.stdout.on('data', (d) => (child.out += d))
    child.stderr.on('data', (d) => (child.err += d))
    child.done = new Promise((resolve) => child.on('close', (code, signal) => (children.delete(child), resolve({ code, signal }))))
    return child
}

const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms))

async function until(probe, ms = 8000, what = 'the condition') {
    const end = Date.now() + ms
    let last
    while (Date.now() < end) {
        last = await probe()
        if (last) return last
        await pause(50)
    }
    throw new Error(`${what} did not come within ${ms} ms`)
}

async function show(env) {
    const r = await tool(['show'], env)
    const census = /^free=(\d+) held=(\d+) peak=(\d+)$/m.exec(r.stdout)
    return {
        text: r.stdout,
        code: r.code,
        free: census ? Number(census[1]) : NaN,
        held: census ? Number(census[2]) : NaN,
        peak: census ? Number(census[3]) : NaN,
        tickets: [...r.stdout.matchAll(/^ {2}ticket (\S+) class=(\S+) effective=(\S+) waited=(\d+)s/gm)].map((m) => m[1]),
        alarm: /^alarm: (.*)$/m.exec(r.stdout)?.[1] ?? '',
        status: /^status: (.*)$/m.exec(r.stdout)?.[1] ?? '',
    }
}
/** The pool as this process reads it: the same advance `show` makes, without starting a process. */
function peek(env) {
    const r = new Pool(readConfig(env), systemFor(env)).transact()
    return { held: heldOf(r.state) + r.ctx.legacy, tickets: r.state.queue.length }
}
const heldIs = (env, n) => until(() => peek(env).held === n, 8000, `held=${n}`)
const ticketsAre = (env, n) => until(() => peek(env).tickets === n, 8000, `${n} ticket(s) queued`)

/** A lease on stdin/stdout, asked one line at a time. */
function leaseOf(env, opts = {}) {
    const child = begin(['lease'], env, opts)
    const answers = []
    const waiting = []
    let buffer = ''
    child.stdout.on('data', (d) => {
        buffer += d
        let at
        while ((at = buffer.indexOf('\n')) >= 0) {
            const line = buffer.slice(0, at)
            buffer = buffer.slice(at + 1)
            const w = waiting.shift()
            if (w) w(line)
            else answers.push(line)
        }
    })
    const next = (ms = 8000) =>
        answers.length > 0
            ? Promise.resolve(answers.shift())
            : new Promise((resolve, reject) => {
                  const t = setTimeout(() => reject(new Error(`the lease did not answer within ${ms} ms (stderr: ${child.err.trim()})`)), ms)
                  waiting.push((line) => (clearTimeout(t), resolve(line)))
              })
    return {
        child,
        next,
        ask: async (line, ms) => {
            child.stdin.write(line + '\n')
            return next(ms)
        },
    }
}

function kill(child, signal = 'SIGKILL') {
    try {
        child.kill(signal)
    } catch {
        // gone
    }
}

if (!linux) {
    console.log('skip  the pool through host-tokens.sh: this is not Linux (the pool reads /proc); part one has run')
} else {
    await check('a fresh pool: its size, nothing held, no alarm, and the census line other tools read', async () => {
        const env = envOf(poolDir())
        const s = await show(env)
        assert.equal(s.code, 0)
        assert.match(s.text, /^pool: \S+ size=3 lane=selftest /m)
        assert.match(s.text, /^capacity: 3 of 3 cores /m)
        assert.match(s.text, /^funnel holders: 0 of share 1 /m)
        assert.equal(s.alarm, 'none')
        assert.match(s.text, /^free=3 held=0 peak=0$/m)
    })

    await check('a width above the pool is cut to the pool, and the cut is said on stderr', async () => {
        const r = await tool(['take', '4'], envOf(poolDir()))
        assert.equal(r.code, 0)
        assert.match(r.stderr, /\[tokens\] width 4 > pool 3: using 3/)
        assert.match(r.stdout, /took 3 of 3 tokens/)
    })

    await check('run holds its tokens while the command runs -- across the exec -- and gives them back when it ends', async () => {
        const env = envOf(poolDir())
        const r = await tool(['run', '2', '--', 'bash', '-c', 'echo "held=$CAMEL_TOKENS_HELD"; bash "$0" show', TOOL], env)
        assert.equal(r.code, 0)
        assert.match(r.stdout, /^held=2$/m)
        assert.match(r.stdout, /^free=1 held=2 peak=2$/m)
        assert.equal((await show(env)).held, 0)
    })

    await check('the command\'s own exit code comes back through run', async () => {
        const r = await tool(['run', '1', '--', 'sh', '-c', 'exit 7'], envOf(poolDir()))
        assert.equal(r.code, 7)
    })

    await check('a holder killed with SIGKILL gives its tokens back at the next reading, and the log says who', async () => {
        const dir = poolDir()
        const env = envOf(dir)
        const h = begin(['run', '3', '--', 'sleep', '30'], env)
        await heldIs(env, 3)
        kill(h)
        await h.done
        assert.equal((await show(env)).held, 0)
        assert.match(fs.readFileSync(path.join(dir, 'pool', 'issue.log'), 'utf8'), new RegExp(`reap holder t-\\d+ pid=${h.pid} tokens=3`))
    })

    await check('take-up-to runs at what it got, says so, and hands the width to the command', async () => {
        const env = envOf(poolDir())
        const h = begin(['run', '2', '--', 'sleep', '30'], env)
        await heldIs(env, 2)
        const r = await tool(['take-up-to', '3', '--', 'sh', '-c', 'echo "w=$CAMEL_TOKENS_HELD c=$CMAKE_BUILD_PARALLEL_LEVEL"'], env)
        kill(h)
        assert.equal(r.code, 0)
        assert.match(r.stdout, /^host-tokens: running at 1 of 3 worker\(s\)/m)
        assert.match(r.stdout, /^HOST_BUILD_JOBS=1$/m)
        assert.match(r.stdout, /^w=1 c=1$/m)
    })

    await check('run-quiet writes one readiness byte, closes the descriptor, and runs the command covered at width one', async () => {
        const dir = poolDir()
        const ready = path.join(dir, 'ready')
        const r = await new Promise((resolve) => {
            const script = `CAMEL_CASE_READY_FD=7 bash "$1" run-quiet -- sh -c 'echo "c=$CAMEL_TOKENS_COVERED h=$CAMEL_TOKENS_HELD v=\${CAMEL_CASE_READY_FD:-unset}"; if [ -e /proc/$$/fd/7 ]; then echo fd7=open; else echo fd7=closed; fi' 7>"$2"`
            const child = spawn('bash', ['-c', script, '_', TOOL, ready], { env: envOf(dir) })
            let out = ''
            let err = ''
            child.stdout.on('data', (d) => (out += d))
            child.stderr.on('data', (d) => (err += d))
            child.on('close', (code) => resolve({ code, out, err }))
        })
        assert.equal(r.code, 0, r.err)
        assert.equal(r.err, '', 'run-quiet says nothing')
        assert.equal(fs.readFileSync(ready, 'utf8'), 'x')
        assert.match(r.out, /^c=1 h=1 v=unset\nfd7=closed$/m)
    })

    await check('a cover is checked, not believed: a claim with no holder takes its own token and says so', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKENS_COVERED: '1' })
        const r = await tool(['run-quiet', '--', 'bash', TOOL, 'show'], env)
        assert.equal(r.code, 0)
        assert.match(r.stderr, /COVERED was claimed and is not true/)
        assert.match(r.stdout, /^free=2 held=1 /m)
    })

    await check('a real cover is believed: a request below a holder takes nothing, even one wider than the pool', async () => {
        const env = envOf(poolDir())
        const r = await tool(['run', '1', '--', 'env', 'CAMEL_TOKENS_COVERED=1', 'bash', TOOL, 'run', '3', '--', 'bash', TOOL, 'show'], env)
        assert.equal(r.code, 0, r.stderr)
        assert.doesNotMatch(r.stderr, /not true/)
        assert.match(r.stdout, /^free=2 held=1 /m)
        const w = await tool(['run', '1', '--', 'env', 'CAMEL_TOKENS_COVERED=1', 'CAMEL_TOKENS_HELD=1', 'bash', TOOL, 'take-up-to', '3', '--', 'true'], env)
        assert.match(w.stdout, /^HOST_BUILD_JOBS=1$/m, 'take-up-to under a cover reports the cover\'s width')
    })

    await check('a wait that runs out is its own answer: exit 6, the line says so, and the ticket is gone', async () => {
        const env = envOf(poolDir())
        const h = begin(['run', '3', '--', 'sleep', '30'], env)
        await heldIs(env, 3)
        const r = await tool(['run', '1', '--', 'echo', 'ran'], { ...env, CAMEL_TOKEN_WAIT_S: '1' })
        const after = await show(env)
        kill(h)
        assert.equal(r.code, 6)
        assert.doesNotMatch(r.stdout, /ran/)
        assert.match(r.stderr, /^host-tokens: no 1 token\(s\) of 3 within 1 s/m)
        assert.match(r.stderr, /the pool is full \(3 of 3 held\); 1 ticket\(s\) wait/)
        assert.equal(after.tickets.length, 0)
    })

    await check('run-quiet whose wait runs out exits 6 too, before the readiness byte', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKENS: '1' })
        const h = begin(['run', '1', '--', 'sleep', '30'], env)
        await heldIs(env, 1)
        const r = await tool(['run-quiet', '--', 'echo', 'ran'], { ...env, CAMEL_TOKEN_WAIT_S: '1' })
        kill(h)
        assert.equal(r.code, 6)
        assert.equal(r.stdout, '')
    })

    await check('a waiter killed in the queue is passed over, and its ticket is taken back', async () => {
        const dir = poolDir()
        const env = envOf(dir, { CAMEL_TOKENS: '2', CAMEL_TOKEN_WAIT_S: '20' })
        const h = begin(['run', '2', '--', 'sleep', '30'], env)
        await heldIs(env, 2)
        const victim = begin(['run', '2', '--', 'true'], env)
        await ticketsAre(env, 1)
        const log = path.join(dir, 'served')
        const behind = begin(['run', '2', '--', 'sh', '-c', `echo B >> ${log}`], env)
        await ticketsAre(env, 2)
        kill(victim)
        await victim.done
        kill(h)
        const done = await behind.done
        assert.equal(done.code, 0)
        assert.equal(fs.readFileSync(log, 'utf8'), 'B\n')
        assert.equal((await show(env)).tickets.length, 0)
    })

    await check('twelve concurrent takers on a pool of three: never more than three at once, all of them served', async () => {
        const dir = poolDir()
        const env = envOf(dir, { CAMEL_TOKEN_WAIT_S: '20' })
        const log = path.join(dir, 'log')
        const runs = []
        for (let i = 0; i < 12; i++) {
            runs.push(tool(['run', '1', '--', 'sh', '-c', `echo "s $(date +%s%N)" >> ${log}; sleep 0.3; echo "e $(date +%s%N)" >> ${log}`], env))
        }
        const results = await Promise.all(runs)
        assert.deepEqual(results.map((r) => r.code), new Array(12).fill(0))
        const events = fs
            .readFileSync(log, 'utf8')
            .trim()
            .split('\n')
            .map((l) => l.split(' '))
            .map(([k, t]) => [BigInt(t), k === 's' ? 1 : -1])
            .sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : a[1] - b[1]))
        let open = 0
        let most = 0
        for (const [, d] of events) most = Math.max(most, (open += d))
        assert.ok(most <= 3, `${most} ran at once`)
        assert.ok(most >= 2, 'the pool ran them one at a time')
        assert.equal((await show(env)).held, 0)
    })

    await check('the merge seat first, end to end: a funnel waiter that arrived last is served before three test waiters', async () => {
        const dir = poolDir()
        const env = envOf(dir, { CAMEL_TOKENS: '2', CAMEL_TOKEN_WAIT_S: '20' })
        const log = path.join(dir, 'order')
        const h = begin(['run', '2', '--', 'sleep', '30'], env)
        await heldIs(env, 2)
        const waiters = []
        for (const name of ['t1', 't2', 't3']) {
            waiters.push(begin(['run', '2', '--', 'sh', '-c', `echo ${name} >> ${log}`], env))
            await ticketsAre(env, waiters.length)
        }
        waiters.push(begin(['run', '2', '--', 'sh', '-c', `echo F >> ${log}`], { ...env, CAMEL_TOKEN_CLASS: 'funnel' }))
        await ticketsAre(env, 4)
        kill(h)
        await Promise.all(waiters.map((w) => w.done))
        assert.equal(fs.readFileSync(log, 'utf8').trim().split('\n').join(' '), 'F t1 t2 t3')
    })

    await check('the lease: ready, hold, state, grow, drop, quit -- and everything back when it ends', async () => {
        const env = envOf(poolDir())
        const l = leaseOf(env)
        assert.equal(await l.next(), 'ready')
        assert.match(await l.ask('hold 2'), /^held 2 0 \d+$/)
        assert.equal(await l.ask('state'), 'state 2 1 0 1 3')
        assert.equal(await l.ask('grow 5'), 'held 3')
        assert.equal(await l.ask('drop 2'), 'held 1')
        l.child.stdin.write('quit\n')
        assert.equal((await l.child.done).code, 0)
        assert.equal((await show(env)).held, 0)
    })

    await check('a lease is served part of its width when that is what there is, and grows only while nobody waits', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKENS: '4', CAMEL_TOKEN_WAIT_S: '20' })
        const h = begin(['run', '2', '--', 'sleep', '30'], env)
        await heldIs(env, 2)
        const l = leaseOf(env)
        await l.next()
        assert.match(await l.ask('hold 4'), /^held 2 0 \d+$/, 'two of four, at once, rather than a wait for all four')
        const w = begin(['run', '1', '--', 'sleep', '1'], env)
        await ticketsAre(env, 1)
        assert.equal(await l.ask('grow 2'), 'held 2', 'no growth past a waiting ticket')
        assert.equal(await l.ask('state'), 'state 2 0 1 2 4')
        kill(h)
        await w.done
        assert.equal(await l.ask('grow 2'), 'held 4')
        l.child.stdin.end()
        await l.child.done
    })

    await check('a lease killed with SIGKILL gives every token back', async () => {
        const env = envOf(poolDir())
        const l = leaseOf(env)
        await l.next()
        await l.ask('hold 3')
        await heldIs(env, 3)
        kill(l.child)
        await l.child.done
        assert.equal((await show(env)).held, 0)
    })

    await check('a lease whose caller goes silent gives everything back and ends', async () => {
        const env = envOf(poolDir(), { CAMEL_LEASE_SILENCE_S: '1' })
        const l = leaseOf(env)
        await l.next()
        await l.ask('hold 2')
        const done = await Promise.race([l.child.done, pause(4000).then(() => null)])
        assert.ok(done, 'the lease is still running after three seconds of silence')
        assert.equal((await show(env)).held, 0)
    })

    await check('a lease whose caller goes away while it waits withdraws its ticket and ends', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKEN_WAIT_S: '30' })
        const h = begin(['run', '3', '--', 'sleep', '30'], env)
        await heldIs(env, 3)
        const l = leaseOf(env)
        await l.next()
        l.child.stdin.write('hold 1\n')
        await ticketsAre(env, 1)
        l.child.stdin.end()
        const done = await Promise.race([l.child.done, pause(4000).then(() => null)])
        kill(h)
        assert.ok(done, 'the lease kept waiting for a caller that is gone')
        assert.equal((await show(env)).tickets.length, 0)
    })

    await check('a lease covers what its owner starts, and a lease inside a cover takes nothing', async () => {
        const env = envOf(poolDir())
        const l = leaseOf(env)
        await l.next()
        await l.ask('hold 2')
        // This process started the lease, so this process's children are covered by it.
        const r = await tool(['run', '3', '--', 'bash', TOOL, 'show'], { ...env, CAMEL_TOKENS_COVERED: '1' })
        assert.doesNotMatch(r.stderr, /not true/)
        assert.match(r.stdout, /^free=1 held=2 /m)
        l.child.stdin.end()
        await l.child.done
        const inner = await tool(['run', '1', '--', 'bash', '-c', `printf 'hold\\nquit\\n' | CAMEL_TOKENS_COVERED=1 bash ${TOOL} lease`], env)
        assert.equal(inner.stdout.trim().split('\n').join('|'), 'ready|covered')
    })

    await check('two leases at once, from two trees: both are served, and the pool names each tree as its lane', async () => {
        const dir = poolDir()
        const env = envOf(dir, { CAMEL_TOKENS: '2' })
        delete env.CAMEL_LANE
        const a = path.join(dir, 'tree-a')
        const b = path.join(dir, 'tree-b')
        fs.mkdirSync(a)
        fs.mkdirSync(b)
        const la = leaseOf(env, { cwd: a })
        const lb = leaseOf(env, { cwd: b })
        await la.next()
        await lb.next()
        const [ha, hb] = await Promise.all([la.ask('hold 1'), lb.ask('hold 1')])
        assert.match(ha, /^held 1 /)
        assert.match(hb, /^held 1 /)
        const s = await tool(['show'], env, { cwd: a })
        assert.match(s.stdout, /^pool: \S+ size=2 lane=tree-a /m)
        assert.match(s.stdout, /record: \d+ tree-a /)
        assert.match(s.stdout, /record: \d+ tree-b /)
        la.child.stdin.end()
        lb.child.stdin.end()
        await Promise.all([la.child.done, lb.child.done])
    })

    await check('the incident, end to end: at the floor a test lease gets 4 of 8 at once, the next run follows the funnel run', async () => {
        const env = envOf(poolDir(), {
            CAMEL_TOKENS: '30',
            CAMEL_TOKEN_LOAD_NOW: '50',
            CAMEL_TOKEN_WAIT_S: '20',
            CAMEL_TOKEN_QUEUE_STALE_S: '1',
        })
        delete env.CAMEL_TOKEN_FUNNEL_RESERVE
        const seat = begin(['run', '4', '--', 'sleep', '30'], { ...env, CAMEL_TOKEN_CLASS: 'funnel' })
        await heldIs(env, 4)
        const l = leaseOf(env)
        await l.next()
        assert.match(await l.ask('hold 8'), /^held 4 0 \d+$/)
        const small = begin(['run', '2', '--', 'echo', 'served'], env)
        await ticketsAre(env, 1)
        await pause(1500)
        const s = await show(env)
        assert.match(s.text, /^capacity: 8 of 30 cores /m)
        assert.match(s.status, /floor of 8/)
        assert.equal(s.alarm, 'none', 'a capacity that is all held is a status, not an alarm')
        kill(seat)
        const done = await small.done
        assert.equal(done.code, 0)
        assert.match(small.out, /served/)
        l.child.stdin.end()
        await l.child.done
    })

    await check('whole width, end to end: at a capacity of 8 a lease that asks for 8 whole waits, then is issued all 8 at once', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKENS: '30', CAMEL_TOKEN_LOAD_NOW: '50', CAMEL_TOKEN_WAIT_S: '20' })
        const h = begin(['run', '3', '--', 'sleep', '30'], env)
        await heldIs(env, 3)
        const l = leaseOf({ ...env, CAMEL_TOKEN_WHOLE: '1' })
        await l.next()
        l.child.stdin.write('hold 8\n')
        await ticketsAre(env, 1)
        const small = begin(['run', '1', '--', 'echo', 'small'], env)
        await ticketsAre(env, 2)
        const s = await show(env)
        assert.match(s.text, /^capacity: 8 of 30 cores /m)
        assert.match(s.text, /^ {2}ticket t-\d+ class=test .* verb=hold whole$/m)
        assert.match(s.status, /waits for its whole width of 8 \(room for 5\), and the tickets behind it wait with it/)
        assert.equal(s.alarm, 'none')
        kill(h)
        assert.match(await l.next(), /^held 8 0 \d+$/, 'all eight at once, never five')
        assert.equal(peek(env).tickets, 1, 'the small run waits behind the whole width it arrived after')
        l.child.stdin.end()
        await l.child.done
        assert.equal((await small.done).code, 0)
        assert.match(small.out, /small/)
    })

    await check('a live process that has held tokens past its time is named in the status and the alarm, and left alone', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKEN_HOLD_ALARM_S: '1' })
        const h = begin(['run', '2', '--', 'sleep', '30'], env)
        await heldIs(env, 2)
        await pause(1500)
        const s = await show(env)
        const alive = Boolean(systemFor().identity(h.pid))
        kill(h)
        assert.match(s.status, new RegExp(`held past their time: pid ${h.pid} \\(lane selftest, class test, 2 token\\(s\\), \\d+ s\\)`))
        assert.match(s.alarm, new RegExp(`^ALARM pid ${h.pid} \\(lane selftest, class test\\) has held 2 token\\(s\\) for \\d+ s, past the 1 s`))
        assert.ok(alive, 'the pool does not end a holder it names')
    })

    await check('the alarm, end to end: a waiter stopped while its ticket could be served is named', async () => {
        const env = envOf(poolDir(), { CAMEL_TOKENS: '1', CAMEL_TOKEN_WAIT_S: '30', CAMEL_TOKEN_QUEUE_STALE_S: '1' })
        const h = begin(['run', '1', '--', 'sleep', '30'], env)
        await heldIs(env, 1)
        const w = begin(['run', '1', '--', 'true'], env, { detached: true })
        await ticketsAre(env, 1)
        process.kill(-w.pid, 'SIGSTOP')
        kill(h)
        await h.done
        await pause(2200)
        const s = await show(env)
        process.kill(-w.pid, 'SIGCONT')
        const done = await w.done
        assert.match(s.alarm, /^ALARM ticket t-\d+ .*stopped or wedged/)
        assert.equal(done.code, 0, 'the stopped waiter, once continued, finds its tokens issued')
    })

    await check('an earlier pool\'s lock files are counted until they are let go', async () => {
        const flock = spawnSync('bash', ['-c', 'command -v flock']).status === 0
        if (!flock) return
        const dir = poolDir()
        const env = envOf(dir, { CAMEL_TOKENS: '1' })
        fs.mkdirSync(path.join(dir, 'pool'), { recursive: true })
        // `-o`: the lock stays with the flock process, so killing it is the old holder letting go.
        const old = spawn('flock', ['-o', path.join(dir, 'pool', 'token-01.lock'), 'sleep', '30'])
        children.add(old)
        await until(() => legacyHeld(path.join(dir, 'pool')).length === 1, 4000, 'the old lock')
        const s = await show(env)
        assert.match(s.text, /^free=0 held=1 /m)
        assert.match(s.text, /^legacy: 1 token\(s\) held through an earlier pool's lock files/m)
        const r = await tool(['take', '1'], { ...env, CAMEL_TOKEN_WAIT_S: '1' })
        assert.equal(r.code, 6)
        kill(old)
        await heldIs(env, 0)
    })

    await check('the evidence: the peak marker, the issuance log with its capacity, the per-take report', async () => {
        const dir = poolDir()
        const report = path.join(dir, 'report')
        const env = envOf(dir, { CAMEL_TOKEN_REPORT: report })
        const r = await tool(['run', '3', '--', 'true'], env)
        assert.equal(r.code, 0)
        assert.ok(fs.existsSync(path.join(dir, 'pool', 'peak-3')))
        assert.match(fs.readFileSync(path.join(dir, 'pool', 'issue.log'), 'utf8'), /run want=3 granted=3 capacity=3 max=3 /)
        assert.match(fs.readFileSync(report, 'utf8'), /^\d+ \d+ 3\n$/)
        assert.equal((await show(env)).peak, 3)
    })

    await check('serve is no longer a thing to start, and install is camel-run.sh install', async () => {
        const env = envOf(poolDir())
        const s = await tool(['serve'], env)
        assert.equal(s.code, 0)
        assert.match(s.stderr, /no serve/)
        const i = await tool(['install'], env)
        assert.equal(i.code, 2)
        assert.match(i.stderr, /camel-run\.sh install/)
        const u = await tool(['frobnicate'], env)
        assert.equal(u.code, 2)
    })

}

for (const child of children) kill(child)
for (const dir of roots) fs.rmSync(dir, { recursive: true, force: true })

const seconds = (Date.now() - STARTED) / 1000
await check(`the self-test finishes within ${LIMIT_S} s whatever wait its environment names (it took ${seconds.toFixed(1)} s)`, () => {
    assert.ok(seconds <= LIMIT_S)
})
console.log(`selftest: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
