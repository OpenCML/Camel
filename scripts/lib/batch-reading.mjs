// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading a merge batch leaves for the promotion to reuse: which file it is, what makes it usable,
 * and what it says when the runner's own `summary.json` is not beside it.
 *
 * The merge seat writes `<git common dir>/camel-read/<sha>.lane` with `scripts/own-reading.mjs` (a bare
 * `<sha>` is an older record and is read too). "The whole layer" is `cases=whole`; `scope=whole` is the
 * older name of the same fact. A reading is usable when its reds are all answered for: `new=0`, or
 * every `red=` line has an `attribute=` line naming the lane that owns it -- the same rule the push
 * applies to a merge and the develop layer applies to a promotion.
 *
 * The `.summary.json` beside the record is the runner's own file. A merge seat that kept only the
 * record loses the per-case pass rows, and the record's own `total=`/`pass=`/`fail=` are then the
 * reading's numbers; `recordReading()` returns exactly what stands in for that file.
 */
import fs from 'node:fs'
import path from 'node:path'

/** How far back along the first parent a promotion looks for a reading. */
export const BATCH_WALK = 50

/** Whether a record's reds are all answered for: `new=0`, or every `red=` line has an `attribute=` line. */
export function recordStands(lines) {
    const field = (key) => {
        const one = lines.find((entry) => entry.startsWith(`${key}=`))
        return one === undefined ? '' : one.slice(key.length + 1).trim()
    }
    const fresh = field('new')
    if (fresh === '0') return true
    if (!/^\d+$/.test(fresh)) return false
    const attributes = lines
        .filter((entry) => entry.startsWith('attribute='))
        .map((entry) => entry.slice('attribute='.length).split('\t')[0].trim())
    return lines
        .filter((entry) => entry.startsWith('red='))
        .every((entry) => {
            const [plan = '', test = ''] = entry.slice('red='.length).split('\t')
            return attributes.includes(`${plan}/${test}`)
        })
}

/** A record's lines, from `<sha>.lane` or (older) a bare `<sha>`. Null when there is neither. */
export function batchRecordLines(readDir, sha) {
    for (const name of [`${sha}.lane`, sha]) {
        try {
            return fs.readFileSync(path.join(readDir, name), 'utf8').split(/\r?\n/)
        } catch {
            /* the next name, and then no record */
        }
    }
    return null
}

/** The numbers and rows a record carries, for a run that kept no `summary.json`. */
export function recordReading(lines) {
    const field = (key) => {
        const one = lines.find((entry) => entry.startsWith(`${key}=`))
        return one === undefined ? '' : one.slice(key.length + 1).trim()
    }
    const number = (key) => (/^\d+$/.test(field(key)) ? Number(field(key)) : null)
    const reds = lines
        .filter((entry) => entry.startsWith('red='))
        .map((entry) => {
            const [plan = '', test = '', planPath = ''] = entry.slice('red='.length).split('\t')
            return { plan, test, plan_path: planPath, status: 'fail', tier: field('tier') }
        })
    return {
        tier: field('tier') || null,
        rows: reds,
        totals: { total: number('total'), pass: number('pass'), fail: number('fail') },
    }
}

/**
 * The newest reading on the first-parent chain from `tip` (at most `walk` commits), as
 * `{ sha, summary, record, backends, attributes }`. `summary` is null when the runner's file is not
 * beside the record. A record that is not of the whole layer stops the walk as `{ selected: sha }`:
 * a reading of the plans a batch touched says nothing about the rest of the layer. Null when there is
 * no record at all.
 */
export function findBatchReading(readDir, chain, walk = BATCH_WALK) {
    for (const sha of chain.slice(0, walk)) {
        const record = batchRecordLines(readDir, sha)
        if (!record) continue
        const whole = record.includes('cases=whole') || record.includes('scope=whole')
        if (whole && recordStands(record)) {
            const summary = path.join(readDir, `${sha}.summary.json`)
            const line = record.find((entry) => entry.startsWith('backends='))
            const attributes = record
                .filter((entry) => entry.startsWith('attribute='))
                .map((entry) => entry.slice('attribute='.length).split('\t')[0].trim())
                .filter(Boolean)
            return {
                sha,
                summary: fs.existsSync(summary) ? summary : null,
                record: recordReading(record),
                backends: line ? line.slice('backends='.length).split(',').filter(Boolean) : null,
                attributes,
            }
        }
        return { selected: sha }
    }
    return null
}