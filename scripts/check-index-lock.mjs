#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// camel-index-lock: a git process holding the checkout's index lock for longer than a merge takes.
//
// The lock is normal for the few seconds a merge or a commit holds it. It is not normal for a reader:
// the git panel reads the working tree every time it draws, and a reader that refreshes the index takes
// the lock, so a merge can be refused by something that is only looking. This reports the lock when it
// has been held long enough that no single git command explains it.

import { statSync } from 'node:fs'
import { join } from 'node:path'
import { parseOptions } from './lib/args.mjs'
import { execFileSync } from './lib/child-process.mjs'

const LIMIT_SECONDS = 120

const cli = parseOptions(process.argv.slice(2), {
    label: 'check-index-lock',
    usage: 'node scripts/check-index-lock.mjs [--root <dir>]',
    options: [{ name: '--root', value: true }],
})
const root = cli.value('--root', process.cwd())
const lock = join(root, '.git', 'index.lock')

let ageSeconds = null
try {
    ageSeconds = (Date.now() - statSync(lock).mtimeMs) / 1000
} catch {
    console.log(`index-lock: no lock in ${root}`)
    process.exit(0)
}

if (ageSeconds <= LIMIT_SECONDS) {
    console.log(`index-lock: held ${ageSeconds.toFixed(0)} s, within the ${LIMIT_SECONDS} s a single command takes`)
    process.exit(0)
}

let holders = ''
try {
    holders = execFileSync('wmic', ['process', 'where', "name='git.exe'", 'get', 'ProcessId,CommandLine'], { encoding: 'utf8' })
        .split(/\r?\n/).map((line) => line.trim()).filter((line) => line && line !== 'CommandLine ProcessId').join(' | ')
} catch {
    holders = '(could not read the process list)'
}

console.log(`index-lock: held ${ageSeconds.toFixed(0)} s in ${root}, longer than any single git command takes`)
console.log(`index-lock: holders ${holders || '(none named git)'}`)
console.log('index-lock: a reader that refreshes the index takes this lock, so look for one before blaming a merge')
process.exit(1)