#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Write the record of a reading from the run that made it: `<git common dir>/camel-read/<sha>`.
 *
 *   node scripts/read-record.mjs --summary <tree>/test/results/fetched/<run>/summary.json \
 *                                [--tip <sha>] [--root <tree>] [--layers fast,slow] [--print]
 *
 * The summary is the one a host run left -- `camel-remote` fetches it into
 * `test/results/fetched/<run>/summary.json`. `--summary` is how a caller names the run it read; a
 * program that writes a record passes it, because the record is about that run. Left out, the
 * newest summary under the fetched directory is used for a person at a terminal, the tool says
 * which run it read that way (its write time is not a claim about which run a program meant), and
 * the record is written with that run's id, the digest of its summary and the path it was fetched to;
 * the summary is copied beside the record, which is what the push hook checks the digest against
 * (`scripts/hooks/pre-push`).
 *
 * `--print` writes the record to stdout and nothing to disk. Every refusal names what is wrong and
 * what to do instead, and none of them writes anything.
 *
 * Exit: 0 when the record was written, 2 when it was refused, 2 when an argument is not one this
 * tool honours (silently ignoring an argument is the defect this repo keeps paying for).
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { buildReadRecord, commonDirOf, commitOf } from './lib/read-record.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const USAGE =
    'node scripts/read-record.mjs --summary <path> [--tip <sha>] [--root <tree>] [--layers fast,slow] [--print]'

function refuse(sentence, hint = '') {
    process.stderr.write(`[read-record] ${sentence}${hint ? `; ${hint}` : ''}\n`)
    process.exit(2)
}

function parseArgs(argv) {
    const out = { root: path.resolve(here, '..'), summary: '', tip: 'HEAD', layers: 'fast,slow', print: false }
    const known = new Set(['--root', '--summary', '--tip', '--layers', '--print'])
    for (let i = 0; i < argv.length; i += 1) {
        const word = argv[i]
        if (!known.has(word)) refuse(`\`${word}\` is not an argument this tool reads`, `usage: ${USAGE}`)
        if (word === '--print') {
            out.print = true
            continue
        }
        const value = argv[i + 1]
        if (value === undefined || value.startsWith('--')) refuse(`\`${word}\` needs a value`, `usage: ${USAGE}`)
        i += 1
        if (word === '--root') out.root = path.resolve(value)
        else if (word === '--summary') out.summary = path.resolve(value)
        else if (word === '--tip') out.tip = value
        else out.layers = value
    }
    return out
}

/**
 * The newest summary a run fetched, with the run it belongs to, or null.
 *
 * This is for a person at a terminal who names no run: it answers "what was read last", which is a
 * statement about write times and not about which run a program meant. A program names its run with
 * `--summary`, and a caller that lands here is told which run the time picked.
 */
function newestSummary(root) {
    const base = path.join(root, 'test', 'results', 'fetched')
    let names = []
    try {
        names = fs.readdirSync(base)
    } catch {
        return null
    }
    let best = null
    for (const name of names) {
        const file = path.join(base, name, 'summary.json')
        if (!fs.existsSync(file)) continue
        const when = fs.statSync(file).mtimeMs
        if (best === null || when > best.when) best = { file, run: name, when }
    }
    return best
}

const args = parseArgs(process.argv.slice(2))
if (!fs.existsSync(args.root)) refuse(`the tree ${args.root} does not exist`, 'nothing was written')
const layers = args.layers.split(',').map((one) => one.trim()).filter(Boolean)
if (layers.length === 0) refuse('--layers names no layer', `usage: ${USAGE}`)

let summaryFile = args.summary
// The run this reading is about, when the caller did not name one: the time picked it, and saying
// so is the difference between a reading and a guess. A program that needs *this run's* record
// passes `--summary` (the path `camel-remote` fetched), which also names the run in the record.
let pickedByTime = null
if (!summaryFile) {
    pickedByTime = newestSummary(args.root)
    if (!pickedByTime) {
        refuse(
            'there is no plan run summary to make a record from',
            'a reading is a run’s, not a statement: run the plans on the host (camel-remote) and pass the summary it fetches, under test/results/fetched/<run>/summary.json',
        )
    }
    summaryFile = pickedByTime.file
    process.stderr.write(
        `[read-record] warning: no --summary was given; the summary was taken by its write time (the newest under test/results/fetched), ` +
            `which is run ${pickedByTime.run}. A record of a named run passes --summary test/results/fetched/<run>/summary.json.\n`,
    )
}

const built = buildReadRecord({ root: args.root, summaryFile, tip: args.tip, layers })
if (!built.ok) {
    const extra = built.newReds && built.newReds.length > 0 ? `\n  ${built.newReds.join('\n  ')}` : ''
    refuse(`${built.why}${extra}`, built.hint)
}

if (args.print) {
    process.stdout.write(built.text)
    process.exit(0)
}

const dir = path.join(commonDirOf(args.root), 'camel-read')
fs.mkdirSync(dir, { recursive: true })
const recordFile = path.join(dir, built.commit)
const summaryCopy = `${recordFile}.summary.json`
fs.writeFileSync(recordFile, built.text)
fs.copyFileSync(summaryFile, summaryCopy)
process.stdout.write(
    `read-record: wrote ${recordFile} from run ${built.identity.run} (summary sha256 ${built.identity.sha256.slice(0, 12)}); ` +
        `${built.reds} red(s), new=0` +
        (pickedByTime ? `; the summary was picked by write time (no --summary was given: run ${pickedByTime.run})` : '') +
        '\n',
)