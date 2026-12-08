// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the census does with a unit it could not read, and that it still counts a unit it could.
 *
 * Three cases, all by `--sample` so none needs a build tree. The first is the defect this check exists
 * against: a parse error used to leave the old reader answering from the part of the AST it had built,
 * so a smaller number was reported as the tree's. The fixture's parse does not finish and two of its
 * switches are above the error, so that reading said "2 switch(es), 3 arm(s)" and called it a census.
 * The second is the reader stopping mid-document with exit 0 -- a real compiler writes a whole document
 * or none, so a fixture stands in for the reader that dies mid-write, and the object it leaves open is
 * what the closure check is for. The third is what keeps the first two honest: a reader that called
 * every unit unreadable would pass them and fail this one, whose six switches and thirteen arms are
 * known by hand.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const SCRIPT = path.join(ROOT, 'scripts', 'check-node-kind-switch.mjs')
const UNREADABLE = path.join(ROOT, 'test', 'fixtures', 'census-unreadable-unit.cpp')
const SIX = path.join(ROOT, 'test', 'fixtures', 'census-six-switches.cpp')
const HALF = path.join(ROOT, 'test', 'fixtures', 'census-half-document.js')

/** The reader the check will use, with the same candidates and the same override. */
function reader() {
    for (const candidate of [process.env.CML_CLANG, 'clang-23', 'clang', 'clang++']) {
        if (typeof candidate !== 'string' || candidate === '') continue
        const run = spawnSync(candidate, ['--version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
        if (run.status === 0) return candidate
    }
    return null
}

const driver = reader()
const skip = driver === null ? 'no clang on this machine' : false

function census(file, overrides = {}) {
    return spawnSync(process.execPath, [SCRIPT, '--sample', file], {
        encoding: 'utf8',
        cwd: ROOT,
        env: { ...process.env, CML_CLANG: driver, ...overrides },
    })
}

test('a unit whose parse does not finish is unreadable, not a smaller count', { skip }, () => {
    const run = census(UNREADABLE)
    assert.equal(run.status, 2, `expected exit 2, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /1 unit\(s\): 0 read, 0 without GCNodeKind, 1 unreadable/)
    assert.match(run.stderr, /unreadable: test\/fixtures\/census-unreadable-unit\.cpp:/)
    assert.match(run.stderr, /:36:\d+: error: /, 'the diagnostic should be the reader\'s own')
    assert.doesNotMatch(run.stdout, /guard-count:/, 'a tree that was not read whole may not report a count')
    assert.doesNotMatch(run.stdout, /arm\(s\)/, 'and may not report an arms total either')
})

test('a reader that stops mid-document is unreadable, not a count from its prefix', () => {
    const run = census(HALF, { CML_CLANG: process.execPath })
    assert.equal(run.status, 2, `expected exit 2, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /unreadable: test\/fixtures\/census-half-document\.js:/)
    assert.match(run.stderr, /did not hand back a whole document/)
    assert.doesNotMatch(run.stdout, /guard-count:/, 'half a document is not a count')
})

test('a unit whose six switches are known is counted six, arms thirteen', { skip }, () => {
    const run = census(SIX)
    assert.equal(run.status, 0, `expected exit 0, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /1 unit\(s\): 1 read, 0 without GCNodeKind, 0 unreadable/)
    assert.match(run.stdout, /test\/fixtures\/census-six-switches\.cpp: 6 switch\(es\), 13 arm\(s\)/)
    assert.match(run.stdout, /guard-count: check-node-kind-switch 13/)
    // The exceptions are stated as a count even when there are none: a line that appeared only when
    // the table had rows would let an excused file pass for a fixed one.
    assert.match(run.stdout, /home exceptions: 0 files \/ 0 places/)
})

test('with no compiler at all the check says so instead of counting nothing', () => {
    const run = census(SIX, { CML_CLANG: 'census-no-such-compiler', PATH: '' })
    assert.equal(run.status, 2, `expected exit 2, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /no clang found \(tried CML_CLANG, clang-23, clang, clang\+\+\)/)
    assert.match(run.stderr, /not "no switches", it is no reading/)
    assert.doesNotMatch(run.stdout, /guard-count:/)
})