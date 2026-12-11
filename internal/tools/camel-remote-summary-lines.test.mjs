// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The two lines that bring a plan's summary back to the workstation are recognised.
 *
 * The host prints `SUMMARY_FILE=<absolute path>` and `SUMMARY_BYTES=<n>`; the workstation reads them
 * with two patterns in `camel-remote.ps1`, and nothing else tells it where the summary is. A pattern
 * that lost its backslashes (`(/S.*)` for `(/\S.*)`, `(d+)s*` for `(\d+)\s*`) still parses and
 * still runs: it just never matches, the summary is never fetched, and a promotion stops on an
 * empty reading. So the patterns are read out of the script itself and run on real lines, which is
 * what a broken copy fails.
 */
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const script = fs.readFileSync(path.join(HERE, 'camel-remote.ps1'), 'utf8')

let checks = 0
let failed = 0
function check(label, ok, detail) {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${label}${ok ? '' : ': ' + detail}`)
}

function patternFor(key) {
    const found = [...script.matchAll(new RegExp(`-match '(\\^${key}=[^']*)'`, 'g'))].map((m) => m[1])
    check(`one pattern reads ${key}`, found.length === 1, `found ${found.length}: ${found.join(' | ')}`)
    return found.length === 1 ? new RegExp(found[0]) : null
}

const fileLine = 'SUMMARY_FILE=/home/build/camel-work/.readings/20261211_155253_14292_92i1/plan-summary.sent'
const bytesLine = 'SUMMARY_BYTES=14095243 '

const file = patternFor('SUMMARY_FILE')
if (file) {
    const m = fileLine.match(file)
    check('the host path is read', m !== null && m[1] === fileLine.slice('SUMMARY_FILE='.length), String(m && m[1]))
    check('a line with no path is not read', !'SUMMARY_FILE='.match(file), 'matched an empty path')
}

const bytes = patternFor('SUMMARY_BYTES')
if (bytes) {
    const m = bytesLine.match(bytes)
    check('the byte count is read', m !== null && m[1] === '14095243', String(m && m[1]))
    check('a count that is not a number is not read', !'SUMMARY_BYTES=many'.match(bytes), 'matched a word')
}

console.log(`${checks} checks, ${failed} failed`)
if (failed === 0) console.log(`${checks} checks passed`)
process.exit(failed === 0 ? 0 : 1)
