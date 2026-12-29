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
import { DumpScanner } from './lib/kind-dump-scan.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const SCRIPT = path.join(ROOT, 'scripts', 'check-node-kind-switch.mjs')

/** The `scripts/lib/` modules `file` loads, directly or through one another: names, sorted. */
function libModulesOf(file) {
    const found = new Set()
    const pending = [file]
    while (pending.length > 0) {
        const text = fs.readFileSync(pending.pop(), 'utf8')
        for (const match of text.matchAll(/['"]\.{1,2}\/(?:lib\/)?([\w.-]+\.mjs)['"]/g)) {
            const name = match[1]
            const local = path.join(ROOT, 'scripts', 'lib', name)
            if (found.has(name) || !fs.existsSync(local)) continue
            found.add(name)
            pending.push(local)
        }
    }
    return [...found].sort()
}
const UNREADABLE = path.join(ROOT, 'test', 'fixtures', 'census-unreadable-unit.cpp')
const SIX = path.join(ROOT, 'test', 'fixtures', 'census-six-switches.cpp')
const FAKE = path.join(ROOT, 'test', 'fixtures', 'census-fake-dump.js')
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

test('the fast scan reads only the switches, however the dump is cut into chunks', () => {
    const dump = spawnSync(process.execPath, [FAKE], { encoding: 'buffer', maxBuffer: 1 << 24 }).stdout
    const scan = (pieces) => {
        const scanner = new DumpScanner(/GCNodeKind/)
        for (const piece of pieces) scanner.write(piece)
        return scanner.finish()
    }
    const whole = scan([dump])
    const bytes = scan(Array.from(dump, (byte) => Buffer.from([byte])))
    assert.equal(whole.whole, true)
    assert.deepEqual(bytes, whole, 'one byte at a time must read what one chunk reads')
    assert.equal(whole.records.length, 1, 'the switch over int is not a switch over the kind')
    assert.equal(whole.records[0].arms, 2)
    assert.equal(whole.records[0].hasDefault, true)
    assert.equal(whole.records[0].line, 12)
    assert.equal(scan([dump.subarray(0, dump.length - 3)]).whole, false, 'a cut-off dump is not whole')
    assert.equal(scan([Buffer.concat([dump, Buffer.from('}')])]).whole, false, 'a stray close is not whole')
    const run = census(FAKE, { CML_CLANG: process.execPath })
    assert.equal(run.status, 0, `stderr: ${run.stderr}`)
    assert.match(run.stdout, /census-fake-dump\.js: 1 switch\(es\), 2 arm\(s\), default yes/)
    assert.match(run.stdout, /guard-count: check-node-kind-switch 2/)
})

test('with no compiler at all the check says so instead of counting nothing', () => {
    const run = census(SIX, { CML_CLANG: 'census-no-such-compiler', PATH: '' })
    assert.equal(run.status, 2, `expected exit 2, got ${run.status}\nstderr: ${run.stderr}`)
    assert.match(run.stderr, /no clang found \(tried CML_CLANG, clang-23, clang, clang\+\+\)/)
    assert.match(run.stderr, /not "no switches", it is no reading/)
    assert.doesNotMatch(run.stdout, /guard-count:/)
})
/**
 * The reading a batch takes: `--changed-since` reads the changed files that hold a switch, each through one unit.
 *
 * The tree is a throwaway repository holding a copy of the tool, two units and one header only the
 * first includes, so the selection is the thing under test and no compiler is needed: the driver is
 * `node`, which cannot dump a C++ unit, so a unit that was selected shows up as unreadable and a
 * unit that was not selected is never started.
 */
import fs from 'node:fs'
import os from 'node:os'
import { mkdirSync, mkdtempSync, rmSync, writeFileSync, copyFileSync } from 'node:fs'
import { unitsForChange } from './lib/kind-prefilter.mjs'

const git = (cwd, ...args) =>
    spawnSync('git', ['-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', ...args], {
        cwd,
        encoding: 'utf8',
    })

const SWITCH = 'inline int of(int k) { switch (k) { default: return 0; } }\n'

function batchTree(change) {
    const dir = mkdtempSync(path.join(os.tmpdir(), 'node-kind-batch-'))
    const put = (rel, text) => {
        mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true })
        writeFileSync(path.join(dir, rel), text)
    }
    put('scripts/check-node-kind-switch.mjs', fs.readFileSync(SCRIPT))
    // The tool's own table names this repository's files; the tree under test has two units and no home.
    put(
        'scripts/home-ownership.json',
        JSON.stringify({ schema: 1, scannedRoots: ['src'], extensions: ['.cpp', '.h'], splits: {}, enumHomes: { GCNodeKind: { declaredIn: ['src/a/h.h'], reason: 'the fixture' } }, knownOutside: {}, directoryHomes: {} }),
    )
    // The modules the tool loads, read from its own imports and theirs (a worker it starts by file
    // name included), so a module the tool starts to import reaches the copy without a list to keep.
    for (const one of libModulesOf(SCRIPT))
        put(`scripts/lib/${one}`, fs.readFileSync(path.join(ROOT, 'scripts', 'lib', one)))
    put('src/a/h.h', 'enum class GCNodeKind { A };\n')
    put('src/a/a.cpp', '#include "h.h"\nint a() { return 0; }\n')
    put('src/b/b.cpp', '// GCNodeKind is named here\nint b() { return 0; }\n')
    put('src/a/c.cpp', '#include "h.h"\n#include "k.h"\nint c() { return 0; }\n')
    put('src/a/k.h', '\n')
    put('docs/x.md', 'one\n')
    const here = dir.split(path.sep).join('/')
    const unit = (rel) => ({ directory: here, file: `${here}/${rel}`, arguments: ['clang', `-I${here}/src/a`, `${here}/${rel}`] })
    put('compile_commands.json', JSON.stringify([unit('src/a/a.cpp'), unit('src/a/c.cpp'), unit('src/b/b.cpp')]))
    git(dir, 'init', '-q', '-b', 'work')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'base')
    const base = git(dir, 'rev-parse', 'HEAD').stdout.trim()
    change(put)
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'change')
    return { dir, base }
}

