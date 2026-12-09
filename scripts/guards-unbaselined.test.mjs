// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-check of `scripts/guards.mjs`: a guard with no row in the baseline is listed in batch mode as it
 * is in baseline mode, and the batch run reads as not taken (non-zero).
 *
 * The baseline given here is empty, so every guard is without one.
 */
import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { GUARDS } from './guards.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const TOOL = path.join(HERE, 'guards.mjs')

let failed = 0
function check(name, ok, detail = '') {
    if (!ok) failed++
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-guards-unbaselined-'))
try {
    const empty = path.join(work, 'baseline.json')
    fs.writeFileSync(empty, '{}\n')
    const run = spawnSync(process.execPath, [TOOL, '--mode', 'batch', '--before', '{}', '--baseline', empty, '--json'], {
        encoding: 'utf8',
        maxBuffer: 64 * 1024 * 1024,
        timeout: 590000,
    })
    const lines = `${run.stdout}`.split('\n')
    const json = lines.find((line) => line.startsWith('{'))
    const parsed = json ? JSON.parse(json) : null
    const counted = parsed ? Object.keys(parsed.counts) : []
    check('the batch run reports the guards that have no baseline', parsed && counted.length > 0 && parsed.unbaselined.length === counted.length, `${json ?? run.stdout.slice(0, 500)}`)
    check('the summary line counts them', lines.some((line) => /, [1-9]\d* without a baseline$/.test(line)), run.stdout.slice(0, 800))
    check('the batch run is non-zero', run.status === 1, `exit ${run.status}`)
    check('every guard in the list was read', counted.length + (parsed?.unreadable.length ?? 0) === GUARDS.length)
} finally {
    fs.rmSync(work, { recursive: true, force: true })
}
process.exit(failed === 0 ? 0 : 1)
