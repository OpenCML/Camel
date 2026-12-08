/**
 * What the census does with a unit it could not read, and that it still counts a unit it could.
 *
 * Two cases, both by `--sample` so neither needs a build tree. The first is the defect this check
 * exists against: a `clang-query` that hands back part of an AST still exits 0 and answers the
 * matcher from the part it built, so a census that trusts the answer reports a smaller number as the
 * tree's. The fixture's parse does not finish and two of its switches are above the error, so the
 * old reading said "2 switch(es), 3 arm(s)" and called it a census. The second case is what keeps
 * the first honest: a reader that called every unit unreadable would pass the first and fail this
 * one, because this unit's six switches and thirteen arms are known by hand.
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

/** The reader the check will use, with the same default and the same override. */
function reader() {
    const candidate = process.env.CML_CLANG_QUERY || 'clang-query'
    const run = spawnSync(candidate, ['--version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
    return run.status === 0 ? candidate : null
}

const driver = reader()
const skip = driver === null ? 'no clang-query on this machine' : false

function census(file) {
    return spawnSync(process.execPath, [SCRIPT, '--sample', file], {
        encoding: 'utf8',
        cwd: ROOT,
        env: { ...process.env, CML_CLANG_QUERY: driver },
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

test('a unit whose six switches are known is counted six, arms thirteen', { skip }, () => {
    const run = census(SIX)
    assert.equal(run.status, 0, `expected exit 0, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /1 unit\(s\): 1 read, 0 without GCNodeKind, 0 unreadable/)
    assert.match(run.stdout, /test\/fixtures\/census-six-switches\.cpp: 6 switch\(es\), 13 arm\(s\)/)
    assert.match(run.stdout, /guard-count: check-node-kind-switch 13/)
})