function sinceRun(tree) {
    const run = spawnSync(
        process.execPath,
        [path.join(tree.dir, 'scripts', 'check-node-kind-switch.mjs'), '--compile-commands', path.join(tree.dir, 'compile_commands.json'), '--changed-since', tree.base],
        {
            encoding: 'utf8',
            cwd: tree.dir,
            env: { ...process.env, CML_CLANG: process.execPath, CML_NODE_KIND_SWITCH_CACHE: path.join(tree.dir, 'cache') },
        },
    )
    rmSync(tree.dir, { recursive: true, force: true })
    return run
}

test('a change that touches only docs reaches no unit', () => {
    const run = sinceRun(batchTree((put) => put('docs/x.md', 'two\n')))
    assert.equal(run.status, 0, `stderr: ${run.stderr}`)
    assert.match(run.stdout, /changed-since [0-9a-f]{40}: 0 changed file\(s\) with a switch, 0 unit\(s\) compile them, 0 read/)
    assert.match(run.stdout, /^guard-count-changed: check-node-kind-switch 0$/m)
    assert.doesNotMatch(run.stdout, /^guard-count:/m, 'a part of the tree may not wear the whole tree\'s name')
})

test('a change that writes no switch reads no unit', () => {
    const run = sinceRun(batchTree((put) => put('src/a/h.h', 'enum class GCNodeKind { A, B };\n')))
    assert.equal(run.status, 0, `stderr: ${run.stderr}`)
    assert.match(run.stdout, /0 changed file\(s\) with a switch, 0 unit\(s\) compile them, 0 read/)
})

test('a changed header with a switch is read through one of the units that include it', () => {
    const run = sinceRun(batchTree((put) => put('src/a/h.h', `enum class GCNodeKind { A, B };\n${SWITCH}`)))
    assert.match(run.stdout, /changed-since [0-9a-f]{40}: 1 changed file\(s\) with a switch, 1 unit\(s\) compile them, 0 read/)
    assert.match(run.stderr, /unreadable: src\/a\/a\.cpp:/)
    assert.doesNotMatch(run.stderr, /src\/a\/c\.cpp|src\/b\/b\.cpp/)
    assert.equal(run.status, 2, 'a selected unit that could not be read is no reading')
    assert.doesNotMatch(run.stdout, /guard-count/, 'an incomplete reading prints no count')
})

test('a changed unit selects itself', () => {
    const run = sinceRun(batchTree((put) => put('src/b/b.cpp', `// GCNodeKind, edited\n${SWITCH}`)))
    assert.match(run.stdout, /1 unit\(s\) compile them, 0 read/)
    assert.match(run.stderr, /unreadable: src\/b\/b\.cpp:/)
    assert.doesNotMatch(run.stderr, /src\/a\/a\.cpp/)
})

test('one unit answers for every changed file it compiles, and a header nothing includes is named', () => {
    const tree = batchTree((put) => {
        put('src/a/h.h', SWITCH)
        put('src/a/k.h', SWITCH)
        put('src/a/alone.h', SWITCH)
    })
    try {
        const at = (rel) => ({ file: path.join(tree.dir, ...rel.split('/')), flags: ['-I', path.join(tree.dir, 'src', 'a')] })
        const units = [at('src/a/a.cpp'), at('src/a/c.cpp'), at('src/b/b.cpp')]
        const names = (changed) => {
            const found = unitsForChange(tree.dir, units, new Set(changed))
            return [found.chosen.map((unit) => path.basename(unit.file)), found.uncovered]
        }
        assert.deepEqual(names(['src/a/h.h']), [['a.cpp'], []])
        assert.deepEqual(names(['src/a/k.h', 'src/a/h.h', 'src/a/alone.h']), [['a.cpp', 'c.cpp'], ['src/a/alone.h']])
        assert.deepEqual(names(['docs/x.md']), [[], []])
    } finally {
        rmSync(tree.dir, { recursive: true, force: true })
    }
})
