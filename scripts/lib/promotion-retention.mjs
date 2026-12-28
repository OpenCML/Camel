// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The retention rule for promotion records, applied by the publish step itself instead of by whoever
 * remembers: a promotion's records are kept for the last two promotions -- the current one and the one
 * before it. The next promotion compares against the current one, and the one before it stays until the
 * current record has landed, so the tree always holds a comparison. The per-case times are on the record
 * branches, not here, so nothing in this tree reads an older set.
 *
 * A promotion may read one back end only, and its red table then says nothing about the others. A
 * reading of every back end is compared with the newest promotion that also read them all, so that
 * promotion is the second set kept, however many narrower ones were published after it.
 *
 * A promotion writes two files in the reports directory, both named `<date>-promotion-<n><suffix>`:
 * `-reds.tsv` (the red table the next promotion compares against) and `.record.json` (the record
 * itself). The per-case times are a reading rather than a record and are kept on the promotion's own
 * record branch, not in this tree; the table is what the comparisons read them from. One set is one
 * promotion, and the set older than those is removed whole: a red table left behind is a promotion the
 * reader can still count, which is what the rule exists to stop.
 *
 * `justPublished` is the number the publish that calls this took, and it counts as present even when
 * its files are not in this tree yet -- the publish commits the record on the measured tip and the
 * merge seat lands it later. So the two sets kept are <n> and <n-1>, and everything older goes: the
 * steady state is two sets, and a publish never deletes its own record.
 *
 * Files only: no git operation. The deletion is a tree change like any other and is carried by the
 * next commit. Nothing that is not a promotion record is touched: the dated reports of other runs
 * (`*-daily-all-*.record.json` and the like) and the directory's README stay.
 */
import fs from 'node:fs'
import path from 'node:path'

// The durations suffix is still here although this tree no longer holds such a file: a publish tree
// checked out before the times moved to the record branch can still carry one, and a table left behind
// is what the rule exists to remove -- it goes with the rest of its set.
const SET = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)(-durations\.tsv|-reds\.tsv|\.record\.json)$/
export const KEEP = 2

/** Whether a promotion's record says it read fewer than all back ends; a record that does not say is taken to have read them all. */
function readsSomeBackendsOnly(reportsDir, names) {
    const record = (names ?? []).find((name) => name.endsWith('.record.json'))
    if (!record) return false
    try {
        const read = JSON.parse(fs.readFileSync(path.join(reportsDir, record), 'utf8'))?.backends?.read
        return typeof read === 'string' && read.trim() !== '' && read.trim() !== 'all'
    } catch {
        return false
    }
}

/**
 * Removes every promotion's record set older than the kept ones (see above). Answers
 * `{ dropped, kept }`: the promotion numbers whose files were removed (ascending) and the numbers
 * the rule keeps (newest first). Running it twice changes nothing the second time -- the first run
 * leaves exactly the kept sets, and a set that is not there is not an error.
 */
export function dropOldPromotionRecords(reportsDir, justPublished, keep = KEEP) {
    let entries = []
    try {
        entries = fs.readdirSync(reportsDir, { withFileTypes: true })
    } catch (error) {
        if (error.code === 'ENOENT') return { dropped: [], kept: [] }
        throw error
    }
    const sets = new Map()
    for (const entry of entries) {
        if (!entry.isFile()) continue
        const match = SET.exec(entry.name)
        if (!match) continue
        const number = Number(match[1])
        if (!sets.has(number)) sets.set(number, [])
        sets.get(number).push(entry.name)
    }
    const numbers = new Set(sets.keys())
    if (Number.isInteger(justPublished)) numbers.add(justPublished)
    const newestFirst = [...numbers].sort((a, b) => b - a)
    const kept = newestFirst.slice(0, keep)
    const whole = newestFirst.find((number) => !readsSomeBackendsOnly(reportsDir, sets.get(number)))
    if (keep > 1 && whole !== undefined && !kept.includes(whole)) kept[kept.length - 1] = whole
    const dropped = []
    for (const number of newestFirst.filter((one) => !kept.includes(one)).sort((a, b) => a - b)) {
        const files = sets.get(number)
        if (!files) continue
        for (const name of files) fs.rmSync(path.join(reportsDir, name), { force: true })
        dropped.push(number)
    }
    return { dropped, kept }
}