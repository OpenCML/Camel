// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The commit that puts a promotion's per-case times on its record branch, and the property it exists
// for: the table is in the branch and never in a checkout. A test that only read the blob back would
// pass with the file also written into the worktree, so every case here asks both -- the branch
// carries the table, and the worktree is clean and lists no file of it.
//
// The failure path is asked the same way. A commit that cannot be made says so and leaves the working
// tree as it was: the reading is not worth a tree that later carries it into the branch that lands.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

import { commitDurationsOnBranch, fileOnRef } from '../../scripts/lib/durations-commit.mjs'

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

function git(cwd, ...args) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8' })
    return { code: run.status, out: (run.stdout || '').trim(), err: (run.stderr || '').trim() }
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'durations-commit-'))
const repo = path.join(root, 'repo')
fs.mkdirSync(path.join(repo, 'internal', 'reports'), { recursive: true })
fs.writeFileSync(path.join(repo, 'README.md'), 'the tree\n')
fs.writeFileSync(path.join(repo, 'internal', 'reports', 'kept.record.json'), '{}\n')
git(repo, 'init', '-q', '-b', 'work')
git(repo, 'config', 'user.email', 'selfcheck@example.invalid')
git(repo, 'config', 'user.name', 'selfcheck')
git(repo, 'add', '-A')
git(repo, 'commit', '-q', '-m', 'records')
const base = git(repo, 'rev-parse', 'HEAD').out
const reportPath = 'internal/reports/2026-12-09-promotion-9-durations.tsv'
const table = '# plan_id\tcase\tstatus\tchild_ms\tslot_ms\np\tone\tpass\t1\t2\np\ttwo\tpass\t3\t4\n'

// 1. The commit is made: the branch carries the table, the worktree does not.
{
    const sha = commitDurationsOnBranch({
        worktree: repo,
        base,
        reportPath,
        text: table,
        message: 'the per-case times of the reading',
    })
    const branch = 'record/promotion-9'
    git(repo, 'branch', '-f', branch, sha)
    check('the commit is on top of the records commit', git(repo, 'rev-parse', `${sha}^`).out === base, sha)
    check('the branch carries the table, line for line', fileOnRef(repo, branch, reportPath) === table.replace(/\n$/, ''), JSON.stringify(fileOnRef(repo, branch, reportPath)))
    check('the worktree lists no file of the table', git(repo, 'ls-files', '--', 'internal/reports/*durations*').out === '', git(repo, 'ls-files', '--', 'internal/reports/*durations*').out)
    check('the worktree is clean', git(repo, 'status', '--porcelain').out === '', git(repo, 'status', '--porcelain').out)
    check('the tree the commit names carries the table and the records it was built from', git(repo, 'ls-tree', '--name-only', `${sha}:internal/reports`).out.includes('kept.record.json'))
    check('the commit is not on the branch that lands', git(repo, 'rev-list', '--count', `${base}..${sha}`).out === '1', git(repo, 'rev-list', '--count', `${base}..${sha}`).out)
}

// 2. A commit that cannot be made: an index file in a directory that does not exist. The failure is
//    said, and the worktree and the branch are what they were.
{
    const before = git(repo, 'status', '--porcelain').out
    let threw = null
    try {
        commitDurationsOnBranch({
            worktree: repo,
            base,
            reportPath: 'internal/reports/2026-12-09-promotion-10-durations.tsv',
            text: table,
            message: 'the per-case times of the reading',
            indexFile: path.join(repo, 'no-such-directory', 'index'),
        })
    } catch (error) {
        threw = error.message
    }
    check('a commit that cannot be made says so', typeof threw === 'string' && threw.length > 0, String(threw))
    check('the worktree is still clean after the failure', git(repo, 'status', '--porcelain').out === before, git(repo, 'status', '--porcelain').out)
    check('the worktree still lists no file of the table', git(repo, 'ls-files', '--', 'internal/reports/*durations*').out === '', git(repo, 'ls-files', '--', 'internal/reports/*durations*').out)
    check('the branch that carries the reading is unchanged', !git(repo, 'ls-tree', '-r', '--name-only', 'record/promotion-9').out.includes('promotion-10'), git(repo, 'ls-tree', '-r', '--name-only', 'record/promotion-9').out)
}

fs.rmSync(root, { recursive: true, force: true })

console.log('')
console.log(`durations-commit.test: ${checks} checks, ${failed} failed`)
if (failed > 0) process.exit(1)