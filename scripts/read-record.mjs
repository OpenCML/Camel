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
 * `test/results/fetched/<run>/summary.json`, and `--summary` defaults to the newest one there. The
 * record is written for the tip (the commit `--tip` names, `HEAD` by default), with the run's id,
 * the digest of its summary and the path it was fetched to in it; the summary is copied beside the
 * record, which is what the push hook checks the digest against (`scripts/hooks/pre-push`).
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

/** The newest summary a run fetched, or null: `--summary` is the usual way, this is the convenient one. */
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
        if (best === null || when > best.when) best = { file, when }
    }
    return best?.file ?? null
}

const args = parseArgs(process.argv.slice(2))
if (!fs.existsSync(args.root)) refuse(`the tree ${args.root} does not exist`, 'nothing was written')
const layers = args.layers.split(',').map((one) => one.trim()).filter(Boolean)
if (layers.length === 0) refuse('--layers names no layer', `usage: ${USAGE}`)

const summaryFile = args.summary || newestSummary(args.root)
if (!summaryFile) {
    refuse(
        'there is no plan run summary to make a record from',
        'a reading is a run’s, not a statement: run the plans on the host (camel-remote) and pass the summary it fetches, under test/results/fetched/<run>/summary.json',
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
        `${built.reds} red(s), new=0\n`,
)