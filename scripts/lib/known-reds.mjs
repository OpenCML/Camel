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
 *
 * The newest cards table (`*-promotion-reds-cards.tsv`) holds two kinds of row besides the cards. An
 * environment entry, `env-…`, names a shift in which the host carried more work than it has cores, and
 * the cases that went red by timing out under it: those cases are not a card's -- no one is fixing a
 * night of load -- so the entry holds them only for the window it names, and the window is a row of
 * the same table, `window<TAB>item<TAB>from<TAB>to<TAB>what it is`. A reading measured inside that
 * window has met the load and its reds are known; a reading measured after the window has met the reds
 * with the load gone, so the claim is detached and the red is new -- named as a new red, and the
 * sentence says which entry held it and what instant put it outside. A claim whose entry has no
 * window, and a window with no end, are refused rather than read as "always".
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

const isInstant = (text) => typeof text === 'string' && text.trim() !== '' && Number.isFinite(Date.parse(text))

/**
 * Which of the three states a red of a reading is in, given the tables it is compared with and, when
 * the cards table claims any red for an environment entry, the window that entry holds its cases for.
 *
 *   `known`    -- a table lists it, and either no environment entry claims it or the reading that
 *                 table came from was measured inside the claiming entry's window.
 *   `unknown`  -- no table lists it.
 *   `detached` -- a table lists it for an environment entry, and the reading was measured outside the
 *                 entry's window: the claim has come off and the red is as new as one no table names.
 *
 * `environment` is `{ windows, claims, measuredAt }`: the windows by item, the claims by
 * `<plan><TAB><case>`, and the instant the reading being judged was measured at. A claim whose entry
 * has no window, or a judgement asked for without an instant, is refused: a claim that cannot be
 * judged is not known, and "no end" is not "for ever".
 */
export function verdictOf(row, { known, environment = null }) {
    const key = redRowKeys(row).find((one) => known.has(one))
    if (key === undefined) return { state: 'unknown' }
    if (!environment) return { state: 'known', key }
    const item = environment.claims.get(key)
    if (!item) return { state: 'known', key }
    const window = environment.windows.get(item)
    if (!window) {
        throw new Error(
            `the cards table holds the red ${key.replace('\t', '/')} for the environment entry ${item}, and ${item} has no window in that table: a claim that cannot be judged is not known`,
        )
    }
    const measuredAt = environment.measuredAt
    if (!isInstant(measuredAt)) {
        throw new Error(
            `the red ${key.replace('\t', '/')} is held by ${item}, and this reading names no measured_at (it has ${JSON.stringify(measuredAt ?? null)}): a claim is judged against the instant the reading was measured at, not against the day its file was named`,
        )
    }
    const at = Date.parse(measuredAt)
    if (at < window.fromMs || at > window.toMs) {
        return {
            state: 'detached',
            key,
            item,
            window,
            measuredAt,
            why: `it was held by ${item}, but that reading was measured at ${measuredAt}, outside the entry's window ${window.from} .. ${window.to}, so the claim has come off and the red is new`,
        }
    }
    return { state: 'known', key, item }
}

/** The name of an all-layer daily red table: `<date>-daily-all-<sha>-reds.tsv`. */
export const DAILY_REDS_TABLE = /^(\d{4}-\d{2}-\d{2})-daily-all-([0-9a-f]+)-reds\.tsv$/

/** The name of the record that sits beside the table `tableName`, or null when that is not a table's name. */
export function recordNameOf(tableName) {
    const table = DAILY_REDS_TABLE.exec(tableName)
    return table ? `${table[1]}-daily-all-${table[2]}.record.json` : null
}

/**
 * A daily-all record: the name that carries the commit it read, and the older name without one.
 * The daily run is dated by the day it was read and named by the commit it measured, so both the
 * newest script and the records written before it are read by the same rule.
 */
export const DAILY_RECORD = /^(\d{4}-\d{2}-\d{2})-daily-all(?:-([0-9a-f]+))?\.record\.json$/

/**
 * When a daily-all record was measured, from the time it carries; the name's date is the fallback
 * only when the record has no readable time, because a record's own time is the one both the 20-hour
 * start rule and the 30-hour reminder read.
 */
