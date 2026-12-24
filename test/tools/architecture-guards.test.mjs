// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The section-7 guards of the architecture measure what they say, on samples whose answer is known.
 *
 * Each guard gets a case that must be counted and a case that must not, so a pattern that stops
 * matching, or starts matching a header path, is noticed here and not by a gate that reads zero.
 * `node --test test/tools/architecture-guards.test.mjs`
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'
import { fileURLToPath } from 'node:url'

const SCRIPTS = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../scripts')
const load = (name) => import(path.join(SCRIPTS, name).replace(/\\/g, '/').replace(/^([A-Za-z]):/, 'file:///$1:'))
const run = (name, args = []) =>
    spawnSync(process.execPath, [path.join(SCRIPTS, name), ...args], { encoding: 'utf8' })

/**
 * `guards.mjs` with `args`, on readings of the real tree that are taken once: the tests below ask what
 * the tool makes of the counts, and reading the whole source again gives the same counts.
 */
const readings = new Map()
async function runGuards(args) {
    const { main, runGuard } = await load('guards.mjs')
    const read = (script, more = []) => {
        const key = [script, ...more].join(' ')
        if (!readings.has(key)) readings.set(key, runGuard(script, more))
        return readings.get(key)
    }
    const said = { stdout: '', stderr: '' }
    const { log, error } = console
    console.log = (...words) => void (said.stdout += `${words.join(' ')}\n`)
    console.error = (...words) => void (said.stderr += `${words.join(' ')}\n`)
    try {
        return { status: main(args, read), ...said }
    } finally {
        Object.assign(console, { log, error })
    }
}

function tree(files) {
    const root = tempDir('guards-')
    for (const [name, text] of Object.entries(files)) {
        const full = path.join(root, name)
        fs.mkdirSync(path.dirname(full), { recursive: true })
        fs.writeFileSync(full, text)
    }
    return root
}

test('operator URIs: a built-in literal is found, an include and a comment are not', async () => {
    const { findUris } = await load('check-operator-uri-literals.mjs')
    const text = [
        '#include "camel/core/operator_table.h"',
        '  #  include "camel/runtime/graph.h"',
        '// "see :op/add_l" is a comment',
        '/* "std:op/mul_l" in a block comment */',
        'auto a = table.find("std:op/add_l");',
        'auto b = "tensor:matmul";',
        'auto c = "std:io/println"; // trailing',
        'auto d = camel::core::coreOperatorUri("op/enter");',
        'auto e = coreOperatorUri(path); // a name read from elsewhere is not spelled here',
    ].join('\n')
    assert.deepEqual(
        findUris(text).map((u) => [u.line, u.uri]),
        [
            [5, '"std:op/add_l"'],
            [7, '"std:io/println"'],
            [8, 'coreOperatorUri("op/enter")'],
        ],
    )
})

test('operator URIs: a business file is reported and a registry is not', () => {
    const root = tree({
        'src/backend/emit.cpp': '#include "camel/core/x.h"\nauto n = "std:op/add_l";\n',
        'src/backend/op_registry.cpp': 'auto n = "std:op/add_l";\n',
    })
    const out = run('check-operator-uri-literals.mjs', ['--path', path.join(root, 'src')])
    assert.equal(out.status, 0)
    assert.match(out.stdout, /emit\.cpp:2: "std:op\/add_l"/)
    assert.doesNotMatch(out.stdout, /op_registry/)
    assert.match(out.stdout, /guard-count: check-operator-uri-literals 1\n/)
    assert.equal(run('check-operator-uri-literals.mjs', ['--path', path.join(root, 'src'), '--enforce']).status, 1)
})

