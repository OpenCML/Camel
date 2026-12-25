// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The binding table: which slot each child of the coordinator fills, and which lane it works.
//
// The coordinator's children are counted by slot, not all together: merge seats (counted apart),
// development slots (the standing shape; "full" is judged against these), the standing misc lane for
// chores, and a buffer that is not kept full. A child with no row counts as buffer. The table is
// the one place a lane is bound to a child: the coordinator writes it with `oversight_bind` and
// `oversight_unbind`, every call is a log entry, and the table is rebuilt from the log at load.
//
// Pure functions only, so the counting can be tested without the host.

export const SLOTS = ['merge', 'dev', 'misc', 'buffer']
// Rows the other side's own helpers register through the channel's routes. They are not children of
// the coordinator, so they are never matched against its children, never stale, and not part of the
// development slots.
export const EXTERNAL_SLOT = 'dm'

// Apply one log entry (`bind` or `unbind`) to the table, a Map from the agent as the coordinator
// named it (an id or a name) to its row. Binding the same agent again replaces its row.
export function applyEntry(table, entry) {
    if (entry.kind === 'bind') {
        table.set(entry.agent, { agent: entry.agent, slot: entry.slot, lane: entry.lane || null, worktree: entry.worktree || null, card: entry.card || null, at: entry.at })
    } else if (entry.kind === 'unbind') {
        table.delete(entry.agent)
    }
    return table
}

// A row names a child by its id or by its name.
const matches = (row, member) => row.agent === member.id || row.agent === member.name

// The stale rows whose child has been gone for a day. `missingSince` is the caller's memory of when each
// was first seen without its child; it starts empty with the process, so a restart, after which the
// children come back one by one, drops nothing.
export const STALE_ROW_HOURS = 24
export function expiredRows(stale, missingSince, now) {
    const names = new Set(stale.map((row) => row.agent))
    for (const name of [...missingSince.keys()]) if (!names.has(name)) missingSince.delete(name)
    for (const name of names) if (!missingSince.has(name)) missingSince.set(name, now)
    return stale.filter((row) => now - missingSince.get(row.agent) >= STALE_ROW_HOURS * 3_600_000)
}

// Put each child in its slot and report the rows that name no live child. `members` are
// `{ id, name, activity, ... }`; the result's `members` carry `slot`, `lane`, `worktree`, `card` as well,
// and `external` lists the rows of the other side's helpers.
export function classify(members, table) {
    const external = [...table.values()].filter((row) => row.slot === EXTERNAL_SLOT)
    const rows = [...table.values()].filter((row) => row.slot !== EXTERNAL_SLOT)
    const placed = members.map((member) => {
        const row = rows.find((r) => matches(r, member))
        return { ...member, bound: Boolean(row), slot: row ? row.slot : 'buffer', lane: row ? row.lane : null, worktree: row ? row.worktree : null, card: row ? row.card : null }
    })
    const stale = rows.filter((row) => !members.some((member) => matches(row, member)))
    const slots = {}
    for (const slot of SLOTS) {
        const inSlot = placed.filter((member) => member.slot === slot)
        slots[slot] = { running: inSlot.filter((member) => member.activity === 'running').length, total: inSlot.length }
    }
    // A child that runs with no binding row counts as buffer above, which reads as idle when the table is
    // stale; it is reported on its own so a panel can say there are lanes running that nothing is bound to.
    const unbound = { running: placed.filter((member) => !member.bound && member.activity === 'running').length, total: placed.filter((member) => !member.bound).length }
    return { members: placed, slots, stale, external, unbound }
}
