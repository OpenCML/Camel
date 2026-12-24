// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-checks for `camel-log-archive.mjs`: a report-only pass writes nothing, a failed pack leaves
 * every original in place, a rerun uses a new package name, and originals are removed only after
 * the final archive has been reopened and its entries, sizes, hashes and extracted copies match.
 */
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import zlib from 'node:zlib'
import { createHash } from 'node:crypto'
import os from 'node:os'
import { archiveOldLogs, readTar, verifyArchive } from './camel-log-archive.mjs'

const base = fs.mkdtempSync(path.join(os.tmpdir(), 'archive-test-'))
process.on('exit', () => fs.rmSync(base, { recursive: true, force: true }))
const policy = { logIdleHours: 24, batchBytes: 64 * 1024 * 1024 }
const now = Date.now()
const old = new Date(now - 48 * 60 * 60_000)

function oldFile(name, content) {
    const file = path.join(base, name)
    fs.writeFileSync(file, content)
    fs.utimesSync(file, old, old)
    return file
}

const first = oldFile('a.log', 'one\n')
const second = oldFile('b.jsonl', '{"x":1}\n')
const young = oldFile('young.log', 'still writing\n')
fs.utimesSync(young, new Date(now), new Date(now))
const logFile = path.join(base, 'runs.log')

const report = archiveOldLogs({ root: base, policy, apply: false, now, logFile })
assert.equal(report.archives.length, 0, 'a report-only pass creates no package')
assert.equal(report.planned.length, 2, 'the two old logs are planned')
assert.ok(fs.existsSync(first) && fs.existsSync(second), 'report-only leaves originals')
assert.equal(fs.existsSync(logFile), false, 'report-only appends no record')

const failed = (() => {
    try {
        archiveOldLogs({ root: base, policy, apply: true, now, logFile, pack: () => Buffer.from('not a tar') })
        return null
    } catch (error) {
        return error
    }
})()
assert.ok(failed, 'a corrupt pack makes the batch fail')
assert.ok(fs.existsSync(first) && fs.existsSync(second), 'a failed batch deletes no original')
assert.equal(fs.readdirSync(base).filter((name) => name.endsWith('.tar.gz')).length, 0, 'a failed batch publishes no package')

const done = archiveOldLogs({ root: base, policy, apply: true, now, logFile })
assert.equal(done.archives.length, 1, 'a rerun publishes one package')
assert.equal(done.deleted, 2, 'the two old logs were deleted after verification')
assert.equal(fs.existsSync(first), false)
assert.equal(fs.existsSync(second), false)
assert.ok(fs.existsSync(young), 'a recently written log is untouched')
const archive = done.archives[0]
assert.ok(fs.existsSync(archive.finalFile), 'the final package exists')
assert.ok(fs.existsSync(`${archive.finalFile}.list.txt`), 'the list is saved beside the package')
const entries = readTar(zlib.gunzipSync(fs.readFileSync(archive.finalFile)))
assert.deepEqual(entries.map((one) => one.name).sort(), ['a.log', 'b.jsonl'])
const hash = (value) => createHash('sha256').update(value).digest('hex')
verifyArchive(
    archive.finalFile,
    [
        { name: 'a.log', size: 4, sha256: hash('one\n') },
        { name: 'b.jsonl', size: 8, sha256: hash('{"x":1}\n') },
    ],
    { extract: true, extractBase: base },
)
const logLines = fs.readFileSync(logFile, 'utf8').trim().split('\n').map((one) => JSON.parse(one))
assert.equal(logLines.length, 1, 'the successful batch appends one line')
assert.equal(logLines[0].archive, archive.name)

const third = oldFile('c.log', 'third\n')
const again = archiveOldLogs({ root: base, policy, apply: true, now, logFile })
assert.equal(again.archives.length, 1, 'a second batch at the same instant publishes its own package')
assert.notEqual(again.archives[0].name, archive.name, 'a rerun never reuses a package name')
assert.ok(fs.existsSync(third) === false, 'the second batch removes its own original')

console.log(`archive-test: 12 checks, 0 failed (base ${base})`)
