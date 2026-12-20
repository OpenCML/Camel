#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading behind `scripts/check-node-kind-switch.mjs`: a switch over the stored kind is found
 * however the source spelled the name, and a switch outside the kinds' own home is still a
 * crossing.
 *
 * Each sample is a translation unit of its own, read with `--sample` so no build's compile
 * commands are needed: the point of the check is the AST, and the AST of a standalone file is the
 * same AST a build produces for the same code. The four spellings below are the four ways a
 * `case` label reaches the same enumerator -- bare, qualified, through an alias, and through
 * `using enum` -- and the arm count is what proves they all arrive.
 */

import { test } from 'node:test'
import assert from 'node:assert/strict'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { mayHoldSwitch } from '../../scripts/lib/kind-prefilter.mjs'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const TOOL = path.join(ROOT, 'scripts', 'check-node-kind-switch.mjs')
const PREFILTER_FIXTURES = path.join(ROOT, 'test', 'fixtures', 'node-kind-prefilter')
const KERNEL_UNIT = 'src/kernel/runtime/rules.cpp'

const HEADER = `
namespace camel::runtime {
enum class GCNodeKind { Value, Wall, Dead, Program };
}
`

const sample = (body) => `${HEADER}\n${body}\n`

const SAMPLES = {
    'bare': sample(`
int f(camel::runtime::GCNodeKind kind) {
    switch (kind) {
    case camel::runtime::GCNodeKind::Value: return 1;
    case camel::runtime::GCNodeKind::Wall: return 2;
    case camel::runtime::GCNodeKind::Dead: return 3;
    case camel::runtime::GCNodeKind::Program: return 4;
    }
    return 0;
}`),
    'alias': sample(`
using K = camel::runtime::GCNodeKind;
int f(K kind) {
    switch (kind) {
    case K::Value: return 1;
    case K::Wall: return 2;
    case K::Dead: return 3;
    case K::Program: return 4;
    }
    return 0;
}`),
    'using-enum': sample(`
using enum camel::runtime::GCNodeKind;
int f(camel::runtime::GCNodeKind kind) {
    switch (kind) {
    case Value: return 1;
    case Wall: return 2;
    case Dead: return 3;
    case Program: return 4;
    }
    return 0;
}`),
    'namespace-alias': sample(`
namespace rt = camel::runtime;
int f(rt::GCNodeKind kind) {
    switch (kind) {
    case rt::GCNodeKind::Value: return 1;
    case rt::GCNodeKind::Wall: return 2;
    case rt::GCNodeKind::Dead: return 3;
    case rt::GCNodeKind::Program: return 4;
    }
    return 0;
}`),
}

const withTempSample = (name, text, body) => {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'node-kind-switch-'))
    const file = path.join(dir, `${name}.cpp`)
    fs.writeFileSync(file, text, 'utf8')
    try {
        return body(file)
    } finally {
        fs.rmSync(dir, { recursive: true, force: true })
    }
}

const run = (args) =>
    execFileSync(process.execPath, [TOOL, ...args], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })

const status = (args) => {
    try {
        const stdout = execFileSync(process.execPath, [TOOL, ...args], {
            encoding: 'utf8',
            stdio: ['ignore', 'pipe', 'pipe'],
        })
        return { code: 0, stdout }
    } catch (error) {
        return { code: error.status, stdout: (error.stdout ?? '').toString(), stderr: (error.stderr ?? '').toString() }
    }
}

test('every spelling of the stored kind names the same four arms', () => {
    for (const [name, text] of Object.entries(SAMPLES)) {
        withTempSample(name, text, (file) => {
            const stdout = run(['--sample', file])
            assert.match(stdout, /1 switch\(es\)/, `${name}: one switch`)
            assert.match(stdout, /4 arm\(s\)/, `${name}: four arms, whatever the spelling`)
        })
    }
})

test('a switch over the stored kind outside the kinds home is a crossing', () => {
    withTempSample('outside', SAMPLES['bare'], (file) => {
        const bare = status(['--sample', file])
        assert.equal(bare.code, 0, 'the reporting form exits 0')
        assert.match(bare.stdout, /home no/, 'a sample outside the tree is outside the home')

        const enforced = status(['--sample', file, '--enforce'])
        assert.equal(enforced.code, 1, '--enforce refuses a crossing')
    })
})

test('the reading is the same twice, byte for byte', () => {
    withTempSample('twice', SAMPLES['using-enum'], (file) => {
        const first = run(['--sample', file])
        const second = run(['--sample', file])
        const digest = (text) => createHash('sha256').update(text).digest('hex')
        assert.equal(digest(first), digest(second))
    })
})

