// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// `scripts/work.mjs --check`: the gate's question about `internal/work`, asked with the one reader
// (`internal/tools/camel-oversight/items.js`) and answered as `file:line:column` when a file is outside the
// subset that reader takes. The negative case is the shape that took four items out of the channel's table:
// an array spread over lines, which is legal TOML and unreadable to the reader. The positive case is the
// same item written in the subset. Both run against throw-away repositories (`--root`), so the check reads
// a tree of its own and nothing in the checkout is touched.
// Run with `node test/tools/work-check.test.mjs`.

import './git-env.mjs';
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const work = path.resolve(here, '../../scripts/work.mjs')

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const env = {
    ...process.env,
    GIT_AUTHOR_NAME: 'work-check',
    GIT_AUTHOR_EMAIL: 'work-check@example.invalid',
    GIT_COMMITTER_NAME: 'work-check',
    GIT_COMMITTER_EMAIL: 'work-check@example.invalid',
}
const git = (root, args) => spawnSync('git', ['-C', root, ...args], { encoding: 'utf8', env })

/// A throw-away repository holding one item, whose `item.toml` is the text given.
function repository(itemToml) {
    const root = tempDir('work-check-')
    const dir = path.join(root, 'internal', 'work', 'fixture')
    fs.mkdirSync(dir, { recursive: true })
    fs.writeFileSync(path.join(dir, 'item.toml'), itemToml)
    fs.writeFileSync(path.join(dir, 'history.md'), '# fixture\n')
    git(root, ['init', '-q'])
    git(root, ['add', '-A'])
    git(root, ['commit', '-q', '-m', 'a fixture item'])
    return root
}

const runCheck = (root) => spawnSync(process.execPath, [work, '--check', '--no-fetch', '--root', root], { encoding: 'utf8' })

// ---- an array spread over lines is refused, with where the reader stopped ---------------------
{
    const spread = repository(
        [
            'title = "fixture"',
            'owner = "coordinator"',
            'stage = "讨论"',
            'branches = [',
            '  "lane/fixture",',
            ']',
            'criteria = []',
            'links = []',
            '',
        ].join('\n'),
    )
    const out = runCheck(spread)
    const text = `${out.stdout}${out.stderr}`
    const where = text.match(/internal\/work\/fixture\/item\.toml:(\d+):(\d+)/)
    check('an item file with the array spread over lines exits 1', out.status === 1, `exit ${out.status}: ${text}`)
    check(
        'the refusal names the file, the line and the column',
        Boolean(where) && Number(where[1]) > 1 && Number(where[2]) > 0,
        text,
    )
    check('the refusal carries the reader\'s own sentence for the subset', /array/i.test(text), text)
    fs.rmSync(spread, { recursive: true, force: true })
}

// ---- a file written in the subset is accepted, with the one line it prints -------------------
{
    const legal = repository(
        ['title = "fixture"', 'owner = "coordinator"', 'stage = "讨论"', 'branches = []', 'criteria = ["a"]', 'links = []', ''].join('\n'),
    )
    const out = runCheck(legal)
    check('a file inside the subset exits 0', out.status === 0, `exit ${out.status}: ${out.stdout}${out.stderr}`)
    check('an accepted check prints its one line', /^work: 1 item\(s\) read$/m.test(out.stdout), out.stdout)
    fs.rmSync(legal, { recursive: true, force: true })
}

// A check that ends in an uncaught error is still a process exit: the temporary-directory
// contract removes the directory of a child that dies that way.
{
    const probe = tempDirExitProbe({ fail: 'throw' })
    check('a failing child removes its temporary directory', probe.status === 1 && probe.removed, probe.out)
}

console.log(`work-check: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 && checks > 0 ? 0 : 1)
