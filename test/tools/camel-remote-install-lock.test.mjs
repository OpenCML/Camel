// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The install lock's wiring, and that the descriptor really reaches collect-out.
 *
 * The run shell opens the install lock on descriptor 5; the build scripts have to name that
 * descriptor in collect-out's stdio, because Node does not carry a descriptor above stderr into a
 * child through `stdio: 'inherit'`. The static checks pin the host's direct build command and the
 * one helper that builds the stdio; the probe starts a child through the same helper with a file
 * inherited as descriptor 5 and checks that the child writes to that file. A build script that
 * went back to `npm` or to `stdio: 'inherit'` fails here instead of only contradicting a text check.
 *
 * Usage: node test/tools/camel-remote-install-lock.test.mjs
 */

import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const read = (name) => fs.readFileSync(path.join(root, name), 'utf8')

const runScript = read('internal/tools/camel-remote.ps1')
const common = read('scripts/common.js')

assert.match(
    runScript,
    /\$buildCmd = if .*node scripts\/debug\.js.*node scripts\/profile\.js.*node scripts\/build\.js/s,
    'the host starts the build script directly, with the words the build takes'
)
assert.doesNotMatch(runScript, /\$buildCmd = if[^\n]*npm run/, 'the host does not run the build through npm')

for (const script of ['build', 'debug', 'profile']) {
    const text = read(`scripts/${script}.js`)
    assert.match(text, new RegExp(`collectOut\\('${script}'\\)`), `scripts/${script}.js runs collect-out through the helper`)
    assert.doesNotMatch(text, /collect-out\.js/, `scripts/${script}.js has no collect-out started without the helper`)
}

assert.match(common, /export function installLockStdio/, 'the stdio helper exists')
assert.match(common, /CAMEL_INSTALL_LOCK_FD/, 'the helper reads the descriptor variable')
assert.match(common, /stdio\.push\(fd\)/, 'the helper names the descriptor in the child stdio')
assert.match(common, /export function collectOut/, 'the build scripts share one collect-out runner')

const probe = spawnSync(process.execPath, [path.join(root, 'test', 'tools', 'camel-remote-install-lock-probe.mjs')], {
    encoding: 'utf8',
    timeout: 60000,
})
assert.equal(probe.status, 0, `the descriptor probe failed:\n${probe.stderr || ''}${probe.stdout || ''}`)
assert.match(probe.stdout, /fd 5 reached the child of the build script collect-out call/)

console.log('camel-remote install lock: the host starts the build scripts directly and descriptor 5 reaches collect-out\'s child')