export function dailyRecordTime(record, name) {
    for (const field of ['measured_at', 'generated_at']) {
        const at = Date.parse(record && record[field])
        if (Number.isFinite(at)) return at
    }
    const m = DAILY_RECORD.exec(name || '')
    const at = m ? Date.parse(`${m[1]}T00:00:00`) : NaN
    return Number.isFinite(at) ? at : null
}

/**
 * The newest daily-all record among `names`, reading each with `read(name)` (which returns the
 * parsed record, or throws). A record whose time cannot be read is still a record of its name's date;
 * the newest readable one wins. Answers `{ name, at, record }` or `{ none: true }`; `read` errors are
 * values of that name, not a reason to pick the next one without saying.
 */
export function newestDailyRecord({ names, read }) {
    let best = null
    for (const name of names) {
        if (!DAILY_RECORD.test(name)) continue
        let record
        try {
            record = read(name)
        } catch (error) {
            if (!best) best = { name, at: dailyRecordTime(null, name), record: null, unreadable: String(error?.message || error) }
            continue
        }
        const at = dailyRecordTime(record, name)
        if (!best || (at !== null && (best.at === null || at > best.at))) best = { name, at, record }
    }
    return best || { none: true }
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
        const table = DAILY_REDS_TABLE.exec(name)
        if (!table) continue
        const record = recordNameOf(name)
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
 * and this is the table that tree holds -- the one a reading of that tree is compared with.
 *
 * A promotion may have read one back end only (`backends.read` in its record), and its table then says
 * nothing about the copies on the others. Those rows are taken from the newest promotion that read
 * every back end, so a red known there is not called new for want of a reading.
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
    let whole = null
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
        // The record beside the table is returned by name as well: it is the one place the reading's
        // `measured_at` is written, and a judgement of the table's environment claims is made against
        // that instant.
        const read = typeof doc.backends?.read === 'string' ? doc.backends.read.trim() : 'all'
        const one = { n, name, record, text: fs.readFileSync(path.join(dir, name), 'utf8'), read, backends: doc.backends?.names ?? [] }
        if (best === null || n > best.n) best = one
        if ((read === 'all' || read === '') && (whole === null || n > whole.n)) whole = one
    }
    if (best === null) return null
    const { n, name, record } = best
    let text = best.text
    if (whole !== null && whole !== best) {
        const measured = new Set(best.read.split(',').map((one) => one.trim()))
        const unread = new Set(best.backends.filter((one) => !measured.has(one)))
        const rows = whole.text.split(/\r?\n/).filter((row) => {
            if (row === '' || row.startsWith('#')) return false
            return unread.has((row.split('\t')[1] ?? '').split('.').pop())
        })
        if (rows.length > 0) text = `${text.replace(/\n*$/, '\n')}${rows.join('\n')}\n`
    }
    return { n, name, record, text }
}

/**
 * The cards table, parsed: the reds an environment entry claims and the window it holds them for, from
 * the one file that carries both. A row whose third cell is an item (`C-…`, `D-…`, `task-…`) is a card;
 * a row whose third cell is an `env-…` is that entry's claim; a window is a longer row that says so in
 * its first cell, so a window is never read as a claim and a claim is never read as a window:
 *
 *   # window<TAB>item<TAB>from<TAB>to<TAB>what it is
 *
 * It is a `#` line so that the promotion and the review plugin, which read the same table for its cards
 * and skip comments, do not read a window as a card for a clause called `window`.
 *
 * Both ends are ISO 8601 instants, and `to` is required: an entry with no end would hold every red
 * after it, the defect this judgement exists to stop. A window row with the wrong number of cells, an
 * end that is not an instant, an end that is not after its start, or a second window for one entry is a
 * problem, and the caller reports it instead of reading the entry as unclaimed.
 */
