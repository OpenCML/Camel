// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The shared child-process functions start their children with the window hidden, keep what the
// caller asked for, and read the (command, args?, options?) forms the way node:child_process does.

import assert from 'node:assert/strict'
import { test } from 'node:test'

import { execFile, execFileSync, execSync, spawnSync } from '../../scripts/lib/child-process.mjs'

test('spawnSync with arguments runs the command and returns its output', () => {
    const run = spawnSync(process.execPath, ['-e', 'process.stdout.write("ok")'], { encoding: 'utf8' })
    assert.equal(run.status, 0)
    assert.equal(run.stdout, 'ok')
})

test('spawnSync without arguments takes the second place as the options', () => {
    const run = spawnSync(`"${process.execPath}" -e "process.stdout.write('shell')"`, { shell: true, encoding: 'utf8' })
    assert.equal(run.status, 0)
    assert.equal(run.stdout, 'shell')
})

test('execFileSync and execSync pass the caller options through', () => {
    assert.equal(execFileSync(process.execPath, ['-e', 'process.stdout.write("f")'], { encoding: 'utf8' }), 'f')
    assert.equal(execSync(`"${process.execPath}" -e "process.stdout.write('s')"`, { encoding: 'utf8' }), 's')
})

test('execFile takes its callback in any of the later places', async () => {
    const out = await new Promise((resolve, reject) =>
        execFile(process.execPath, ['-e', 'process.stdout.write("cb")'], (error, stdout) => (error ? reject(error) : resolve(stdout))),
    )
    assert.equal(out, 'cb')
})
