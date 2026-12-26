// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The self-check ledger asks one question of every file that says it is a test: does anything run
// it? A plan's value is one way a file is run; the other is an import, because a test that imports a
// helper reads that helper on every run of it -- a red there is the test's red. `importClosure` is
// the reading of that second half, and `selfCheckVerdicts` is the judgement the ledger makes of it.
//
// Both are exercised on a tree this file builds under the system's temporary directory, on purpose:
// a test of "which of these files is read" must not depend on which files this repository happens to
// hold today, and the two classes it separates are the ones the ledger can get wrong -- a helper
// reported as an unstarted test, and a file nothing reads reported as nothing.

import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { test } from 'node:test'

import { importClosure, selfCheckVerdicts } from '../../scripts/plan-inventory.mjs'
import { selfTestsFor } from '../../scripts/lib/self-tests.mjs'

// A fixture tree, written and removed by the test that uses it: `files` maps a tree-relative path to
// the text the file holds.
function fixture(t, files) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'plan-inventory-imports-'))
    t.after(() => fs.rmSync(root, { recursive: true, force: true }))
    for (const [file, text] of Object.entries(files)) {
        const abs = path.join(root, file)
        fs.mkdirSync(path.dirname(abs), { recursive: true })
        fs.writeFileSync(abs, text)
    }
    return { root, files: Object.keys(files).sort() }
}

test('every spelling this tree reads a file with is followed, and a comment is not one of them', (t) => {
    const { root, files } = fixture(t, {
        'tools/start.test.mjs': [
            "import { helper } from './helper.mjs'",
            "import './side-effect.mjs'",
            '',
            'export const started = helper',
        ].join('\n'),
        'tools/helper.mjs': ["import { deep } from './lib/deep.mjs'", 'export const helper = deep'].join('\n'),
        'tools/lib/deep.mjs': 'export const deep = 1\n',
        'tools/side-effect.mjs': 'export {}\n',
        'tools/commented.test.mjs': [
            "// import './only-a-comment.mjs'",
            "/* require('./only-a-block-comment.cjs') */",
            "const url = 'https://example.invalid/a' // require('./only-a-trailing-comment.mjs')",
        ].join('\n'),
        'tools/only-a-comment.mjs': 'export {}\n',
        'tools/only-a-block-comment.cjs': 'module.exports = {}\n',
        'tools/only-a-trailing-comment.mjs': 'export {}\n',
        'scripts/cjs.test.mjs': "const { required } = require('./required.cjs')\nexport const x = required\n",
        'scripts/required.cjs': 'module.exports = { required: 1 }\n',
        'scripts/reexport.test.mjs': "export { again } from './again.mjs'\n",
        'scripts/again.mjs': 'export const again = 2\n',
        'scripts/dynamic.test.mjs': "const loaded = await import('./loaded.mjs')\nexport const y = loaded.y\n",
        'scripts/loaded.mjs': 'export const y = 3\n',
        'scripts/orphan.test.mjs': 'export {}\n',
    })

    // The import forms this tree writes: `import ... from`, a bare `import` for its effect, the
    // CommonJS `require`, the dynamic `import(...)` and an `export ... from` that reads the target to
    // re-export it.
    assert.deepEqual(
        [...importClosure(root, files, ['tools/start.test.mjs']).keys()].sort(),
        ['tools/helper.mjs', 'tools/lib/deep.mjs', 'tools/side-effect.mjs'],
    )
    assert.deepEqual([...importClosure(root, files, ['scripts/cjs.test.mjs']).keys()], ['scripts/required.cjs'])
    assert.deepEqual([...importClosure(root, files, ['scripts/reexport.test.mjs']).keys()], ['scripts/again.mjs'])
    assert.deepEqual([...importClosure(root, files, ['scripts/dynamic.test.mjs']).keys()], ['scripts/loaded.mjs'])

    // The hop is recorded, so the ledger can name the file that reads the helper ...
    assert.deepEqual(importClosure(root, files, ['tools/start.test.mjs']).get('tools/helper.mjs'), {
        from: 'tools/start.test.mjs',
        line: 1,
    })

    // ... and a name in a comment, a block comment or a string is prose about an import, not one:
    // the three files those lines name are read by nothing.
    assert.deepEqual([...importClosure(root, files, ['tools/commented.test.mjs']).keys()], [])
    // `node:assert/strict` is a built-in, not a file of this tree, so it is not an edge either.
    assert.deepEqual([...importClosure(root, files, ['scripts/orphan.test.mjs']).keys()], [])
})

test('a helper a started test imports is not a self-check no plan starts, and one nothing reads is', (t) => {
    const { root, files } = fixture(t, {
        'tools/start.test.mjs': ["import './harness.test.mjs'", ''].join('\n'),
        'tools/harness.test.mjs': 'export const shared = 1\n',
        'tools/orphan.test.mjs': 'export {}\n',
    })
    const judged = ['tools/harness.test.mjs', 'tools/orphan.test.mjs', 'tools/start.test.mjs']
    const named = new Set(['tools/start.test.mjs'])
    const reached = importClosure(root, files, [...named])

    const verdict = selfCheckVerdicts({ files: judged, named, reached, recorded: new Map() })
    assert.deepEqual(verdict.reading, {
        files: 3,
        covered: 1,
        imported: 1,
        owned: 0,
        recorded: 0,
        viaImport: [{ file: 'tools/harness.test.mjs', from: 'tools/start.test.mjs', line: 1 }],
    })
    // The reading is the report's three states: started by a plan, started through an import (with
    // who reads it), and neither -- and only the third is a problem.
    assert.equal(verdict.problems.length, 1)
    assert.match(verdict.problems[0], /^tools\/orphan\.test\.mjs: no plan names it/)
    assert.match(verdict.problems[0], /no file a plan starts imports it/)

    // A helper cannot be parked in SELF_CHECK_EXCEPTIONS instead: it is started, so a recorded entry
    // is stale and the ledger says which file reads it.
    const recorded = new Map([['tools/harness.test.mjs', { file: 'tools/harness.test.mjs', reason: 'a fixture' }]])
    const withEntry = selfCheckVerdicts({ files: judged, named, reached, recorded })
    assert.equal(withEntry.reading.recorded, 0)
    assert.match(withEntry.problems[0], /tools\/start\.test\.mjs imports it \(line 1\); remove the entry/)
    assert.equal(withEntry.problems.length, 2)
})

test('a self-check that carries the name of a tool is run by a change of the tool', () => {
    const verdict = selfCheckVerdicts({ files: ['tools/a-split.test.mjs'], named: new Set(), reached: new Map(), recorded: new Map(), owned: new Set(['tools/a-split.test.mjs']) })
    assert.deepEqual(verdict.problems, [])
    assert.equal(verdict.reading.owned, 1)
    const files = ['scripts/a.mjs', 'scripts/a-b.mjs', 'scripts/a.test.mjs', 'test/tools/a-split.test.mjs', 'test/tools/a-b-deep.test.mjs', 'test/tools/c.test.mjs']
    assert.deepEqual(selfTestsFor(['scripts/a.mjs'], files), ['scripts/a.test.mjs', 'test/tools/a-split.test.mjs'])
    assert.deepEqual(selfTestsFor(['scripts/a-b.mjs', 'test/tools/c.test.mjs'], files), ['test/tools/a-b-deep.test.mjs', 'test/tools/c.test.mjs'])
})
