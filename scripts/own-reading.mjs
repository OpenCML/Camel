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
import { writeLaneRecord, attributeGap } from './lib/own-reading.mjs'
import { newestPromotionTable, parseRedTable, planIdsOf, splitReds } from './lib/known-reds.mjs'

const args = process.argv.slice(2)
const repoAt = args.indexOf('--repo')
const repo = path.resolve(repoAt >= 0 ? args[repoAt + 1] ?? '' : process.cwd())
// The position argument is the one word that is not a flag and not a flag's value. Skipping only
// `repoAt + 1` was wrong the moment `--repo` was absent: `repoAt` is -1 there, so the first position
// argument (`summary.json`) was skipped and the value of `--attributes` was read as the summary.
const consumed = new Set()
const takesOneValue = ['--repo', '--attributes', '--attribute', '--base']
for (let at = 0; at < args.length; at += 1) {
    if (!takesOneValue.includes(args[at])) continue
    consumed.add(at)
    consumed.add(at + 1)
}
const file = args.find((one, at) => !consumed.has(at) && !one.startsWith('--'))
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
// Who owns a red the newest promotion does not list: one line per red, `case<TAB>run<TAB>lane<TAB>files`,
// from a file given with `--attributes` (a `.tsv`, one red a line) or from `--attribute` (the same line
// on the command line). A reading that carries new reds stands when every one of them has a line.
const attributes = readAttributes(args)
if (newReds.length > 0) {
    const keys = newReds.map((red) => `${red.plan}\t${red.case}`)
    const { missing } = attributeGap(keys, attributes)
    if (missing.length > 0) {
        console.error(`own-reading: ${newReds.length} red(s) that the newest promotion ${table.n} does not list, and ${missing.length} of them with no attribution:`)
        for (const red of newReds) {
            const have = !missing.includes(`${red.plan}\t${red.case}`)
            console.error(`  ${red.plan}\t${red.case}${have ? '' : '\t(no attribute line)'}`)
        }
        console.error('own-reading: name the lane that owns each one: --attributes <file.tsv> with a line')
        console.error('own-reading:   <plan>/<case>\t<run>\t<lane>\t<files>')
        console.error('own-reading: or --attribute <plan>/<case>,lane=<lane>[,files=<files>][,run=<run>] for each red.')
        console.error('own-reading: a red nobody has answered for is not a reading a merge may land on.')
        process.exit(1)
    }
    record.newReds = newReds.length
    record.attributes = attributes.filter((one) => keys.some((key) => key.replace('\t', '/') === one.case))
} else {
    record.newReds = 0
}
record.run = record.run ?? process.env.CAMEL_RUN_ID ?? undefined
// `base=` is what a reader follows to ask "was this reading taken against what I am about to land
// on?". A named run has no `--changed` base, so the batch's own landing base is written instead:
// the reading's first parent, which is the integration tip the batch stacked on. `--base <sha>`
// overrides it; a root commit has no first parent, and then no `base=` line is written at all --
// an empty line reads like a base of "" and a made-up one reads like a fact.
const explicitBaseAt = args.indexOf('--base')
const explicitBase = explicitBaseAt >= 0 ? (args[explicitBaseAt + 1] ?? '').trim() : ''
if (explicitBase !== '') {
    record.base = explicitBase
} else if (!record.base) {
    const first = git(['rev-parse', '--verify', '--quiet', `${record.commit}^1`])
    if (first.status === 0 && first.stdout.trim() !== '') {
        record.base = first.stdout.trim()
    } else {
        delete record.base
        console.error(`own-reading: no base to write: ${record.commit} is a root commit (it has no first parent), so the record carries no base= line`)
    }
}
console.log(writeLaneRecord(path.resolve(repo, common), record))

/** The `attribute=` lines given on the command line: a `.tsv` of them, or single lines as `--attribute`. */
function readAttributes(argv) {
    const out = []
    for (let at = 0; at < argv.length; at += 1) {
        if (argv[at] === '--attributes') {
            const file = argv[at + 1] ?? ''
            at += 1
            let text = ''
            try {
                text = fs.readFileSync(path.resolve(repo, file), 'utf8')
            } catch (error) {
                console.error(`own-reading: --attributes ${file} could not be read: ${error.message}`)
                process.exit(2)
            }
            for (const raw of text.split(/\r?\n/)) {
                const one = parseAttribute(raw)
                if (one) out.push(one)
            }
        } else if (argv[at] === '--attribute') {
            const one = parseAttribute(argv[at + 1] ?? '')
            at += 1
            if (one) out.push(one)
        }
    }
    return out
}

/** One attribution line, as `<plan>/<case>` then either tab cells or `key=value` pairs. */
function parseAttribute(raw) {
    const line = String(raw ?? '').trim()
    if (line === '' || line.startsWith('#')) return null
    if (line.includes('\t')) {
        const [name = '', run = '', lane = '', files = ''] = line.split('\t')
        return { case: name.trim(), run: run.trim(), lane: lane.trim(), files: files.trim() }
    }
    const [name, ...rest] = line.split(',')
    const fields = {}
    for (const part of rest) {
        const at = part.indexOf('=')
        if (at > 0) fields[part.slice(0, at).trim()] = part.slice(at + 1).trim()
    }
    const named = name.trim()
    const keyed = fields.case ?? fields.name ?? named.split('=').pop()
    const lane = fields.lane ?? named.split('=').pop()
    return {
        case: named.includes('=') ? String(keyed).trim() : named,
        run: String(fields.run ?? '').trim(),
        lane: String(lane).trim(),
        files: String(fields.files ?? '').trim(),
    }
}
