#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Write, on this machine, the record of a reading from the `summary.json` a run left.
 *
 * This is the name the host side was first built with: `camel-remote` used to turn the summary it
 * fetched back into a `.lane` record here, and the runner wrote a `.lane` of its own on the host --
 * two encodings of one reading, drifting field by field, and neither read by anything in the tree.
 * The record has one producer now (`scripts/lib/read-record.mjs`), and this entry point is kept for
 * the callers that name it: it writes the same `camel-read/<sha>` record `scripts/read-record.mjs`
 * writes, from the same summary, and the two make the same text.
 *
 * Usage: node scripts/own-reading.mjs <summary.json> [--repo <tree>] [--tip <sha>] [--layers a,b]
 *   exit 0 the record was written, 1 the reading was refused (the tool says what), 2 an argument is
 *   not one this tool takes. Nothing is written by a refusal.
 */
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { buildReadRecord, commonDirOf, writeReadRecord } from './lib/read-record.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const USAGE = 'node scripts/own-reading.mjs <summary.json> [--repo <tree>] [--tip <sha>] [--layers a,b]'

function refuse(sentence, hint = '') {
    process.stderr.write(`own-reading: ${sentence}${hint ? `; ${hint}` : ''}\n`)
    process.exit(2)
}

// The arguments the lane record took and this one does not: a caller that still passes one is told
// why it is gone instead of having it quietly dropped -- an ignored argument is how a record came to
// say something nobody asked it to say.
const RETIRED = {
    '--attributes': 'who owns a new red is the promotion record’s business now, not a reading record’s',
    '--attribute': 'who owns a new red is the promotion record’s business now, not a reading record’s',
    '--base': 'a record no longer carries the base a reading was stacked on: the merge commit and the summary beside the record say it',
}

const args = process.argv.slice(2)
let summary = ''
let root = path.resolve(here, '..')
let tip = 'HEAD'
let layers = ['fast', 'slow']
for (let i = 0; i < args.length; i += 1) {
    const word = args[i]
    if (RETIRED[word]) refuse(`\`${word}\` was an argument of the lane record, which is gone`, RETIRED[word])
    if (word === '--repo' || word === '--tip' || word === '--layers') {
        const value = args[i + 1]
        if (value === undefined || value.startsWith('--')) refuse(`\`${word}\` needs a value`, `usage: ${USAGE}`)
        if (word === '--repo') root = path.resolve(value)
        else if (word === '--tip') tip = value
        else layers = value.split(',').map((one) => one.trim()).filter(Boolean)
        i += 1
        continue
    }
    if (word.startsWith('--')) refuse(`\`${word}\` is not an argument this tool reads`, `usage: ${USAGE}`)
    if (summary) refuse(`\`${word}\` is a second summary; a record is of one run`, `usage: ${USAGE}`)
    summary = path.resolve(word)
}
if (!summary) refuse('a summary.json is required', `the record is made from the run’s summary; usage: ${USAGE}`)
if (!fs.existsSync(root)) refuse(`the tree ${root} does not exist`, 'nothing was written')

const built = buildReadRecord({ root, summaryFile: summary, tip, layers })
if (!built.ok) {
    const extra = built.newReds && built.newReds.length > 0 ? `\n  ${built.newReds.join('\n  ')}` : ''
    process.stderr.write(`own-reading: ${built.why}${extra}${built.hint ? `; ${built.hint}` : ''}\n`)
    process.exit(1)
}

const recordFile = writeReadRecord(commonDirOf(root), built, summary)
process.stdout.write(
    `own-reading: wrote ${recordFile} from run ${built.identity.run} (summary sha256 ${built.identity.sha256.slice(0, 12)}); ` +
        `${built.reds} red(s), new=0\n`,
)