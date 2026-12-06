// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The record of a plan run that says which tree it read: `<git common dir>/camel-read/<sha>.lane`,
 * written by the runner when a run ends on a clean checkout (`test/tools/run-tests.mjs`) and read by
 * the merge seat (`scripts/merge-batch.mjs`).
 *
 * The record sits beside the reading records the push hook asks for (`camel-read/<sha>`) in the same
 * `key=value` form, under a name the hook does not look at: it is a lane's reading of its own commit,
 * not a reading of an integration tip, and it carries no `new=` line because it was never compared
 * with a promotion's red table. What it holds is what a later reader needs to decide whether the
 * reading still speaks for a tree it is about to push:
 *
 *   commit=<sha>      the commit the run was made on
 *   tree=<sha>        that commit's tree; the reading speaks for every commit that has this tree
 *   mode=named|changed  plans named on the command line, or the plans `--changed` selected
 *   base=<ref>        what `--changed` compared with (empty for a named run)
 *   dirty=<n>         uncommitted paths when the run began; a reading of a tree that was not clean at the
 *                     start names no tree, and no reader uses it
 *   cases=whole|narrowed  `narrowed` when only some cases of the plans ran (`--changed`'s case list or
 *                     `--entry`): such a reading says nothing about the plans as a whole
 *   plans=<a,b>       the plan targets, relative to the repository root
 *   backends=<a,b>    the back ends the run was limited to; absent when every back end was read
 *   backends_read=<a,b>  the back ends that actually ran, by name (from the cases that expanded
 *                     over back ends): ll is not a name a reader can count, so the record says
 *                     the names, and ackends_covered=<n> says how many there were
 *   tier=<layer>      the layer the run read
 *   total=, pass=, fail=   the run's own summary numbers
 *   red=<plan>\t<case>\t<plan file>   one line per red of the fast layer
 */

import fs from 'node:fs'
import path from 'node:path'
import { newestPromotionTable, parseRedTable, planIdsOf, splitReds } from './known-reds.mjs'

export const LANE_RECORD_SUFFIX = '.lane'

const toSlashes = (text) => String(text).replace(/\\/g, '/').replace(/^\.\//, '').replace(/\/+$/, '')

/** The text of a record. `reds` rows carry `plan`, `test` and `plan_path` as a summary row does. */
export function formatLaneRecord(record) {
    const lines = [
        `commit=${record.commit}`,
        `tree=${record.tree}`,
        `mode=${record.mode}`,
        // Absent when there is no base to name: a root commit has no first parent, and an empty
        // `base=` reads like a base of the empty string rather than like "none".
        ...(record.base ? [`base=${record.base}`] : []),
        `dirty=${record.dirty}`,
        // The change a dirty run carried, by content: `dirty=` says how many paths, this says which change.
        // Two readings of one HEAD with different patches under them are not the same reading, and without
        // the hash the only thing left to compare is the count.
        ...(record.patch ? [`patch=${record.patch}`] : []),
        `cases=${record.cases}`,
        `plans=${record.plans.map(toSlashes).join(',')}`,
        ...(record.backends ? [`backends=${record.backends.join(',')}`] : []),
        // The names that actually ran, and how many. `backends=` keeps its old meaning (absent = every
        // back end), which an older record's reader reads without change; these two say the same thing
        // in a form that can be counted, so "every back end ran" and "the limit chose two of four" do
        // not read alike. Absent when the run expanded no case over back ends.
        ...(record.backendsRead ? [`backends_read=${record.backendsRead.join(',')}`] : []),
        ...(Number.isFinite(record.backendsCovered) ? [`backends_covered=${record.backendsCovered}`] : []),
        // The declared copies the run did not read because the back-end limit did not choose them.
        // Beside `backends=` because the two answer different questions: `backends=` says which back
        // ends ran, this says how many cases the reading is short of, and of which back ends -- a
        // reading that is short is not a reading that found nothing.
        ...(record.backEndsNotSelected
            ? [
                  `backends_not_selected=${record.backEndsNotSelected}`,
                  `backends_not_selected_names=${(record.backEndsNotSelectedNames || []).join(',')}`,
              ]
            : []),
        `tier=${record.tier}`,
        `total=${record.total}`,
        `pass=${record.pass}`,
        `fail=${record.fail}`,
        // What the reading is worth to a merge: the count of its reds the newest promotion does
        // not list, and the run that left it. A record without a zero there is not a reading a
        // merge may land on, and the pre-push hook asks for exactly that.
        ...(Number.isFinite(record.newReds) ? [`new=${record.newReds}`] : []),
        ...(record.run ? [`run=${record.run}`] : []),
    ]
    for (const red of record.reds) {
        const cell = (value) => String(value ?? '').replace(/[\t\r\n]+/g, ' ')
        lines.push(`red=${cell(red.plan)}\t${cell(red.test)}\t${cell(toSlashes(red.plan_path ?? ''))}`)
    }
    // Who owns each red the newest promotion does not list: `case`, the run it was read in, the lane
    // that owns it, and the files the lane changed. A merge may land on a reading that carries new
    // reds when every one of them has a line here; a red with no line is a red nobody has answered
    // for, and the merge is refused by name.
    for (const one of record.attributes ?? []) {
        const cell = (value) => String(value ?? '').replace(/[\t\r\n]+/g, ' ')
        lines.push(`attribute=${cell(one.case)}\t${cell(one.run) || record.run || ''}\t${cell(one.lane)}\t${cell(one.files)}`)
    }
    return `${lines.join('\n')}\n`
}

/** The record a text holds, or null when it lacks the lines a reader cannot do without. */
export function parseLaneRecord(text) {
    const out = { reds: [], attributes: [], backends: null, backendsRead: null, backendsCovered: null }
    for (const raw of String(text).split(/\r?\n/)) {
        const at = raw.indexOf('=')
        if (at <= 0) continue
        const key = raw.slice(0, at)
        const value = raw.slice(at + 1)
        if (key === 'red') {
            // A record written before the column was dropped carries a fourth cell; it is read and
            // kept, so an old reading's intermittent red still reads as one. Records written now
            // carry three cells and no such marker.
            const [plan = '', test = '', planPath = '', flaky = ''] = value.split('\t')
            out.reds.push(flaky ? { plan, test, plan_path: planPath, flaky } : { plan, test, plan_path: planPath })
        } else if (key === 'attribute') {
            const [name = '', run = '', lane = '', files = ''] = value.split('\t')
            out.attributes.push({ case: name, run, lane, files })
        } else if (key === 'plans') out.plans = value.split(',').filter(Boolean)
        else if (key === 'backends') out.backends = value.split(',').filter(Boolean)
        else if (key === 'backends_read') out.backendsRead = value.split(',').filter(Boolean)
        else if (key === 'backends_covered') out.backendsCovered = Number(value)
        else out[key] = value
    }
    if (!out.commit || !out.tree || !out.plans || !out.tier || !out.cases) return null
    return out
}

export function laneRecordPath(commonDir, commit) {
    return path.join(commonDir, 'camel-read', `${commit}${LANE_RECORD_SUFFIX}`)
}

/**
 * Which of a record's new reds have no `attribute=` line. A key is `<plan>\t<case>` as the promotion
 * table names it, or `<plan>/<case>`; an attribution names the case as `<plan>/<case>`.
 * Returns `{ covered, missing }`, both in the keys given.
 */
export function attributeGap(keys, attributes) {
    const have = new Set((attributes ?? []).map((one) => String(one.case ?? '').trim()).filter(Boolean))
    const missing = []
    const covered = []
    for (const key of keys) {
        const plain = String(key).replace('\t', '/')
        if (have.has(plain) || have.has(String(key))) covered.push(key)
        else missing.push(key)
    }
    return { covered, missing }
}

export function writeLaneRecord(commonDir, record) {
    const file = laneRecordPath(commonDir, record.commit)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, formatLaneRecord(record))
    return file
}