export function parseCardsTable(text) {
    const claims = new Map()
    const windows = new Map()
    const problems = []
    let line = 0
    for (const raw of String(text).split(/\r?\n/)) {
        line += 1
        const filled = raw.trimEnd()
        if (!filled) continue
        const cells = filled.split('\t')
        if ((cells[0] ?? '').trim() === '# window') {
            if (cells.length < 5) {
                problems.push(
                    `line ${line}: a window is five tab-separated cells, the marker \`# window\`, item, from, to and what it is; this one has ${cells.length}`,
                )
                continue
            }
            const item = cells[1].trim()
            const from = cells[2].trim()
            const to = cells[3].trim()
            if (!item) {
                problems.push(`line ${line}: a window names no item`)
                continue
            }
            if (!to) {
                problems.push(`line ${line}: the window of ${item} has no end, and an entry with no end would hold every red after it`)
                continue
            }
            if (!isInstant(from) || !isInstant(to)) {
                problems.push(`line ${line}: the window of ${item} is not two instants (${from} .. ${to})`)
                continue
            }
            if (!(Date.parse(from) < Date.parse(to))) {
                problems.push(`line ${line}: the window of ${item} ends before it starts (${from} .. ${to})`)
                continue
            }
            if (windows.has(item)) {
                problems.push(`line ${line}: ${item} already has a window, and one entry has one window`)
                continue
            }
            windows.set(item, {
                item,
                from,
                to,
                what: cells.slice(4).join('\t').trim(),
                fromMs: Date.parse(from),
                toMs: Date.parse(to),
            })
            continue
        }
        if (filled.startsWith('#')) continue
        if (cells.length < 3) continue
        const item = cells[2].trim()
        if (!item.startsWith('env-')) continue
        claims.set(`${cells[0].trim()}\t${cells[1].trim()}`, item)
    }
    return { claims, windows, problems }
}

/**
 * The tree's newest cards table, parsed: `{ present, name, claims, windows, problems }`. A tree that
 * keeps no cards table claims nothing for an entry, which is not an error: a reading then asks no
 * window anything.
 */
export function cardsTable(tree) {
    const dir = path.join(tree, 'internal', 'reports')
    let names = []
    try {
        names = fs.readdirSync(dir)
    } catch {
        return { present: false, name: null, claims: new Map(), windows: new Map(), problems: [] }
    }
    const tables = names.filter((name) => /-promotion-reds-cards\.tsv$/.test(name)).sort()
    if (tables.length === 0) return { present: false, name: null, claims: new Map(), windows: new Map(), problems: [] }
    const name = tables[tables.length - 1]
    let text
    try {
        text = fs.readFileSync(path.join(dir, name), 'utf8')
    } catch (error) {
        return {
            present: true,
            name,
            claims: new Map(),
            windows: new Map(),
            problems: [`the cards table ${name} could not be read: ${error.message}`],
        }
    }
    return { present: true, name, ...parseCardsTable(text) }
}

/**
 * The windows of the environment entries, read from `environment-windows.tsv` in the selection data
 * directory: `item<TAB>from<TAB>to<TAB>one line saying what it is`. Both ends are ISO 8601 instants;
 * `to` is required, because an entry with no end would hold every red after it -- the shape of the
 * defect this file exists to stop -- so a row with no end, an end that is not an instant, an end that
 * is not after its start, other than four cells, or a second window for one entry is a problem, and
 * the caller reports it instead of reading the entry as unclaimed.
 *
 * A file that is not there says the tree keeps no windows, which is not an error: a tree whose cards
 * table claims no red for an entry never asks a window anything.
 */
export function parseEnvironmentWindows(text) {
    const windows = new Map()
    const problems = []
    let line = 0
    for (const raw of String(text).split(/\r?\n/)) {
        line += 1
        const filled = raw.trimEnd()
        if (!filled || filled.startsWith('#')) continue
        const cells = filled.split('\t')
        if (cells.length < 4) {
            problems.push(
                `line ${line}: a window is four tab-separated cells, item, from, to and what it is; this one has ${cells.length}`,
            )
            continue
        }
        const item = cells[0].trim()
        const from = cells[1].trim()
        const to = cells[2].trim()
        if (!item) {
            problems.push(`line ${line}: a window names no item`)
            continue
        }
        if (!to) {
            problems.push(`line ${line}: the window of ${item} has no end, and an entry with no end would hold every red after it`)
            continue
        }
        if (!isInstant(from) || !isInstant(to)) {
            problems.push(`line ${line}: the window of ${item} is not two instants (${from} .. ${to})`)
            continue
        }
        if (!(Date.parse(from) < Date.parse(to))) {
            problems.push(`line ${line}: the window of ${item} ends before it starts (${from} .. ${to})`)
            continue
        }
        if (windows.has(item)) {
            problems.push(`line ${line}: ${item} already has a window, and one entry has one window`)
            continue
        }
        windows.set(item, {
            item,
            from,
            to,
            what: cells.slice(3).join('\t').trim(),
            fromMs: Date.parse(from),
            toMs: Date.parse(to),
        })
    }
    return { windows, problems }
}

