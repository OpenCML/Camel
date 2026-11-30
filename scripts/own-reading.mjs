#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Write, on this machine, the record of which tree a plan run read, from the `summary.json` the run
 * left (`reading_record`). A run on the build host writes the record into the host's git directory;
 * the merge seat looks in its own, so the summary that was fetched back is turned into the record here.
 *
 * Usage: node scripts/own-reading.mjs <summary.json> [--repo <worktree>]
 *   exit 0 the record was written, 1 the summary carries none (the run read no clean whole tree) or
 *   the commit it names is not in this repository, 2 bad arguments or an unreadable summary.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { writeLaneRecord } from './lib/own-reading.mjs'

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
console.log(writeLaneRecord(path.resolve(repo, common), record))