export function readLaneRecord(commonDir, commit) {
    try {
        return parseLaneRecord(fs.readFileSync(laneRecordPath(commonDir, commit), 'utf8'))
    } catch {
        return null
    }
}

/**
 * Which of a reading's reds the newest promotion does not list: the question the record writer answers
 * as `new=` and the push check asks again before it demands an attribution for each one. It is one
 * function because two answers to it drift: the check asked every `red=` line, so a record whose
 * `new=` counted only the unlisted ones was refused for the listed ones it had already accounted for.
 * `null` when the tree holds no promotion table -- then nothing can be compared and the caller treats
 * every red as unlisted, which is the direction that refuses rather than passes.
 */
export function newRedsOf(reds, { repo, plans = [] }) {
    const table = newestPromotionTable(repo)
    if (!table) return null
    const known = parseRedTable(table.text)
    const covered = plans.length > 0 ? planIdsOf(repo, plans) : null
    const { newReds } = splitReds(reds, { known, covered })
    return { table, newReds }
}

/** Whether a plan a reader needs is read by one of the targets a run named (the target itself, or a directory above it). */
function planRead(have, need) {
    const want = toSlashes(need)
    return have.some((one) => {
        const target = toSlashes(one)
        return want === target || want.startsWith(`${target}/`)
    })
}

/**
 * Whether a lane's own reading covers what a merge would read: every plan the merge's selection
 * names, on the layers the merge reads (`tier`, `fast,slow` since a merge reads both), whole, on
 * every back end the merge reads. `plans` and `backends` are the merge's own answers
 * (`--changed --list`, `--changed --list-backends`; a null `backends` is "every back end").
 * Returns `{ ok: true }` or `{ ok: false, why }`.
 */
export function laneReadingCovers(record, { plans, backends, tier = 'fast' }) {
    if (record.tier !== tier) return { ok: false, why: `it read the ${record.tier} layer, the merge reads ${tier}` }
    if (record.dirty !== '0') return { ok: false, why: `its checkout was not clean when the run began (dirty=${record.dirty})` }
    if (record.cases !== 'whole') return { ok: false, why: 'it ran only some cases of its plans (a --changed case list or --entry)' }
    const missing = plans.filter((plan) => !planRead(record.plans, plan))
    if (missing.length > 0) return { ok: false, why: `it did not read ${missing.join(', ')}` }
    if (record.backends !== null) {
        if (backends === null) return { ok: false, why: `it read the back ends ${record.backends.join(', ')}, the merge reads every one` }
        const short = backends.filter((name) => !record.backends.includes(name))
        if (short.length > 0) return { ok: false, why: `it did not read the back end(s) ${short.join(', ')}` }
    }
    return { ok: true }
}
