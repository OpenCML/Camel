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
 * with the newest comparable all-layer daily table, and the gpu observation's with the promotion's
 * when that table has ever held a row of the plan (a table that holds no row of it could not have
 * named its cases, so the layer's first appearance is a first reading, not news). A summary that
 * fails any of that is refused with the reason, and no record is written.
 *
 *   summary.json fields read: `generated_at`, `tier`, `summary`, `test_timings`, `reading_record`.
 *   record fields written:   `scope=whole`, `plans=`, `backends=`, `reds=`, `baseline=`, `tier=`,
 *                            `run=`, `summary=`, `summary_path=`, `started=`, `new=0`.
 *                            `reds=` counts the layer's red rows and the gpu observation's.
 */

import fs from 'node:fs'
import path from 'node:path'
import crypto from 'node:crypto'
import { execFileSync } from './child-process.mjs'
import { isKnownRed, newestPromotionTable, parseRedTable, slowRedTable } from './known-reds.mjs'
import { gpuRedsOf, tableHasPlan } from './promotion-compare.mjs'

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
export function formatReadRecord({ plans, backends, reds, baseline, tier, identity }) {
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
    // The gpu observation is a second plan run. Its reds are not rows of `test_timings` -- the pump
    // writes one reading per case into the summary's own record after the run -- so a record that
    // judged only what a plan reported would call a reading with six gpu reds `reds=0`, which is the
    // shape this file was taught to read (`gpuRedsOf` is the same reader the promotion uses).
    const gpuReds = gpuRedsOf(record)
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
    const outside = layerReds.filter((row) => !isKnownRed(row, known(row)))
    // A summary written before the runner stopped recording an intermittent case as such carries the
    // text on its row; such a row is still read here so an old summary says what it always said. A
    // summary written now carries nothing, so this filter reads none of a new run's rows.
    const flaky = outside.filter((row) => typeof row.flaky === 'string' && row.flaky.length > 0)
    const newReds = outside.filter((row) => !flaky.includes(row))
    // A gpu row the table never held: the tooling of that promotion wrote one row for the layer, so
    // neither the case nor its absence was ever named, and the layer's first appearance says nothing
    // about news. Once a table carries a row of the plan, its cases are compared by name like any
    // other red.
    const gpuCompared = tableHasPlan(fastKnown, 'gpu')
    const gpuNew = gpuCompared ? gpuReds.filter((row) => !isKnownRed(row, fastKnown)) : []
    if (newReds.length > 0) {
        return {
            ok: false,
            newReds: newReds.map((row) => `${row.plan}/${row.test}`),
            why: `the run ${run} is red outside the reds the newest promotion ${promotion.n} lists`,
            hint: 'this reading is not news-free: run the plans on a tree whose reds the table already names, or write the reds down and compare again',
        }
    }
    if (gpuNew.length > 0) {
        return {
            ok: false,
            newReds: gpuNew.map((row) => `gpu/${row.test}`),
            why: `the run ${run} is red in ${gpuNew.length} case(s) of the gpu observation that the newest promotion ${promotion.n} does not list`,
            hint: 'the gpu observation is read as a second plan run: a case it is red for is a red this reading found, and a record says new=0 only when the table names every one of them',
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
        reds: layerReds.length + gpuReds.length,
        baseline: [promotion.name, slowTable.keys ? slowTable.name : null].filter(Boolean).join(','),
        tier: record.tier,
        identity,
    })
    return {
        ok: true,
        text,
        identity,
        commit,
        tree,
        reds: layerReds.length + gpuReds.length,
        layerReds: layerReds.length,
        gpuReds: gpuReds.length,
        gpuCompared,
        summaryCopy: summaryFile,
    }
}