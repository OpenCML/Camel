// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pre-push hook refuses a push that sends a line or card file nobody can read: a card file whose
// table gives one key twice stops every reader of the lines. What it reads is the commit that is
// pushed, not the working tree, and a card that only breaks a rule of writing goes through.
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

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-cards-'))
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
const tools = ['scripts/lines.mjs', 'scripts/lib/child-process.mjs', 'internal/tools/camel-oversight/lines.js', 'internal/tools/camel-oversight/package.json']
for (const file of tools) {
    if (!fs.existsSync(path.join(root, file))) continue
    fs.mkdirSync(path.dirname(path.join(work, file)), { recursive: true })
    fs.copyFileSync(path.join(root, file), path.join(work, file))
}
const line = path.join(work, 'internal/work/lines/one')
fs.mkdirSync(line, { recursive: true })
fs.writeFileSync(path.join(line, 'line.toml'), 'title = "one"\nkind  = "normal"\nrank  = 1\ndone  = ["it works"]\nnext  = ""\npause = ""\n')
const card = (work) => `[[card]]\nid = "C-1216-1"\ndo = "${work}"\ndone = "it is there"\n`
const cards = (text) => fs.writeFileSync(path.join(line, 'cards.toml'), text)

cards(card('long '.repeat(80)))
commit('a card longer than the rule allows')
const long = push()
check('a card that can be read is pushed, too long or not', long.status === 0, (long.stderr || '').trim())

cards(`${card('short')}after = ["C-1"]\n\nafter = ["C-1"]\n`)
commit('one key twice')
cards(card('short'))
const refused = push()
check(
    'a card file that cannot be read is refused by the commit that is pushed, with the file and the line',
    refused.status !== 0 && /cards\.toml:\d+: 'after' is given twice/.test(refused.stderr || ''),
    (refused.stderr || '').trim(),
)

commit('the key once')
const fixed = push()
check('the same push goes through once the file can be read', fixed.status === 0, (fixed.stderr || '').trim())

fs.rmSync(sandbox, { recursive: true, force: true })
process.stdout.write(`${checks - failed}/${checks} checks passed\n`)
process.exit(failed === 0 ? 0 : 1)
