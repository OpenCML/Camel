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
import { execFileSync } from '../../scripts/lib/child-process.mjs'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const TOOL = path.join(ROOT, 'scripts', 'check-node-kind-switch.mjs')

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