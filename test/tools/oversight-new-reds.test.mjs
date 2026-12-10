// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The reader of the promotion records behind the `unfixed-new-red` reminder: it reads the promotion's own
// judgment (`comparison.new_reds` and `new_red_names` in the record) and drops the reds a card owns.
// What it must do, and
// what it did before: the entries `git ls-tree` returns carry the reports directory already, so a
// reader that prefixed it again asked git for the directory twice, which is
// nothing, and reported two tables that are on the line as tables that are not. The fixture is a real
// bare remote with a reader clone, because the fetch is half of the behaviour: a clone whose
// `origin/integration` is behind must still read the tables that were pushed after it.

import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = path.resolve(here, '../../internal/tools/camel-oversight')
const { measure } = await import(pathToFileURL(path.join(plugin, 'measure.js')).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-new-reds-'))
const git = (repo, args) => {
    const run = spawnSync('git', ['-c', 'user.name=fixture', '-c', 'user.email=fixture@example.com', ...args], {
        cwd: repo,
        encoding: 'utf8',
    })
    if (run.status !== 0) throw new Error(`git ${args.join(' ')}: ${run.stderr || run.stdout}`)
    return run.stdout.trim()
}
const write = (repo, name, text) => {
    const full = path.join(repo, name)
    fs.mkdirSync(path.dirname(full), { recursive: true })
    fs.writeFileSync(full, text)
}
const commit = (repo, note) => {
    git(repo, ['add', '-A'])
    git(repo, ['commit', '--quiet', '-m', note])
    return git(repo, ['rev-parse', 'HEAD'])
}

// One promotion is a record and the red table it names; the reader compares the newest pair with the
// pair before it, so the fixture carries two of them.
const promotion = (n, reds) => [
    [`internal/reports/2026-01-0${n === 128 ? 1 : 2}-promotion-${n}-reds.tsv`, ['plan\tcase'].concat(reds.map((one) => one.join('\t'))).join('\n') + '\n'],
    [
        `internal/reports/2026-01-0${n === 128 ? 1 : 2}-promotion-${n}.record.json`,
        `${JSON.stringify({ promotion: n, cases: 3, comparison: { new_reds: reds.length }, new_red_names: reds.map((one) => one.join(' ')) })}\n`,
    ],
]
// The reader takes the card functions and the back-end vocabulary from the line itself.
const repoRoot = path.resolve(here, '../..')
const LINE_FILES = ['scripts/lib/promotion-cards.mjs', 'scripts/lib/case-name-parts.mjs', 'test/vars.toml']

const bare = path.join(dir, 'origin.git')
fs.mkdirSync(bare)
git(bare, ['init', '--bare', '--quiet'])
const producer = path.join(dir, 'producer')
fs.mkdirSync(producer)
git(producer, ['init', '--quiet'])
git(producer, ['checkout', '--quiet', '-b', 'integration'])
write(producer, 'README.md', 'fixture\n')
for (const file of LINE_FILES) write(producer, file, fs.readFileSync(path.join(repoRoot, file), 'utf8'))
commit(producer, 'the line starts')
for (const [file, text] of promotion(128, [['a_plan', 'old_red']])) write(producer, file, text)
const atTtyEight = commit(producer, 'promotion 128 with one red')
git(producer, ['remote', 'add', 'origin', bare])
git(producer, ['push', '--quiet', 'origin', 'integration'])

const reader = path.join(dir, 'reader')
git(dir, ['clone', '--quiet', '--bare', bare, path.join(dir, 'unused.git')])
git(dir, ['clone', '--quiet', bare, reader])

// The tables of 129 reach the line after the clone: the reader's `origin/integration` is behind by
// exactly the commit that carries them, which is the shape the defect hid behind.
for (const [file, text] of promotion(129, [['b_plan', 'fresh_red']])) write(producer, file, text)
const atTip = commit(producer, 'promotion 129 with its own red')
git(producer, ['push', '--quiet', 'origin', 'integration'])
check('the reader starts behind the commit that carries 129', git(reader, ['rev-parse', 'origin/integration']) === atTtyEight)

const read = async () => {
    try {
        const m = await measure({ repo: reader })
        return m.newReds
    } catch (error) {
        return { unreadable: `measure threw: ${String(error.message ?? error).split('\n')[0]}` }
    }
}

const first = await read()
check('a table pushed after the clone is read, not called absent', !first.unreadable, JSON.stringify(first))
check(
    'the reading says which commit it read and which tables answered',
    first.read === atTip.slice(0, 10) &&
        JSON.stringify(first.tables) ===
            JSON.stringify(['internal/reports/2026-01-02-promotion-129.record.json']),
    JSON.stringify({ read: first.read, tables: first.tables, tip: atTip.slice(0, 10) }),
)
check(
    'the red 129 added and 128 did not have is the new red',
    first.promotion === 129 && JSON.stringify(first.reds) === JSON.stringify([['b_plan', 'fresh_red']]),
    JSON.stringify({ promotion: first.promotion, reds: first.reds }),
)

// Half a promotion: the record of 130 is on the line and its table is not. That is reported as the
// file that is missing, by name, not as "the tables are not on integration".
for (const [file, text] of promotion(130, [['c_plan', 'another_red']])) {
    if (file.endsWith('-reds.tsv')) continue
    write(producer, file, text)
}
commit(producer, 'a record without its table')
git(producer, ['push', '--quiet', 'origin', 'integration'])
const half = await read()
check(
    'a record whose table is missing is named as the file that is missing',
    typeof half.unreadable === 'string' && half.unreadable.includes('2026-01-02-promotion-130-reds.tsv is missing'),
    JSON.stringify(half),
)

// A fetch that cannot run is reported as a failed fetch, not as a line with no tables.
const broken = path.join(dir, 'no-remote')
git(dir, ['clone', '--quiet', bare, broken])
git(broken, ['remote', 'set-url', 'origin', path.join(dir, 'nowhere.git')])
const unreadable = await (async () => {
    try {
        return (await measure({ repo: broken })).newReds
    } catch (error) {
        return { unreadable: `measure threw: ${String(error.message ?? error).split('\n')[0]}` }
    }
})()
check(
    'a remote that cannot be fetched is reported as a failed fetch',
    typeof unreadable.unreadable === 'string' && unreadable.unreadable.includes('fetch'),
    JSON.stringify(unreadable),
)

fs.rmSync(dir, { recursive: true, force: true })
console.log(`\noversight-new-reds: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
