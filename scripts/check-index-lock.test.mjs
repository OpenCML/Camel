// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-check of `scripts/check-index-lock.mjs`: the lock is found where git keeps it for the tree --
 * in a linked worktree that is the worktree's own git directory -- and a tree git cannot be asked about
 * is an error, not "no lock".
 */
import '../test/tools/git-env.mjs'
import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const TOOL = path.join(HERE, 'check-index-lock.mjs')

let failed = 0
function check(name, ok, detail = '') {
    if (!ok) failed++
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}
function git(cwd, ...args) {
    const ran = spawnSync('git', args, { cwd, encoding: 'utf8', windowsHide: true })
    if (ran.status !== 0) throw new Error(`git ${args.join(' ')}: ${ran.stderr}`)
    return ran.stdout.trim()
}
function lockTool(root) {
    return spawnSync(process.execPath, [TOOL, '--root', root], { encoding: 'utf8', timeout: 30000 })
}
function old(file) {
    fs.writeFileSync(file, '')
    const past = new Date(Date.now() - 600 * 1000)
    fs.utimesSync(file, past, past)
}

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-index-lock-'))
try {
    const main = path.join(work, 'main')
    fs.mkdirSync(main)
    git(main, 'init', '--quiet')
    git(main, '-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '--quiet', '--allow-empty', '-m', 'one')
    const linked = path.join(work, 'linked')
    git(main, 'worktree', 'add', '--quiet', '--detach', linked)

    check('no lock reads as no lock', lockTool(main).stdout.includes('no lock') && lockTool(main).status === 0)

    const mainLock = path.resolve(main, git(main, 'rev-parse', '--git-path', 'index.lock'))
    old(mainLock)
    check('an old lock in a plain checkout is reported', lockTool(main).status === 1)
    fs.rmSync(mainLock)

    const linkedLock = path.resolve(linked, git(linked, 'rev-parse', '--git-path', 'index.lock'))
    check('the linked worktree keeps its lock outside its .git file', fs.statSync(path.join(linked, '.git')).isFile() && !linkedLock.startsWith(path.join(linked, '.git')))
    old(linkedLock)
    const found = lockTool(linked)
    check('an old lock in a linked worktree is found', found.status === 1, `${found.status} ${found.stdout}${found.stderr}`)
    check('the main checkout does not see the linked worktree lock', lockTool(main).status === 0)
    fs.rmSync(linkedLock)

    const plain = path.join(work, 'not-a-repo')
    fs.mkdirSync(plain)
    const unknown = lockTool(plain)
    check('a directory git cannot be asked about is an error', unknown.status === 2, `${unknown.status} ${unknown.stdout}`)
} finally {
    fs.rmSync(work, { recursive: true, force: true })
}
process.exit(failed === 0 ? 0 : 1)
