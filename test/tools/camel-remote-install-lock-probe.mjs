// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The install lock descriptor is opened by the run shell, inherited by a build script, and named in
// collect-out's stdio by scripts/common.js#installLockStdio; this probe takes the same path an
// inherited descriptor takes -- a file opened by a parent, passed as descriptor 5 -- and checks that
// a child started with the helper's stdio writes to that file. A build script that started
// collect-out with `stdio: 'inherit'` would give it a descriptor of Node's own instead.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const common = pathToFileURL(path.join(repo, 'scripts', 'common.js')).href

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-install-lock-fd-'))
const lock = path.join(dir, 'install.lock')
const lockFd = fs.openSync(lock, 'a')
let result

const inner = `
import fs from 'node:fs'
fs.writeSync(5, 'fd 5 reached the child of the build script collect-out call\\n')
`
const middle = `
import { spawnSync } from 'node:child_process'
const { installLockStdio } = await import(${JSON.stringify(common)})
const run = spawnSync(process.execPath, ['--input-type=module', '-e', ${JSON.stringify(inner)}], {
    stdio: installLockStdio(),
    encoding: 'utf8',
})
process.exit(run.status ?? 1)
`

try {
    result = spawnSync(process.execPath, ['--input-type=module', '-e', middle], {
        stdio: ['ignore', 'pipe', 'pipe', 'ignore', 'ignore', lockFd],
        env: { ...process.env, CAMEL_INSTALL_LOCK_FD: '5' },
        encoding: 'utf8',
        timeout: 30000,
    })
} finally {
    fs.closeSync(lockFd)
}
const reached = fs.readFileSync(lock, 'utf8').includes('fd 5 reached')
fs.rmSync(dir, { recursive: true, force: true })
if (result.error || result.status !== 0 || !reached) {
    console.error(
        `install lock descriptor probe failed: status=${result.status} signal=${result.signal} reached=${reached}\n${result.stderr || ''}${result.stdout || ''}`
    )
    process.exit(1)
}
console.log('install lock descriptor: fd 5 reached the child of the build script collect-out call')
