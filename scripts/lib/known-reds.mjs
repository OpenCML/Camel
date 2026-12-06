// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The red tables a merge reading is compared against, one per layer, and the rule that says which
 * table a red belongs to.
 *
 * A merge reads the fast and the slow entries of the plans its change selects (`--tier fast,slow`).
 * The fast entries are the layer the promotion measures, so their baseline is the newest promotion's
 * table (`*-promotion-<n>-reds.tsv` beside a record that names the develop sha it pushed -- that rule
 * lives in `scripts/merge-batch.mjs`, which is the only reader interested in a promotion's numbering).
 *
 * The slow entries are the layer the whole-tree daily reading measures, and the promotion's table has
 * no row for them: a slow red compared with it would read as new. Their baseline is the newest
 * `*-daily-all-*-reds.tsv` in the reports directory that has a record of the same name saying
 * `comparison.comparable` is true -- the record of a reading whose selection differed (a day that
 * included `perf/**`, say) says so, and its table has no standing here. The table counts only for the
 * plans this reading read: a row of another plan cannot excuse anything, and `planIdsOf` names the
 * plans so the filter can be applied to the table as well as to the run.
 *
 * A slow red with no such table is a new red, and the reason names the missing table: a merge is not
 * where "the all-layer reading has not run today" is decided, so it is refused and the reader is told
 * what to run, not passed quietly.
 */

import fs from 'node:fs'
import path from 'node:path'

const toSlashes = (text) => String(text).replace(/\\/g, '/').replace(/^\.\//, '')

/**
 * The names a red table holds, as keys a summary row can be looked up by. The promotion writes
 * `<plan id>\t<case>`; a table written by hand has `<case>\t<plan path>\t...`. A row is looked up
 * under both shapes, so either table answers.
 */
export function parseRedTable(text) {
    const keys = new Set()
    for (const raw of String(text).split(/\r?\n/)) {
        const line = raw.trimEnd()
        if (!line || line.startsWith('#')) continue
        const cells = line.split('\t')
        if (cells.length < 2) continue
        keys.add(`${cells[0]}\t${cells[1]}`)
        keys.add(`${cells[0]}\t${toSlashes(cells[1])}`)
    }
    return keys
}

/** The keys a summary row is looked up under: `<plan id>\t<case>`, and `<case>\t<plan file>`. */
export function redRowKeys(row) {
    return [`${row.plan}\t${row.test}`, `${row.test}\t${toSlashes(String(row.plan_path ?? ''))}`]
}

/** Whether a red of this run is one a table lists. */
export function isKnownRed(row, known) {
    return redRowKeys(row).some((key) => known.has(key))
}

/**
 * The newest all-layer daily table that can be compared with: its name, its text and its keys,
 * filtered to `planIds` when given. `{ missing }` says why there is none, in words the refusal uses.
 */
export function slowRedTable(tree, { planIds = null } = {}) {
    const dir = path.join(tree, 'internal', 'reports')
    let names = []
    try {
        names = fs.readdirSync(dir)
    } catch {
        return { missing: `there is no ${path.join('internal', 'reports')} in the tree` }
    }
    const found = []
    for (const name of names) {
        const table = /^(\d{4}-\d{2}-\d{2})-daily-all-([0-9a-f]+)-reds\.tsv$/.exec(name)
        if (!table) continue
        const record = `${table[1]}-daily-all-${table[2]}.record.json`
        if (!names.includes(record)) continue
        let text
        let doc
        try {
            text = fs.readFileSync(path.join(dir, name), 'utf8')
            doc = JSON.parse(fs.readFileSync(path.join(dir, record), 'utf8'))
        } catch {
            continue
        }
        if (!doc || !doc.comparison || doc.comparison.comparable !== true) continue
        found.push({ date: table[1], sha: table[2], name, text, record })
    }
    if (found.length === 0) {
        return { missing: 'no internal/reports/*-daily-all-*-reds.tsv sits beside a record whose comparison.comparable is true' }
    }
    found.sort((lhs, rhs) => (lhs.date === rhs.date ? lhs.sha.localeCompare(rhs.sha) : lhs.date.localeCompare(rhs.date)))
    const best = found[found.length - 1]
    const keys = parseRedTable(best.text)
    return {
        name: best.name,
        record: best.record,
        comparable: true,
        keys: planIds === null ? keys : new Set([...keys].filter((key) => planIds.has(key.split('\t')[0]))),
    }
}

/**
 * The tree's newest promotion red table: a `*-promotion-<n>-reds.tsv` in the reports directory beside a record
 * of the same number that names the develop sha it pushed (`pushed_develop_sha`). The merge seat's
 * own discovery (`newestRedTable` in `scripts/merge-batch.mjs`) also reads the `record/` branches,
 * because a promotion's table lives there until a merge lands it; a lane's reading runs in one tree,
 * and this is the table that tree holds -- the one its `.lane` record is later compared with.
 */
export function newestPromotionTable(tree) {
    const dir = path.join(tree, 'internal', 'reports')
    let names = []
    try {
        names = fs.readdirSync(dir)
    } catch {
        return null
    }
    let best = null
    for (const name of names) {
        const found = /^(\d{4}-\d{2}-\d{2})-promotion-(\d+)-reds\.tsv$/.exec(name)
        if (!found) continue
        const record = `${found[1]}-promotion-${found[2]}.record.json`
        if (!names.includes(record)) continue
        let doc
        try {
            doc = JSON.parse(fs.readFileSync(path.join(dir, record), 'utf8'))
        } catch {
            continue
        }
        if (!doc || typeof doc.pushed_develop_sha !== 'string' || !doc.pushed_develop_sha) continue
        const n = Number(found[2])
        if (best === null || n > best.n) best = { n, name, text: fs.readFileSync(path.join(dir, name), 'utf8') }
    }
    return best
}

/**
 * The plan ids of the plan files a reading read (paths relative to the tree, or absolute): the `id`
 * the plan declares, or its file name when it declares none -- the same fallback the runner records
 * a plan under. A target that is a directory names plans this cannot enumerate, so it returns null
 * and the caller filters nothing.
 */
export function planIdsOf(tree, plans) {
    const ids = new Set()
    for (const plan of plans) {
        const file = path.isAbsolute(plan) ? plan : path.join(tree, plan)
        let text
        try {
            text = fs.readFileSync(file, 'utf8')
        } catch {
            return null
        }
        const declared = /^\s*id\s*=\s*"([^"]+)"/m.exec(text)
        ids.add(declared ? declared[1] : path.basename(file, '.plan.toml'))
    }
    return ids
}