test('effect facts: two atoms in one statement are a finding, one atom is a reading', async () => {
    const { classify } = await load('check-effect-facts.mjs')
    const text = [
        'bool a = table.writesProgramState(op) || reachesOutside(cls);',
        'bool b = nodeMayFault(graph, ref);',
        '// writesProgramState reachesOutside in a comment',
        'auto s = "writesProgramState reachesOutside";',
    ].join('\n')
    const { findings, readings } = classify(text)
    assert.deepEqual(findings.map((f) => [f.line, f.symbol]).sort(), [
        [1, 'reachesOutside'],
        [1, 'writesProgramState'],
    ])
    assert.deepEqual(readings.map((r) => [r.line, r.symbol]), [[2, 'nodeMayFault']])
})

test('effect facts: the real tree is read (the atoms exist, so the check does not refuse)', () => {
    const out = run('check-effect-facts.mjs')
    assert.equal(out.status, 0, out.stderr)
    assert.match(out.stdout, /guard-count: check-effect-facts \d+\n/)
})

test('edge kinds: a call outside the semantic layer is reported', () => {
    // The two symbols the guard names are `orderInputsOf` / `syncInputsOf`: an order edge and a sync
    // edge became groups of a node's input run, and the readers of `orderEdges()` / `syncEdges()` moved
    // onto them (scripts/check-edge-kind-layer.mjs, "the number"). The sample is one of those names.
    const root = tree({ 'src/stdlib/x/use.cpp': 'void f(G& g, int r) { auto p = g.orderInputsOf(r); }\n' })
    const out = run('check-edge-kind-layer.mjs', ['--path', path.join(root, 'src')])
    assert.equal(out.status, 0, out.stderr)
    assert.match(out.stdout, /use\.cpp:1: orderInputsOf/)
    assert.match(out.stdout, /guard-count: check-edge-kind-layer 1\n/)
})

test('layer includes: an edge outside the table is hard, a downward and a system include are not', async () => {
    const { scanTree } = await load('check-layer-includes.mjs')
    const table = fs.readFileSync(path.join(SCRIPTS, '..', 'cmake', 'components.json'), 'utf8')
    const root = tree({
        'cmake/components.json': table,
        'src/stdlib/rewrite/CMakeLists.txt': 'add_camel_module(NAME rewrite SOURCES module.cpp)\n',
        'src/kernel/include/camel/utils/u.h': '#pragma once\n',
        'src/kernel/include/camel/execute/executor.h': '#pragma once\n',
        'src/parse/include/camel/parse/ast.h': '#pragma once\n',
        'src/stdlib/std/exec/ex.h': '#pragma once\n',
        'src/kernel/core/c.cpp':
            '#include "camel/utils/u.h"\n#include "camel/parse/ast.h"\n#include <vector>\n#include "nowhere.h"\n',
        'src/kernel/runtime/r.cpp': '#include "camel/execute/executor.h"\n',
        'src/compile/b.cpp': '#include "camel/utils/u.h"\n#include "ex.h"\n',
    })
    const { hard, debt, total, unresolved, problems } = scanTree(root)
    assert.deepEqual(
        hard.map((e) => `${e.from} ${e.fromUnit}->${e.toUnit}`).sort(),
        ['src/compile/b.cpp component:compiler->component:std', 'src/kernel/core/c.cpp component:kernel->component:compiler'],
    )
    assert.equal(debt, 0)
    assert.equal(problems.length, 0)
    assert.equal(total, 6)
    assert.equal(unresolved, 1)
    const out = run('check-layer-includes.mjs', ['--root', root])
    assert.equal(out.status, 1)
    assert.match(out.stdout, /guard-count: check-layer-includes 0\n/)
})

