// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pre-push hook refuses a push that leaves a conflict marker in a line it sends, names the file
// and the line, and lets the same push through once the conflict is resolved. A whitespace problem
// is not a refusal -- `git diff --check` names those too, and a gate that stops a push over a
// trailing space is a gate people work around -- but the refusal says how many it left out, so that
// "the check is clean" and "this hook said nothing" cannot be read as the same sentence.
//
// The marker is git's own judgement (a line that begins with seven of its marker characters), so a
// sentence quoting one, or an indented one, is not a marker and is not refused.
//
// The pushes go to a throw-away bare repository in the temporary directory: the project's remote is
// never part of a test.

import './git-env.mjs';
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const hooks = path.join(root, 'scripts', 'hooks')
const hook = path.join(hooks, 'pre-push')

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    process.stdout.write(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}\n`)
}

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-markers-'))
const remote = path.join(sandbox, 'remote.git')
const work = path.join(sandbox, 'work')
const env = { ...process.env, HOME: sandbox, USERPROFILE: sandbox, GIT_CONFIG_NOSYSTEM: '1' }
env.GIT_AUTHOR_NAME = env.GIT_AUTHOR_EMAIL = env.GIT_COMMITTER_NAME = env.GIT_COMMITTER_EMAIL = 't@t'

function git(cwd, args) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', env })
    if (run.status !== 0) throw new Error(`git ${args.join(' ')}: ${(run.stderr || '').trim()}`)
    return run.stdout.trim()
}

// The shell git runs hooks with, for reading the hook itself: the one beside git first (a Windows
// checkout has no POSIX shell on PATH, and a `sh` there can be a WSL one that cannot open a Windows
// path), then whatever the platform calls `sh`.
function findShell() {
    const execPath = spawnSync('git', ['--exec-path'], { encoding: 'utf8' }).stdout.trim()
    const beside = path.resolve(execPath, '..', '..', '..', 'usr', 'bin', 'sh.exe')
    if (fs.existsSync(beside)) return beside
    for (const name of ['sh', 'bash']) {
        const probe = spawnSync(name, ['-c', 'exit 0'], { encoding: 'utf8' })
        if (!probe.error && probe.status === 0) return name
    }
    return null
}

function commit(message) {
    git(work, ['add', '-A'])
    git(work, ['commit', '--quiet', '-m', message])
}

function push() {
    return spawnSync('git', ['-C', work, 'push', remote, 'HEAD:refs/heads/main'], { encoding: 'utf8', env })
}

git(sandbox, ['init', '--bare', '--quiet', 'remote.git'])
git(sandbox, ['init', '--quiet', '--initial-branch=main', 'work'])
git(work, ['config', 'core.hooksPath', hooks])
fs.writeFileSync(path.join(work, 'base.txt'), 'base\n')
commit('base')

// A file the merge left conflicted, and a trailing space beside it: the refusal is about the first
// and has to say that the second was not counted.
fs.writeFileSync(
    path.join(work, 'conflicted.toml'),
    ['title = "x"', '<<<<<<< HEAD', 'branches = []', '||||||| 07b2f7f052', 'branches = []', '=======', 'branches = ["a"]', '>>>>>>> other', ''].join('\n'),
)
fs.writeFileSync(path.join(work, 'spaced.txt'), 'a line with a trailing space \n')
commit('a file the merge left conflicted')
const refused = push()
const text = `${refused.stdout}${refused.stderr}`
check('a push that sends a conflict marker is refused', refused.status !== 0 && /refusing to push HEAD at [0-9a-f]{40}/.test(text), text)
check(
    'the refusal names each file and its line',
    /refusing: leftover conflict marker in conflicted\.toml:2$/m.test(text) &&
        /refusing: leftover conflict marker in conflicted\.toml:4$/m.test(text) &&
        /refusing: leftover conflict marker in conflicted\.toml:6$/m.test(text) &&
        /refusing: leftover conflict marker in conflicted\.toml:8$/m.test(text),
    text,
)
check('the refusal says how many whitespace problems it did not count', /note: [1-9][0-9]* other whitespace problem\(s\) are in the same range/.test(text), text)
const remoteTip = spawnSync('git', ['-C', remote, 'rev-list', '--count', 'refs/heads/main'], { encoding: 'utf8', env })
check('the refused push left nothing on the remote', remoteTip.status !== 0, remoteTip.stdout + remoteTip.stderr)

// Resolved, the same push passes -- and the trailing space is still there, so a whitespace problem
// alone does not stop a push.
fs.writeFileSync(path.join(work, 'conflicted.toml'), 'title = "x"\nbranches = ["a"]\n')
commit('the merge resolved')
const allowed = push()
check('a push whose only problem is a trailing space passes', allowed.status === 0, `${allowed.stdout}${allowed.stderr}`)

// A page about markers is a page: the marker characters inside a sentence, indented, or six of `=`
// are not markers, and git does not name them.
fs.writeFileSync(
    path.join(work, 'notes.md'),
    ['a sentence that quotes `<<<<<<<` and `>>>>>>>` is a sentence', '  <<<<<<< indented is not a marker', '====== six of `=` is not a marker', ''].join('\n'),
)
commit('a page about markers')
const prose = push()
check('a page that quotes the markers is not refused', prose.status === 0, `${prose.stdout}${prose.stderr}`)

// The hook as the shell reads it: a syntax error would be a gate that never runs.
const shell = findShell()
const syntax = shell ? spawnSync(shell, ['-n', hook], { encoding: 'utf8' }) : null
check('the hook parses', syntax !== null && syntax.status === 0, shell ? `${syntax.stdout}${syntax.stderr}` : 'no sh and no sh beside git')

fs.rmSync(sandbox, { recursive: true, force: true })
process.stdout.write(`pre-push-markers: ${checks} checks, ${failed} failed\n`)
process.exit(failed === 0 && checks > 0 ? 0 : 1)