/**
 * A plan a reading names, as a path relative to a tree: a record keeps the path the run used, which
 * on the build host starts at that run's own checkout (`/home/<user>/<root>/<seat>/test/plans/...`).
 * Everything from `test/plans/` on is the same in both trees, and a name that carries no such part
 * is taken as it stands.
 */
export function planPathOf(recorded) {
    const slashed = String(recorded).replace(/\\/g, '/')
    const at = slashed.indexOf('test/plans/')
    return at >= 0 ? slashed.slice(at) : slashed
}

/**
 * The reading this repository holds of one commit, as the runner wrote it beside the record of what
 * it was read against: `<dir>/<sha>.lane` names the plans it read (`plans=`) and the cases it found
 * red (`red=`).
 *
 * A merge batch is made of trees that were read before they were merged, so a red one of those
 * readings found is not a red this merge made -- `merge-batch` judges with them. A reading taken with
 * the checkout dirty (`dirty=1`) is not a reading of that commit's tree, and its names are not
 * evidence about it: it answers nothing.
 */
export function readingOfCommit(dir, sha) {
    let text
    try {
        text = fs.readFileSync(path.join(dir, `${sha}.lane`), 'utf8')
    } catch {
        return null
    }
    const plans = []
    const reds = new Set()
    let dirty = false
    for (const raw of text.split(/\r?\n/)) {
        if (raw.startsWith('plans=')) plans.push(...raw.slice('plans='.length).split(',').filter(Boolean))
        else if (raw.startsWith('dirty=')) dirty = raw.slice('dirty='.length).trim() !== '0'
        else if (raw.startsWith('red=')) {
            const cells = raw.slice('red='.length).split('\t')
            if (cells.length >= 2 && cells[0] && cells[1]) reds.add(`${cells[0]}\t${cells[1]}`)
        }
    }
    if (dirty) return null
    return { name: `${sha}.lane`, plans, reds }
}

/**
 * The reds and the plan coverage of the readings this repository holds of `shas`, as one pair: every
 * red those readings found, and every plan they read. A commit with no record, or with a dirty one,
 * contributes neither -- it cannot excuse a red and it cannot claim to have read a plan.
 */
export function readingsOfCommits(dir, shas) {
    const reds = new Set()
    const plans = new Set()
    const names = []
    for (const sha of shas) {
        const one = readingOfCommit(dir, sha)
        if (!one) continue
        names.push(one.name)
        for (const key of one.reds) reds.add(key)
        for (const plan of one.plans) plans.add(planPathOf(plan))
    }
    return { reds, plans: [...plans], names }
}
/**
 * The reds a set of tables and readings does not list, split three ways. A row a reading wrote before
 * the runner stopped recording an intermittent case as such names the defect that made it fail on its
 * own: it is read and kept apart, and does not stop a batch. Nothing writes that marker now, so a
 * reading written today contributes none. Every other red outside the evidence is judged by the range
 * the evidence covers (`covered`, the plan ids some reading of the same parts actually read): a case
 * whose plan was read and not found red there is new, and a case whose plan no such reading read is
 * outside its range -- named apart, not called new, because a merge is not where a case that no
 * reading has covered is judged. `covered` omitted says no range was ever stated, and then every red
 * outside the evidence is new.
 */
export function splitReds(reds, { known, covered = null }) {
    const outside = reds.filter((row) => !isKnownRed(row, known))
    const intermittent = outside.filter((row) => typeof row.flaky === 'string' && row.flaky.length > 0)
    const rest = outside.filter((row) => !intermittent.includes(row))
    const gap = covered ? rest.filter((row) => !covered.has(String(row.plan))) : []
    const newReds = rest.filter((row) => !gap.includes(row)).map((row) => ({ plan: String(row.plan), case: String(row.test) }))
    return { intermittent, gap, newReds }
}
