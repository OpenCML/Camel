// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pre-push hook refuses a push whose JavaScript does not parse: a merge that kept both sides'
// copy of one declaration is a file that no longer loads, and nothing compiles the tools, the hooks
// or the oversight plugin to say so. The refusal names the file and gives node's own answer; the
// same push goes through once the file parses. A .js with top-level import lines is read as a
// module and one without as a script, so neither is refused for what it is.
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

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    process.stdout.write(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}\n`)
}

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-js-'))
const remote = path.join(sandbox, 'remote.git')
const work = path.join(sandbox, 'work')
const env = { ...process.env, HOME: sandbox, USERPROFILE: sandbox, GIT_CONFIG_NOSYSTEM: '1' }
env.GIT_AUTHOR_NAME = env.GIT_AUTHOR_EMAIL = env.GIT_COMMITTER_NAME = env.GIT_COMMITTER_EMAIL = 't@t'

function git(cwd, args) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', env })
    if (run.status !== 0) throw new Error(`git ${args.join(' ')}: ${(run.stderr || '').trim()}`)
    return run.stdout.trim()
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

// A module and a script that both parse, then a merge that kept two copies of one declaration.
fs.writeFileSync(path.join(work, 'module.js'), "import fs from 'node:fs'\nexport const read = (p) => fs.readFileSync(p)\n")
fs.writeFileSync(path.join(work, 'script.js'), "const fs = require('fs')\nmodule.exports = { fs }\n")
commit('a module and a script')
const clean = push()
check('a module .js and a script .js that parse are pushed', clean.status === 0, (clean.stderr || '').trim())

fs.writeFileSync(path.join(work, 'tool.mjs'), 'const merged = 1\nconst merged = 2\nexport default merged\n')
commit('a merge kept both copies')
const refused = push()
const text = refused.stderr || ''
check('a push whose JavaScript does not parse is refused', refused.status !== 0 && /JavaScript that does not parse: tool\.mjs/.test(text), text.trim())
check('the refusal gives node\'s answer against the file name', /tool\.mjs/.test(text) && /already been declared/.test(text), text.trim())

fs.writeFileSync(path.join(work, 'tool.mjs'), 'const merged = 2\nexport default merged\n')
commit('one copy kept')
const fixed = push()
check('the same push goes through once the file parses', fixed.status === 0, (fixed.stderr || '').trim())

// A push that creates a ref (a staging push to the build host) is read from the newest commit it
// shares with a published line (`integration` or `develop` of a remote), which this hook read when it
// was pushed: a file only that line carries is not this push's, a file the new ref adds is. With no
// published line known, the new ref is read whole.
fs.writeFileSync(path.join(work, 'old.mjs'), 'const a = 1\nconst a = 2\n')
commit('a file that does not parse, already on the published line')
git(work, ['update-ref', 'refs/remotes/origin/integration', git(work, ['rev-parse', 'HEAD'])])
fs.writeFileSync(path.join(work, 'new.mjs'), 'export const b = 1\n')
commit('a file the new ref adds')
const toNewRef = (ref) => spawnSync('git', ['-C', work, 'push', remote, `HEAD:${ref}`], { encoding: 'utf8', env })
const newRef = toNewRef('refs/camel-scratch/one')
check('a new ref is read from the published line it shares, so only what it adds is read', newRef.status === 0, (newRef.stderr || '').trim())
fs.writeFileSync(path.join(work, 'new.mjs'), 'export const b = 1\nexport const b = 2\n')
commit('the new ref adds a file that does not parse')
const newRefBroken = toNewRef('refs/camel-scratch/two')
check(
    'a new ref that adds a file that does not parse is refused, naming only that file',
    newRefBroken.status !== 0 && /JavaScript that does not parse: new\.mjs\s*$/m.test(newRefBroken.stderr || ''),
    (newRefBroken.stderr || '').trim(),
)
git(work, ['update-ref', '-d', 'refs/remotes/origin/integration'])
const noLine = toNewRef('refs/camel-scratch/three')
check('with no published line known, a new ref is read whole', noLine.status !== 0 && /does not parse:.*old\.mjs/.test(noLine.stderr || ''), (noLine.stderr || '').trim())

fs.rmSync(sandbox, { recursive: true, force: true })
process.stdout.write(`${checks - failed}/${checks} checks passed\n`)
process.exit(failed === 0 ? 0 : 1)
