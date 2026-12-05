// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The retention rule for promotion records, applied by the publish step itself instead of by whoever
 * remembers: a promotion's records are kept for the last three promotions -- the current one and the
 * two before it. The previous one is the next one's comparison, and the timeout-bound script reads
 * the per-case times of exactly these three; the ones before that are already out of date.
 *
 * A promotion writes three files in the reports directory, all named `<date>-promotion-<n><suffix>`:
 * `-durations.tsv` (每例时间, read by the timeout-bound script's last-three reading), `-reds.tsv`
 * (the red table the next promotion compares against) and `.record.json` (the record itself). One set
 * is one promotion, and the set older than those is removed whole: a durations table left behind is a
 * promotion the reader can still count, which is what the rule exists to stop.
 *
 * `justPublished` is the number the publish that calls this took, and it counts as present even when
 * its files are not in this tree yet -- the publish commits the record on the measured tip and the
 * merge seat lands it later. So the three sets kept are <n>, <n-1> and <n-2>, and everything older
 * goes: the steady state is three sets, and a publish never deletes its own record.
 *
 * Files only: no git operation. The deletion is a tree change like any other and is carried by the
 * next commit. Nothing that is not a promotion record is touched: the dated reports of other runs
 * (`*-daily-all-*.record.json` and the like) and the directory's README stay.
 */
import fs from 'node:fs'
import path from 'node:path'

const SET = /^\d{4}-\d{2}-\d{2}-promotion-(\d+)(-durations\.tsv|-reds\.tsv|\.record\.json)$/
const KEEP = 3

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
    const dropped = []
    for (const number of newestFirst.slice(keep).sort((a, b) => a - b)) {
        const files = sets.get(number)
        if (!files) continue
        for (const name of files) fs.rmSync(path.join(reportsDir, name), { force: true })
        dropped.push(number)
    }
    return { dropped, kept: newestFirst.slice(0, keep) }
}