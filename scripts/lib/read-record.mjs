// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The record of a reading, written from the run that made it: `<git common dir>/camel-read/<sha>`.
 *
 * The record the push hook asks for used to have one producer (`scripts/merge-batch.mjs`, which runs
 * the plans itself and compares their reds) and one other way to appear: by hand. A hand-written
 * record is the shape of the defect -- it says `new=0` and nothing says a run ever measured the tree
 * -- and a seat that merges without the batch needs a reading as much as the batch does. So the
 * record is now written from the run's own `summary.json`, and what it carries says which run: the
 * id `camel-remote` gave the run, the digest of the summary, the path that summary was fetched to,
 * and when the run ended. The hook checks the digest against the summary beside the record, so a
 * record that names no run (the batch's own, and every record written before this) is read as
 * before, and a record that names one has to name the summary that stands next to it.
 *
 * There is one producer and two entry points, and they make the same text. The record is a function
 * of the summary: the runner makes it at the end of the run from
 * `test/results/log/<run>/summary.json` on the machine that read the plans, and
 * `scripts/read-record.mjs` -- and `scripts/own-reading.mjs`, the name the host side was called by
 * -- makes it from the copy `camel-remote` fetched back to
 * `test/results/fetched/<run>/summary.json`. A second encoding of the same facts, a `.lane` file
 * written beside this one, drifted from it field by field and had no reader left in the tree; it is
 * gone. What a reader needs beyond these fields -- which cases were red, the totals, the plans' own
 * numbers -- is in the summary that stands beside the record.
 *
 * The identity is not the only check. The summary has to be a whole run of the tree the record is
 * for -- clean at the start, every case of its plans, the same tree -- and its reds are compared
 * with the same tables a merge reads: the fast entries with the newest promotion's, the slow ones
 * with the newest comparable all-layer daily table. The gpu observation's reds are not compared here:
 * the run's own gate judges them with `internal/tools/gpu-plans.exceptions.txt`, and a second reader
 * would be a second place where one red is known or news. A summary that fails any of that is refused
 * with the reason, and no record is written.
 *
 *   summary.json fields read: `generated_at`, `tier`, `summary`, `test_timings`.
 *   record fields written:   `scope=whole`, `plans=`, `backends=`, `reds=`, `baseline=`, `tier=`,
 *                            `run=`, `summary=`, `summary_path=`, `started=`, `new=0`, then one
 *                            `# unmeasured` line per case the baseline's host ended without
 *                            measuring, under a sentence that says they are not green.
 *                            `reds=` counts the layer's red rows.
 *
 * A red the baseline table lists for an environment entry is known only when the baseline's own
 * `measured_at` falls inside that entry's window, and both the claim and the window are rows of the
 * cards table: a reading after the window detaches the claim, and the red is refused as new with the
 * entry named.
 */

import fs from 'node:fs'
import path from 'node:path'
import crypto from 'node:crypto'
import { execFileSync } from './child-process.mjs'
import {
    cardsTable,
    environmentWindowsAt,
    newestPromotionTable,
    parseRedTable,
    slowRedTable,
    unmeasuredSection,
    verdictOf,
} from './known-reds.mjs'

const toSlashes = (text) => String(text).replace(/\\/g, '/')

/** The id `camel-remote` gives a run: the name of the directory it fetches `summary.json` into. */
export const RUN_ID = /^\d{8}_\d{6}_\d+_[a-z0-9]+$/

function gitOf(root, args) {
    return execFileSync('git', ['-C', root, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

export function treeOf(root, sha) {
    return gitOf(root, ['rev-parse', `${sha}^{tree}`])
}

export function commitOf(root, sha) {
    return gitOf(root, ['rev-parse', `${sha}^{commit}`])
}

/** The directory the records go in: the checkout's common git dir, not the worktree's own. */
export function commonDirOf(root) {
    return path.resolve(root, gitOf(root, ['rev-parse', '--git-common-dir']))
}

export function sha256Of(file) {
    return crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')
}

/**
 * The instant a reading was measured at, from the record's `measured_at`: the top-level field an
 * environment entry's claim is judged against. It is read here and nowhere else, and it is not the
 * record's file name (a day is not an instant) nor a summary's `generated_at` (when the summary was
 * written, not when the plans were measured). A record that names no instant is refused by the
 * judgement that needed one, rather than read as "inside every window".
 */
export function measuredAtOf(record) {
    const text = record && typeof record === 'object' ? record.measured_at : null
    if (typeof text !== 'string' || text.trim() === '' || !Number.isFinite(Date.parse(text))) {
        throw new Error(`it names no measured_at (it has ${JSON.stringify(text ?? null)})`)
    }
    return text
}

/**
 * Where a run's summary is, and what its run id is. The run writes it under
 * `test/results/log/<run>/summary.json` on the machine that read the plans, and `camel-remote` fetches
 * the same file back to `test/results/fetched/<run>/summary.json` on the tree that reads it; the two
 * paths name the same run and the same bytes. Any other file is not a run's summary, and a record
 * made from one would carry no run that can be checked.
 */
export function runOfSummary(root, summaryFile) {
    const base = path.join(path.resolve(root), 'test', 'results')
    const rel = path.relative(base, path.resolve(summaryFile))
    if (rel.startsWith('..') || path.isAbsolute(rel)) return null
    const cells = toSlashes(rel).split('/')
    if (cells.length !== 3 || cells[2] !== 'summary.json') return null
    if (cells[0] !== 'fetched' && cells[0] !== 'log') return null
    return RUN_ID.test(cells[1]) ? cells[1] : null
}

/**
 * Where the record says its summary is. It names the fetched copy, which is the one a reader of the
 * tree that holds the record finds beside the run; it does not name the directory this machine
 * happened to read the summary out of. A field that followed the machine would make two records of
 * one reading differ by which machine made them, and the same record is made on both.
 */
export function summaryPathOf(run) {
    return `test/results/fetched/${run}/summary.json`
}

/** The text of the record, in the form the hook and the merge batch read. */
export function formatReadRecord({ plans, backends, reds, baseline, tier, identity, unmeasured = [] }) {
    // The cases the host ended without measuring are written out one by one, under their own
    // sentence. They are not in the red table -- no row answers for them -- and a reader takes a case
    // absent from the red table for green; this block is what says it is not.
    const unanswered = unmeasured.length === 0
        ? []
        : [
              `# unmeasured ${unmeasured.length} -- not green: the host ended these and no reading answers for them`,
              ...unmeasured.map((one) => `# unmeasured\t${one.case}\t${one.reason}`),
          ]
    const lines = [
        'scope=whole',
        `plans=${plans.map(toSlashes).join(',')}`,
        ...(backends ? [`backends=${backends.join(',')}`] : []),
        `reds=${reds}`,
        `baseline=${baseline}`,
        `tier=${tier}`,
        `run=${identity.run}`,
        `summary=${identity.sha256}`,
        `summary_path=${identity.summaryPath}`,
        `started=${identity.started}`,
        'new=0',
        ...unanswered,
        '',
    ]
    return lines.join('\n')
}

/**
 * Writes a record and the copy of the summary it was made from, both in the common git dir: the
 * record finds the summary beside it, which is what a reader checks the digest against. Every
 * caller writes through this function, so where a record lands and what stands beside it are stated
 * once.
 */
export function writeReadRecord(commonDir, built, summaryFile) {
    const dir = path.join(commonDir, 'camel-read')
    fs.mkdirSync(dir, { recursive: true })
    const recordFile = path.join(dir, built.commit)
    fs.writeFileSync(recordFile, built.text)
    fs.copyFileSync(summaryFile, `${recordFile}.summary.json`)
    return recordFile
}

/**
 * The record a run's summary makes for `tip`, or the reason it makes none. Every refusal is a
 * sentence the reader can act on, and none of them writes anything.
 */
export function buildReadRecord({ root, summaryFile, tip, layers = ['fast', 'slow'] }) {
    const refuse = (why, hint) => ({ ok: false, why, hint })
    const tree = treeOf(root, tip)
    const commit = commitOf(root, tip)

    const run = runOfSummary(root, summaryFile)
    if (!run) {
        return refuse(
            `it was given no run's summary: ${summaryFile}`,
            `a run's summary is test/results/log/<run>/summary.json where the plans ran, and test/results/fetched/<run>/summary.json where camel-remote fetched it back; pass that file`,
        )
    }
    let doc
    try {
        doc = JSON.parse(fs.readFileSync(summaryFile, 'utf8'))
    } catch (error) {
        return refuse(`the summary ${run} could not be read: ${error.message}`, 'nothing was written')
    }
    const record = doc.reading_record
    if (!record || typeof record !== 'object') {
        return refuse(
            `the summary ${run} holds no reading record, so it is not a plan run's summary`,
            'nothing was written',
        )
    }
    if (record.cases !== 'whole') {
        return refuse(
            `the run ${run} read only some cases of its plans (cases=${record.cases ?? 'absent'})`,
            'a reading of a whole layer is what stands for a tree; run the plans whole, or use the merge batch, which reads what a change touches',
        )
    }
    // `dirty` is written as a number by the run that reports it, so the comparison is on its text: a
    // clean checkout reads `0` and must pass.
    if (String(record.dirty) !== '0') {
        return refuse(
            `the run ${run} began on a checkout that was not clean (dirty=${record.dirty ?? 'absent'})`,
            'a reading of a dirty tree names no tree; run it on a clean checkout',
        )
    }
    if (String(record.tree) !== tree) {
        return refuse(
            `the run ${run} measured the tree ${record.tree}, and ${commit} is the tree ${tree}`,
            'the record must speak for the tip it is named after; run the plans on that tree',
        )
    }
    const read = String(record.tier ?? '').split(',').map((one) => one.trim()).filter(Boolean)
    const missing = layers.filter((layer) => !read.includes(layer))
    if (missing.length > 0) {
        return refuse(
            `the run ${run} read the ${read.join(',') || 'no'} layer, and a record the hook accepts names ${layers.join(',')}`,
            `run the plans at --tier ${layers.join(',')}`,
        )
    }
    if (!Array.isArray(doc.test_timings) || doc.test_timings.length === 0) {
        return refuse(`the summary ${run} holds no test_timings rows, so nothing was measured`, 'nothing was written')
    }

    const rows = doc.test_timings
    const layerReds = rows.filter((row) => row.red !== false)
    const fast = layerReds.filter((row) => row.tier !== 'slow')
    const slow = layerReds.filter((row) => row.tier === 'slow')
    const promotion = newestPromotionTable(root)
    if (!promotion) {
        return refuse(
            'no promotion red table (internal/reports/*-promotion-<n>-reds.tsv) was found in this tree to compare with',
            'a reading is compared with a baseline; not comparing would call every red new, or none',
        )
    }
    const fastKnown = parseRedTable(promotion.text)
    const slowTable = slowRedTable(root)
    if (slow.length > 0 && !slowTable.keys) {
        return refuse(
            `no comparable all-layer daily table to compare the ${slow.length} slow red(s) with: ${slowTable.missing}`,
            'the slow layer is the daily reading’s; a merge does not decide that it has not run today',
        )
    }
    const known = (row) => (row.tier === 'slow' ? slowTable.keys : fastKnown)
    // The record beside the table says when that reading was measured, which is the instant an
    // environment entry's claim is judged against, and which cases the host ended without measuring.
    // The record is read here rather than through the table because it is the only place both facts
    // are written.
    let baselineRecord = null
    try {
        baselineRecord = JSON.parse(fs.readFileSync(path.join(root, 'internal', 'reports', promotion.record), 'utf8'))
    } catch (error) {
        return refuse(
            `the baseline ${promotion.record} could not be read: ${error.message}`,
            'the baseline table stands beside its record; a record the hook asks for is compared with both',
        )
    }
    const cards = cardsTable(root)
    if (cards.problems.length > 0) {
        return refuse(
            `the cards table ${cards.name} cannot be read: ${cards.problems.join('; ')}`,
            'a window is `window`, item, from, to and what it is; `to` is required, because an entry with no end would hold every red after it',
        )
    }
    let environment = null
    if (cards.claims.size > 0) {
        // The claims are the cards table's; the windows are the reports directory's own file, and a
        // `# window` row of the cards table is read only for an entry the file does not name. One
        // reader answers both this record and the count a merge prints.
        const windowed = environmentWindowsAt(root, cards)
        if (windowed.problems.length > 0) {
            return refuse(
                `the environment windows cannot be read: ${windowed.problems.join('; ')}`,
                'a window is item, from, to and what it is, four cells; `to` is required, because an entry with no end would hold every red after it',
            )
        }
        try {
            environment = { windows: windowed.windows, claims: cards.claims, measuredAt: measuredAtOf(baselineRecord) }
        } catch (error) {
            return refuse(
                `the baseline ${promotion.record} cannot say when its reading was measured: ${error.message}`,
                'an environment entry holds a case only for the window it names, and a claim is judged against the instant the reading that listed it was measured at',
            )
        }
    }
    let judged
    try {
        judged = layerReds.map((row) => ({ row, verdict: verdictOf(row, { known: known(row), environment }) }))
    } catch (error) {
        return refuse(`the reds cannot be judged against the tables: ${error.message}`, 'nothing was written')
    }
    // A red the entry held and whose reading is outside its window is a new red like any other, and
    // its sentence names the entry: being absent from the table and being denied by it read
    // differently, and only the second can say which night had held it.
    const detached = judged.filter((one) => one.verdict.state === 'detached')
    const outside = judged.filter((one) => one.verdict.state !== 'known').map((one) => one.row)
    // A summary written before the runner stopped recording an intermittent case as such carries the
    // text on its row; such a row is still read here so an old summary says what it always said. A
    // summary written now carries nothing, so this filter reads none of a new run's rows.
    const flaky = outside.filter((row) => typeof row.flaky === 'string' && row.flaky.length > 0)
    const newReds = outside.filter((row) => !flaky.includes(row))
    if (newReds.length > 0) {
        const entries = [...new Set(detached.map((one) => one.verdict.item))]
        return {
            ok: false,
            newReds: newReds.map((row) => `${row.plan}/${row.test}`),
            detached: detached.map((one) => `${one.row.plan}/${one.row.test}: ${one.verdict.why}`),
            why:
                `the run ${run} is red outside the reds the newest promotion ${promotion.n} lists` +
                (detached.length === 0
                    ? ''
                    : `; ${detached.length} of them came off the environment ${entries.length === 1 ? 'entry' : 'entries'} ${entries.join(', ')}, whose window does not reach this reading`),
            hint: 'this reading is not news-free: run the plans on a tree whose reds the table already names, or write the reds down and compare again',
        }
    }

    const plans = Array.isArray(record.plans) && record.plans.length > 0 ? record.plans : ['test/plans']
    const identity = {
        run,
        sha256: sha256Of(summaryFile),
        summaryPath: summaryPathOf(run),
        started: String(doc.generated_at ?? ''),
    }
    const text = formatReadRecord({
        plans,
        backends: Array.isArray(record.backends) && record.backends.length > 0 ? record.backends : null,
        reds: layerReds.length,
        baseline: [promotion.name, slowTable.keys ? slowTable.name : null].filter(Boolean).join(','),
        tier: record.tier,
        identity,
        unmeasured: unmeasuredSection(baselineRecord),
    })
    return {
        ok: true,
        text,
        identity,
        commit,
        tree,
        reds: layerReds.length,
        layerReds: layerReds.length,
        summaryCopy: summaryFile,
    }
}