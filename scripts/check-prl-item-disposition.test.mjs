// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the item-disposition guard counts, and what it refuses to count.
 *
 * The question is whether each kind of plan item says, in its case body, what it does about the GC
 * region. A body whose answer is written in a comment, held in a string, or put under `if (false)`
 * says nothing the walk can do, so it is not an answer. Three cases cover those three places, and a
 * fourth covers a case label written in a comment, which neither stands for a case nor splits the body
 * around it.
 *
 * The last case is the tree's own pair of files: five kinds, five answers in code, the number the
 * baseline holds. It is what keeps the others honest -- a guard that counted every kind as missing
 * would pass the first four and fail this one.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const SCRIPT = path.join(ROOT, 'scripts', 'check-prl-item-disposition.mjs')

/** Three kinds, and a fourth enumerator written in a comment that is not a kind. */
const HEADER = 'enum class ItemKind : uint8_t { Leaf, Call, Mark, /* Ghost, */ };\n'

/** The walk, with every kind answered in code; the cases below each take one answer away. */
function program({ leaf, call, mark }) {
    return `void runItems(Item item) {
    switch (item.kind) {
    case ItemKind::Leaf: {
        region.enter();
        ${leaf}
        break;
    }
    case ItemKind::Call:
        ${call}
        break;
    case ItemKind::Mark:
        ${mark}
        break;
    }
}
`
}

const ANSWERED = program({
    leaf: 'if (item.leaveAfter) {\n            region.leave();\n        }',
    call: 'region.safepoint("call boundary");',
    mark: 'region.leave();',
})

/** Runs the guard over `source` and returns its exit status and output. */
function guard(source, header = HEADER) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'prl-disposition-'))
    try {
        const headerPath = path.join(dir, 'taskflow.h')
        const sourcePath = path.join(dir, 'taskflow.cpp')
        fs.writeFileSync(headerPath, header)
        fs.writeFileSync(sourcePath, source)
        const run = spawnSync(process.execPath, [SCRIPT, '--sample', headerPath, sourcePath], {
            cwd: ROOT,
            encoding: 'utf8',
        })
        return { status: run.status, output: `${run.stdout ?? ''}${run.stderr ?? ''}` }
    } finally {
        fs.rmSync(dir, { recursive: true, force: true })
    }
}

/** The number on the guard's last line. */
function count(output) {
    const match = /^guard-count: check-prl-item-disposition (\d+)\s*$/m.exec(output)
    return match ? Number(match[1]) : null
}

test('an answer written only in a comment is not an answer', () => {
    const source = program({
        leaf: 'if (item.leaveAfter) {\n            region.leave();\n        }',
        call: '// the region is held across the call; region.safepoint("call boundary") goes here',
        mark: 'region.leave();',
    })
    const { status, output } = guard(source)
    assert.equal(status, 0)
    assert.equal(count(output), 1)
    assert.match(output, /Call: no answer in code/)
})

test('an answer held in a string is not an answer', () => {
    const source = program({
        leaf: 'const char *note = "region.leave()";',
        call: 'region.safepoint("call boundary");',
        mark: 'region.leave();',
    })
    const { output } = guard(source)
    assert.equal(count(output), 1)
    assert.match(output, /Leaf: no answer in code/)
})

test('an answer under a literal-false condition is not an answer', () => {
    const source = program({
        leaf: 'if (item.leaveAfter) {\n            region.leave();\n        }',
        call: 'region.safepoint("call boundary");',
        mark: 'if (false) {\n            region.leave();\n        }',
    })
    const { output } = guard(source)
    assert.equal(count(output), 1)
    assert.match(output, /Mark: no answer in code/)
})

test('a case label written in a comment neither answers nor splits a body', () => {
    const source = `void runItems(Item item) {
    switch (item.kind) {
    case ItemKind::Leaf:
        if (item.leaveAfter) {
            region.leave();
        }
        break;
    case ItemKind::Call:
        region.safepoint("call boundary");
        break;
    // case ItemKind::Mark: region.leave();
    }
}
`
    const { output } = guard(source)
    assert.equal(count(output), 1)
    assert.match(output, /Mark: no answer --/)
})

test('every kind answered in code reads as zero', () => {
    const { status, output } = guard(ANSWERED)
    assert.equal(status, 0)
    assert.equal(count(output), 0)
    for (const kind of ['Leaf', 'Call', 'Mark']) {
        assert.match(output, new RegExp(`${kind}: says what it does about the region`))
    }
    assert.doesNotMatch(output, /Ghost/)
})

test("the tree's five kinds answer in code", () => {
    const run = spawnSync(process.execPath, [SCRIPT], { cwd: ROOT, encoding: 'utf8' })
    const output = `${run.stdout ?? ''}${run.stderr ?? ''}`
    assert.equal(run.status, 0)
    assert.equal(count(output), 0)
    for (const kind of ['Leaf', 'Call', 'Mark', 'NativeCall', 'Branch']) {
        assert.match(output, new RegExp(`${kind}: says what it does about the region`))
    }
})