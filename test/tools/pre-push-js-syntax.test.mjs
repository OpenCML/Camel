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

fs.rmSync(sandbox, { recursive: true, force: true })
process.stdout.write(`${checks - failed}/${checks} checks passed\n`)
process.exit(failed === 0 ? 0 : 1)