/** The tree's window file, parsed: `{ present, file, windows, problems }`. */
export function environmentWindows(tree) {
    const file = path.join(tree, 'test', 'selection', 'environment-windows.tsv')
    let text
    try {
        text = fs.readFileSync(file, 'utf8')
    } catch {
        return { present: false, file: null, windows: new Map(), problems: [] }
    }
    return { present: true, file, ...parseEnvironmentWindows(text) }
}

/**
 * The windows a reading is judged against, as one map: the window file's, and a `# window` row of the
 * cards table only for an entry the file does not name. The cards row is the older shape -- the window
 * written beside the claims it belongs to -- and is still read, so a tree that keeps one does not lose
 * an entry that was already judged by it. The file answers where both name an entry: it holds the
 * entry's window apart from any one reading, and the cards row is carried table to table.
 *
 * One reader for both callers (`read-record` writes the hook's record, the merge count prints its
 * sentence): a count judged by one and a record written by another would disagree about the same red.
 */
export function environmentWindowsAt(tree, cards) {
    const file = environmentWindows(tree)
    const windows = new Map(file.windows)
    for (const [item, window] of (cards && cards.windows) || []) {
        if (!windows.has(item)) windows.set(item, window)
    }
    return { present: file.present, file: file.file, windows, problems: file.problems }
}

/**
 * The cases a reading ended without measuring, from the record's `host_fate.unmeasured`: the host
 * ended them and the reading has no CPU figure, so they are neither red nor green. Named one by one,
 * because a case absent from the red table is exactly what a reader takes for green when nothing else
 * says so.
 */
export function unmeasuredSection(record) {
    const list = record && typeof record === 'object' && record.host_fate && Array.isArray(record.host_fate.unmeasured) ? record.host_fate.unmeasured : []
    return list
        .map((one) => ({
            case: String((one && (one.case ?? one.name)) ?? ''),
            reason: String((one && one.reason) ?? ''),
        }))
        .filter((one) => one.case)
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
 * The reds a set of tables and readings does not list, split three ways. A row a reading wrote before
 * the runner stopped recording an intermittent case as such names the defect that made it fail on its
 * own: it is read and kept apart, and does not stop a batch. Nothing writes that marker now, so a
 * reading written today contributes none. Every other red outside the evidence is judged by the range
 * the evidence covers (`covered`, the plan ids some reading of the same parts actually read): a case
 * whose plan was read and not found red there is new, and a case whose plan no such reading read is
 * outside its range -- named apart, not called new, because a merge is not where a case that no
 * reading has covered is judged. `covered` omitted says no range was ever stated, and then every red
 * outside the evidence is new. `environment` is the judgement of the environment entries' claims
 * (see `verdictOf`): omitted, a red a table lists is known, as before.
 */
export function splitReds(reds, { known, covered = null, environment = null }) {
    const judged = reds.map((row) => ({ row, verdict: verdictOf(row, { known, environment }) }))
    // A red an environment entry's window does not reach is in none of the three: it is a new red,
    // and it is also named apart so the reader can say which entry had held it and what instant took
    // the claim off. Being absent from the table and being denied by it read differently.
    const detached = judged.filter((one) => one.verdict.state === 'detached')
    const outside = judged.filter((one) => one.verdict.state === 'unknown').map((one) => one.row)
    const intermittent = outside.filter((row) => typeof row.flaky === 'string' && row.flaky.length > 0)
    const rest = outside.filter((row) => !intermittent.includes(row))
    const gap = covered ? rest.filter((row) => !covered.has(String(row.plan))) : []
    const newReds = [
        ...rest.filter((row) => !gap.includes(row)).map((row) => ({ plan: String(row.plan), case: String(row.test) })),
        ...detached.map((one) => ({
            plan: String(one.row.plan),
            case: String(one.row.test),
            claimed_by: one.verdict.item,
            detached: one.verdict.why,
        })),
    ]
    return { intermittent, gap, detached, newReds }
}