test('the ownership table is validated: a row naming a file the tree does not have is refused', () => {
    const table = path.join(ROOT, 'scripts', 'home-ownership.json')
    const original = fs.readFileSync(table, 'utf8')
    try {
        const broken = JSON.parse(original)
        broken.splits['src/kernel/runtime/graph.cpp'].fragments.push('src/kernel/runtime/does_not_exist.cpp')
        fs.writeFileSync(table, JSON.stringify(broken, null, 2) + '\n', 'utf8')
        withTempSample('validation', SAMPLES['bare'], (file) => {
            const result = status(['--sample', file])
            assert.equal(result.code, 2, 'a table row without a file is a reading that cannot be taken')
            assert.match(result.stderr, /does_not_exist\.cpp/, 'the complaint names the row')
        })
    } finally {
        fs.writeFileSync(table, original, 'utf8')
    }
})

// ---- the prefilter: a unit is skipped only when it can prove there is nothing to read ------------
//
// The unit that names the kind through an alias and a macro is the case this must not lose: its own
// text holds neither spelling (the header it includes holds both), so a prefilter that read only the
// unit would skip the one unit the reading exists to find -- and the output would look like a
// smaller reading, which is exactly what success would look like.
const prefilterFlags = ['-I', path.join(PREFILTER_FIXTURES, 'include')]
const prefilterUnit = (name) => path.join(PREFILTER_FIXTURES, name)

test('a unit whose own text names no kind is still read when a header it includes does', () => {
    const unit = prefilterUnit('alias-unit.cpp')
    assert.doesNotMatch(fs.readFileSync(unit, 'utf8'), /GCNodeKind|node_kind/, 'the fixture names neither spelling itself')
    assert.equal(mayHoldSwitch(ROOT, unit, prefilterFlags), true, 'the switch is real and the header names it')
})

test('a unit that names no kind and includes no header that does is not read', () => {
    assert.equal(mayHoldSwitch(ROOT, prefilterUnit('quiet-unit.cpp'), prefilterFlags), false)
})

test('an include the flags cannot resolve keeps the unit instead of skipping it', () => {
    assert.equal(mayHoldSwitch(ROOT, prefilterUnit('alias-unit.cpp'), []), true, 'an unread include graph is doubt, not absence')
})

// ---- the cache and the lanes, read through the tool on a unit of the tree ------------------------
//
// A unit of the tree is the only unit a compile_commands may name (the reading only covers `src/`),
// so the cache is measured on a real one. Three runs of the same unit: cold, warm, and uncached. The
// findings have to be one text, because a cached answer that differed would be a second reading.
const KERNEL_INCLUDES = () => {
    const flags = ['-std=c++23']
    const walk = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            if (!entry.isDirectory()) continue
            const full = path.join(dir, entry.name)
            if (entry.name === 'include') flags.push('-I', full.split(path.sep).join('/'))
            walk(full)
        }
    }
    walk(path.join(ROOT, 'src'))
    return flags
}

const forward = (one) => one.split(path.sep).join('/')

function compileCommands(units) {
    const list = Array.isArray(units) ? units : [units]
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'node-kind-switch-cc-'))
    const file = path.join(dir, 'compile_commands.json')
    const argumentsOf = ['clang++', ...KERNEL_INCLUDES()]
    fs.writeFileSync(
        file,
        JSON.stringify(
            list.map((unit) => ({ directory: forward(ROOT), file: forward(path.join(ROOT, unit)), arguments: argumentsOf })),
        ),
    )
    return { dir, file }
}

const readTool = (args, env) => {
    const run = spawnSync(process.execPath, [TOOL, ...args], { encoding: 'utf8', env: { ...process.env, ...env } })
    return { code: run.status, stdout: run.stdout ?? '', stderr: run.stderr ?? '' }
}

// What a reading found, without the two lines that say how it was taken: whether units were skipped
// and whether an answer came from the cache are not findings.
const findingsOf = (text) =>
    text
        .split('\n')
        .filter((line) => line !== '' && !/^check-node-kind-switch: (cache |prefilter:)/.test(line))
        .map((line) => line.replace(/ \(units whose text[^)]*\)/, ''))
        .join('\n')

