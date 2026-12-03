#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Write, on this machine, the record of which tree a plan run read, from the `summary.json` the run
 * left (`reading_record`). A run on the build host writes the record into the host's git directory;
 * the merge seat looks in its own, so the summary that was fetched back is turned into the record here.
 *
 * The record is what a merge's `Lane-Reading` line names, so it also answers the one question a merge
 * asks of a reading: are any of its reds ones the newest promotion does not list? That count is
 * written as `new=`, and a reading with a red the promotion does not list is refused here -- handing
 * it in would only move the refusal to the push.
 *
 * Usage: node scripts/own-reading.mjs <summary.json> [--repo <worktree>]
 *   exit 0 the record was written, 1 the summary carries none (the run read no clean whole tree), the
 *   commit it names is not in this repository, there is no promotion table to compare with, or the
 *   reading has a red the newest promotion does not list, 2 bad arguments or an unreadable summary.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { writeLaneRecord } from './lib/own-reading.mjs'
import { newestPromotionTable, parseRedTable, planIdsOf, splitReds } from './lib/known-reds.mjs'

const args = process.argv.slice(2)
const repoAt = args.indexOf('--repo')
const repo = path.resolve(repoAt >= 0 ? args[repoAt + 1] ?? '' : process.cwd())
const file = args.find((one, at) => !one.startsWith('--') && at !== repoAt + 1)
if (!file) {
    console.error('own-reading: a summary.json is required')
    process.exit(2)
}
let record
try {
    record = JSON.parse(fs.readFileSync(file, 'utf8')).reading_record
} catch (error) {
    console.error(`own-reading: ${file} could not be read: ${error.message}`)
    process.exit(2)
}
if (!record) {
    console.error('own-reading: the summary carries no reading_record (the run did not read whole plans of a clean commit)')
    process.exit(1)
}
const git = (extra) => spawnSync('git', ['-C', repo, ...extra], { encoding: 'utf8' })
const tree = git(['rev-parse', '--verify', '--quiet', `${record.commit}^{tree}`])
if (tree.status !== 0 || tree.stdout.trim() !== record.tree) {
    console.error(`own-reading: ${record.commit} is not a commit of ${repo} with tree ${record.tree}`)
    process.exit(1)
}
const common = git(['rev-parse', '--git-common-dir']).stdout.trim()
const table = newestPromotionTable(repo)
if (!table) {
    console.error(`own-reading: ${path.join(repo, 'internal', 'reports')} holds no promotion red table, so a reading cannot be told from a new red`)
    process.exit(1)
}
const known = parseRedTable(table.text)
const plans = record.plans ?? []
const covered = plans.length > 0 ? planIdsOf(repo, plans) : null
const { newReds } = splitReds(record.reds ?? [], { known, covered })
if (newReds.length > 0) {
    console.error(`own-reading: ${newReds.length} red(s) that the newest promotion ${table.n} does not list:`)
    for (const red of newReds) console.error(`  ${red.plan}\t${red.case}`)
    console.error('own-reading: a reading a merge lands on carries no new red; fix it or report it, and read again')
    process.exit(1)
}
record.newReds = 0
record.run = record.run ?? process.env.CAMEL_RUN_ID ?? undefined
console.log(writeLaneRecord(path.resolve(repo, common), record))
