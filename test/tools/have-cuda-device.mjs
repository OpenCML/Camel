#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Precondition of the tests that need CUDA device N to be there
// (`skip_unless = ["node", "test/tools/have-cuda-device.mjs", "0"]`).
//
// The probe asks the question through the surface that existed before `--devices`: a program
// that prints `tiles:available()` and runs with no options, so a broken `--devices` cannot make
// the test skip instead of fail, and the skip's reason can name the device that was wanted.
// Exit 0 where the device is there, 1 with the reason elsewhere.
// `--profile` also asks the same install to record counters and recognizes its explicit refusal.

import os from 'node:os'
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const ordinal = process.argv[2] || '0'
const requiresProfile = process.argv.includes('--profile')
const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const camel = path.join(home, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-device-'))
const source = path.join(dir, 'probe.cml')
// `main` declares no return type on purpose: a declared one is the ask for the value to be
// written (design principles 10.6), so standard output would be `true` and then `0`, and the
// whole-stdout comparison below would answer no on a host that has the device.
fs.writeFileSync(
    source,
    'import { available } from tiles\nfunc main() sync {\n    println(available())\n    return 0\n}\n',
)
const proc = spawnSync(camel, [source, ...(requiresProfile ? ['std::profile'] : []), 'std::nvm'], {
    cwd: ROOT,
    env: { ...process.env, CAMEL_HOME: home },
    encoding: 'utf8',
    timeout: 120000,
})
fs.rmSync(dir, { recursive: true, force: true })
if (proc.error) {
    console.log(`cannot run ${camel}: ${proc.error.message}`)
    process.exit(1)
}
if (proc.status !== 0) {
    const output = `${proc.stdout || ''}${proc.stderr || ''}`.trim().split('\n')[0]
    console.log(`tiles:available() exited ${proc.status}: ${output}`)
    process.exit(1)
}
const stdout = (proc.stdout || '').trim()
if ((requiresProfile ? stdout.split(/\r?\n/)[0] : stdout) !== 'true') {
    console.log(`CUDA device ${ordinal} is not available (tiles:available() is false)`)
    process.exit(1)
}
const stderr = proc.stderr || ''
if (requiresProfile && !stdout.includes('PROFILE camel') &&
    stderr.includes('profile not recorded:') && stderr.includes('kept only by a profile build')) {
    console.log('CUDA profile counters require a profile build (npm run profile)')
    process.exit(1)
}
process.exit(0)