test('the cache answers the second run, --no-cache does not, and the reading is one text', () => {
    const cache = fs.mkdtempSync(path.join(os.tmpdir(), 'node-kind-switch-cache-'))
    const cc = compileCommands(KERNEL_UNIT)
    const env = { CML_NODE_KIND_SWITCH_CACHE: cache }
    try {
        const lanes = readTool(['--compile-commands', cc.file, '--jobs', '2'], env)
        assert.equal(lanes.code, 0, lanes.stderr)
        assert.match(lanes.stderr, /1 unit\(s\): 1 read, 0 without GCNodeKind, 0 unreadable/)
        assert.match(lanes.stdout, /node_kind\.h: 1 switch\(es\), 12 arm\(s\)/, 'the header the unit includes is the row')
        assert.match(lanes.stdout, /cache 0 hit\(s\), 1 miss\(es\)/)
        const warm = readTool(['--compile-commands', cc.file], env)
        assert.equal(warm.code, 0, warm.stderr)
        assert.match(warm.stdout, /cache 1 hit\(s\), 0 miss\(es\)/)
        const uncached = readTool(['--compile-commands', cc.file, '--no-cache'], env)
        assert.equal(uncached.code, 0, uncached.stderr)
        assert.match(uncached.stdout, /cache off \(--no-cache\): 1 unit\(s\) read/)
        assert.equal(findingsOf(warm.stdout), findingsOf(lanes.stdout), 'a cached answer is the reading that was taken')
        assert.equal(findingsOf(uncached.stdout), findingsOf(lanes.stdout), 'the lanes and the cache change nothing')
    } finally {
        fs.rmSync(cache, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
        fs.rmSync(cc.dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
    }
})

test('the prefilter loses nothing: the default reading and --all-units are one text', () => {
    // The prefilter is a saving, so it has to be a saving with nothing behind it: the units it skips
    // are read in full with `--all-units`, and if the two readings differed the prefilter would be a
    // judgement wearing a saving's clothes. The set is chosen to hold both kinds of unit -- one whose
    // switch is reached through a header, and two the prefilter skips.
    const cc = compileCommands([KERNEL_UNIT, 'src/kernel/core/operator_traits.cpp', 'src/kernel/core/global_config.cpp'])
    try {
        const filtered = readTool(['--compile-commands', cc.file, '--no-cache', '--jobs', '3'])
        const all = readTool(['--compile-commands', cc.file, '--no-cache', '--jobs', '3', '--all-units'])
        assert.equal(filtered.code, 0, filtered.stderr)
        assert.equal(all.code, 0, all.stderr)
        assert.match(filtered.stdout, /prefilter: [1-9][0-9]* unit\(s\) not dumped/, 'this set holds units the prefilter skips')
        assert.match(all.stdout, /prefilter: 0 unit\(s\) not dumped/, '--all-units dumps everything')
        assert.match(all.stderr, /3 unit\(s\): 3 read, \d+ without GCNodeKind, 0 unreadable/)
        assert.equal(findingsOf(all.stdout), findingsOf(filtered.stdout), 'a skipped unit held no finding')
    } finally {
        fs.rmSync(cc.dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
    }
})

test('a change to the tool makes every cached answer a miss', () => {
    const cache = fs.mkdtempSync(path.join(os.tmpdir(), 'node-kind-switch-cache-'))
    const cc = compileCommands(KERNEL_UNIT)
    const env = { CML_NODE_KIND_SWITCH_CACHE: cache }
    const original = fs.readFileSync(TOOL, 'utf8')
    try {
        assert.equal(readTool(['--compile-commands', cc.file], env).code, 0)
        assert.match(readTool(['--compile-commands', cc.file], env).stdout, /cache 1 hit\(s\)/)
        // The tool's own text is part of every key: a reader that changed must not be answered by the
        // rows of the reader before it. The comment is the smallest change a version can be.
        fs.writeFileSync(TOOL, `${original}// a comment no reader but the key looks at\n`, 'utf8')
        const after = readTool(['--compile-commands', cc.file], env)
        assert.equal(after.code, 0, after.stderr)
        assert.match(after.stdout, /cache 0 hit\(s\), 1 miss\(es\)/, 'a changed tool reads again')
        assert.equal(findingsOf(after.stdout), findingsOf(readTool(['--compile-commands', cc.file, '--no-cache'], env).stdout))
    } finally {
        fs.writeFileSync(TOOL, original, 'utf8')
        fs.rmSync(cache, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
        fs.rmSync(cc.dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
    }
})
test('a compile command is split the way the shell that ran it split it', async () => {
    const { shellWords } = await import('../../scripts/lib/shell-words.mjs')
    // What CMake writes for a quoted definition and an include path with a space in it.
    assert.deepEqual(shellWords(String.raw`clang -DNAME=\"text\" "-I/a b" -c f.cpp`), [
        'clang',
        '-DNAME="text"',
        '-I/a b',
        '-c',
        'f.cpp',
    ])
    assert.deepEqual(shellWords(String.raw`x 'a\b' "" y`), ['x', String.raw`a\b`, '', 'y'])
})