test('layer includes: the table debt is kernel layers, a module compiler include and a non-public std header', async () => {
    const table = fs.readFileSync(path.join(SCRIPTS, '..', 'cmake', 'components.json'), 'utf8')
    const root = tree({
        'cmake/components.json': table,
        'src/kernel/include/camel/runtime/graph.h': '#pragma once\n',
        'src/kernel/core/c.cpp': '#include "camel/runtime/graph.h"\n',
        'src/stdlib/rewrite/CMakeLists.txt': 'add_camel_module(NAME rewrite SOURCES module.cpp COMPILER)\n',
        'src/stdlib/rewrite/module.cpp':
            '#include "camel/compile/x.h"\n#include "src/stdlib/std/nvm/nodevm.h"\n',
        'src/compile/include/camel/compile/x.h': '#pragma once\n',
        'src/stdlib/std/nvm/nodevm.h': '#pragma once\n',
    })
    const out = run('check-layer-includes.mjs', ['--root', root])
    assert.equal(out.status, 0, out.stdout + out.stderr)
    assert.match(out.stdout, /kernel-internal: 1 include/)
    assert.match(out.stdout, /module-to-compiler: 1 include/)
    assert.match(out.stdout, /module-to-std-nonpublic: 1 include/)
    assert.match(out.stdout, /guard-count: check-layer-includes 3\n/)
})

test('layer names: the kernel and std name no compiler symbol outside a comment', async () => {
    const table = fs.readFileSync(path.join(SCRIPTS, '..', 'cmake', 'components.json'), 'utf8')
    const root = tree({
        'cmake/components.json': table,
        'src/stdlib/rewrite/CMakeLists.txt': 'add_camel_module(NAME rewrite SOURCES module.cpp)\n',
        'src/kernel/core/a.cpp': '// camel::compile::x is named only here\n/* camel::parse::y too */\nint a() { return 1; }\n',
        'src/stdlib/std/exec/b.cpp': 'int b() { return camel::compile::x(); }\n',
    })
    const { hard, debt } = (await load('check-layer-includes.mjs')).scanTree(root)
    assert.deepEqual(
        hard.map((e) => `${e.from} ${e.include}`),
        ['src/stdlib/std/exec/b.cpp camel::compile'],
    )
    assert.equal(debt, 0)
    const out = run('check-layer-includes.mjs', ['--root', root])
    assert.equal(out.status, 1)
    assert.match(out.stdout, /guard-count: check-layer-includes 0\n/)
})

test('guards: counts compare with the baseline, and a count above it is a new finding', async () => {
    const { parseCount, compare, compareCap, capsOf, GUARDS } = await load('guards.mjs')
    assert.equal(parseCount('g', 'x\nguard-count: g 12\ny\n'), 12)
    assert.equal(parseCount('g', 'guard-count: other 12\n'), null)
    assert.equal(compare(5, 4), 'new')
    assert.equal(compare(4, 4), 'same')
    assert.equal(compare(3, 4), 'better')
    assert.equal(compare(3, undefined), 'unbaselined')
    // A cap is a ceiling, not a debt: over it is the wall, at it is still a pass, under it a pass.
    assert.equal(compareCap(5, 4), 'over')
    assert.equal(compareCap(4, 4), 'at')
    assert.equal(compareCap(3, 4), 'under')
    const baseline = JSON.parse(fs.readFileSync(path.join(SCRIPTS, 'guards-baseline.json'), 'utf8'))
    for (const [name] of GUARDS) assert.equal(typeof baseline[name], 'number', `${name} has a baseline`)
    // The two counts of the internal tree are caps, and the file says so: no other entry is one.
    assert.deepEqual([...capsOf(baseline)].sort(), ['check-internal-files', 'check-internal-lines'])
    assert.equal(capsOf({}).size, 0)
})

