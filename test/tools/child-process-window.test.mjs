// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The shared child-process functions are the one door a window is hidden at: every script in this
// repository starts its children through `scripts/lib/child-process.mjs`, and the default there is
// what keeps a console window off the desktop of whoever is using the workstation. What this test
// pins is that door and not a call site -- `hiddenOptions` is the function every wrapper below it
// merges its arguments into, so a child cannot be started without the hidden window unless its own
// caller names `windowsHide`. Visibility itself is not readable from inside the child: a console
// started with the hidden window still owns a console, it just has no window to show. So the reading
// is the options the start carries, plus one start through the shell form a build uses.

import assert from 'node:assert/strict'
import { test } from 'node:test'

import { hiddenOptions, spawnSync } from '../../scripts/lib/child-process.mjs'

test('every child started through the wrapper carries the hidden window', () => {
    assert.deepEqual(hiddenOptions(), { windowsHide: true })
})

test('what a caller asked for is kept, the hidden window added under it', () => {
    assert.deepEqual(hiddenOptions({ shell: true, encoding: 'utf8' }), {
        windowsHide: true,
        shell: true,
        encoding: 'utf8',
    })
})

test('a caller that names windowsHide itself wins, which is the whole of the escape', () => {
    assert.deepEqual(hiddenOptions({ windowsHide: false }), { windowsHide: false })
})

test('the shell form a build runs through starts from those same options', () => {
    const run = spawnSync(`"${process.execPath}" -e "process.stdout.write('shell')"`, { shell: true, encoding: 'utf8' })
    assert.equal(run.status, 0)
    assert.equal(run.stdout, 'shell')
})