test('guards: a cap is a fixed ceiling -- over it is red before --enforce, and a reading never writes it', async () => {
    // A cap is judged by the ceiling alone, so a plain run (no `--enforce`) is red above it: the number
    // names a size the tree may not pass. `--update-baseline` writes the baselines and leaves the caps
    // alone -- writing the reading back is the path the internal tree reached 1.12 million lines on.
    const root = tree({})
    const file = path.join(root, 'numbers.json')
    const numbers = {
        _caps: ['check-internal-files', 'check-internal-lines'],
        'check-edge-kind-layer': 1000000,
        'check-effect-facts': 0,
        'check-operator-uri-literals': 383,
        'check-layer-includes': 64,
        'check-internal-files': 1000000,
        'check-internal-lines': 1,
    }
    fs.writeFileSync(file, JSON.stringify(numbers))
    const over = await runGuards(['--baseline', file])
    assert.equal(over.status, 1, over.stdout)
    assert.match(over.stdout, /check-internal-files: \d+ .*under the cap 1000000/)
    assert.match(over.stdout, /check-internal-lines: \d+ .*OVER THE CAP 1 by \d+/)
    assert.match(over.stdout, /internal\/collab\/references\/dead-and-live-trees\.md/)
    await runGuards(['--baseline', file, '--update-baseline'])
    const after = JSON.parse(fs.readFileSync(file, 'utf8'))
    assert.equal(after['check-internal-lines'], 1, 'the cap is not written from the reading')
    assert.equal(after['check-internal-files'], 1000000, 'the other cap is not written either')
    assert.deepEqual(after._caps, numbers._caps, 'the names stay')
    assert.notEqual(after['check-edge-kind-layer'], 1000000, 'a baseline does follow the reading')
})

test('guards: the tool runs every guard, prints each count, and --enforce fails on a rise', async () => {
    const root = tree({ 'baseline.json': JSON.stringify({
        'check-edge-kind-layer': -1, // below any reading, so a tree with no finding still shows a rise
        'check-effect-facts': 0,
        'check-operator-uri-literals': 0,
        'check-layer-includes': 1000000,
        'check-pass-kernel-registrations': 0,
        'check-executor-factory-registrations': 0,
        'check-builtin-module-registrations': 0,
        'check-pass-call-operator-registrations': 0,
        'check-fact-kind-registrations': 0,
        'check-ruleset-module-surface': 1000000,
        'check-child-process-imports': 1000000,
        'check-internal-files': 1000000,
        'check-internal-lines': 100000000,
    }) })
    const file = path.join(root, 'baseline.json')
    const out = await runGuards(['--baseline', file])
    assert.equal(out.status, 0, out.stdout + out.stderr)
    assert.match(out.stdout, /check-edge-kind-layer: \d+ .*NEW FINDING/)
    assert.match(out.stdout, /check-layer-includes: \d+ .*below the baseline/)
    assert.match(out.stdout, /check-pass-kernel-registrations: \d+ .*at the baseline/)
    assert.match(out.stdout, /check-internal-files: \d+ .*below the baseline/)
    assert.match(out.stdout, /check-internal-lines: \d+ .*below the baseline/)
    assert.match(out.stdout, /check-ruleset-module-surface: \d+ .*below the baseline/)
    assert.equal((await runGuards(['--baseline', file, '--enforce'])).status, 1)
})

test('the internal tree is counted by its files and its lines of text', async () => {
    const { measure, lineCount } = await load('check-internal-size.mjs')
    // A last line without its newline is still a line; an empty file has none.
    assert.equal(lineCount(''), 0)
    assert.equal(lineCount('a\n'), 1)
    assert.equal(lineCount('a'), 1)
    assert.equal(lineCount('a\nb'), 2)
    assert.equal(lineCount('a\nb\n'), 2)
    const root = tree({
        'internal/README.md': '# a\n\nb\n',
        'internal/reports/one.cn.md': 'x\n',
        'internal/reports/picture.png': '\u0000\u0001binary',
        'docs/public.md': 'not internal\n',
    })
    // Three files under the internal tree, two of them text: the binary is a file and no lines, and the
    // page outside that tree is neither.
    assert.deepEqual(measure(root), { files: 3, lines: 4, binary: 1 })
})

test('a failing child removes its temporary directory', () => {
    const probe = tempDirExitProbe({ fail: 'throw' })
    assert.equal(probe.status, 1)
    assert.equal(probe.removed, true)
})
