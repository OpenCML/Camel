// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The readers behind the new-red reminders. The promotion's reader reads its own judgment
// (`comparison.new_reds` and `new_red_names` in the record) and drops the reds a card owns; the
// daily-all reader takes the commit-suffixed record name and its `measured_at`, and the daily-all-due
// and daily-all-new-red rules read that same clock and those same names.
// What it must do, and
// what it did before: the entries `git ls-tree` returns carry the reports directory already, so a
// reader that prefixed it again asked git for the directory twice, which is
// nothing, and reported two tables that are on the line as tables that are not. The fixture is a real
// bare remote with a reader clone, because the fetch is half of the behaviour: a clone whose
// `origin/integration` is behind must still read the tables that were pushed after it.

import '../../../test/tools/git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = here
const { measure } = await import(pathToFileURL(path.join(plugin, 'measure.js')).href)
const { RULES, DEFAULT_LIMITS } = await import(pathToFileURL(path.join(plugin, 'rules.js')).href)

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
const repoRoot = path.resolve(here, '../../..')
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

// The daily reading's own reader: the commit-suffixed record name, the time inside the record rather
// than the filename date, and the 30-hour reminder and new-red card reminder reading that same clock.
// The legacy old record is 40 hours old; the commit-suffixed fresh one is 2 hours old but has an older
// date in its name, so a reader that ignores the suffix or reads the name and not `measured_at` sees the
// wrong record.
const now = Date.now()
const hoursAgo = (hours) => new Date(now - hours * 3600 * 1000).toISOString()
const publishDaily = (name, record) => {
    write(producer, `internal/reports/${name}`, JSON.stringify(record) + '\n')
    commit(producer, `daily record ${name}`)
    git(producer, ['push', '--quiet', 'origin', 'integration'])
}
publishDaily('2026-12-20-daily-all.record.json', {
    kind: 'daily-all',
    measured_at: hoursAgo(40),
    new_reds: 0,
    new_red_names: [],
})
publishDaily('2026-12-01-daily-all-935fe06ca0.record.json', {
    kind: 'daily-all',
    measured_at: hoursAgo(2),
    new_reds: 0,
    new_red_names: [],
    turned_green: 1,
    turned_green_names: ['r\told'],
})
let dailyMeasured = await measure({ repo: reader })
check(
    'a commit-suffixed daily-all record is read, with the time inside it rather than the filename date',
    dailyMeasured.dailyAll?.record === '2026-12-01-daily-all-935fe06ca0.record.json' &&
        Math.abs(dailyMeasured.dailyAll.ageMinutes - 120) <= 2,
    JSON.stringify(dailyMeasured.dailyAll),
)
{
    const dueRule = RULES.find((one) => one.id === 'daily-all-due')
    const newRule = RULES.find((one) => one.id === 'daily-all-new-red')
    check(
        'a 2-hour-old daily-all record is not yet a 30-hour reminder',
        dueRule && dueRule.check({ m: dailyMeasured, limits: DEFAULT_LIMITS }) === null,
    )
    check('a daily-all record with no new reds raises no new-red card reminder', newRule && newRule.check({ m: dailyMeasured }) === null)
}

// Replace the fresh record with a 31-hour-old one: the reminder reads the same `measured_at` as the
// 20-hour start rule and names the new slow reds for a card.
fs.rmSync(path.join(producer, 'internal/reports/2026-12-01-daily-all-935fe06ca0.record.json'))
commit(producer, 'the fresh daily record is replaced')
git(producer, ['push', '--quiet', 'origin', 'integration'])
publishDaily('2026-12-29-daily-all-abc1234567.record.json', {
    kind: 'daily-all',
    measured_at: hoursAgo(31),
    new_reds: 2,
    new_red_names: ['p\tnew_one', 'q\tnew_two'],
})
dailyMeasured = await measure({ repo: reader })
check(
    'the commit-suffixed 31-hour-old record is the newest by its measured time',
    dailyMeasured.dailyAll?.record === '2026-12-29-daily-all-abc1234567.record.json' &&
        Math.abs(dailyMeasured.dailyAll.ageMinutes - 31 * 60) <= 2,
    JSON.stringify(dailyMeasured.dailyAll),
)
{
    const dueRule = RULES.find((one) => one.id === 'daily-all-due')
    const newRule = RULES.find((one) => one.id === 'daily-all-new-red')
    const dueAlert = dueRule?.check({ m: dailyMeasured, limits: DEFAULT_LIMITS })
    check(
        '30 hours without a new daily-all record raises the reminder with the record name',
        Boolean(dueAlert) && /30 小时/.test(dueAlert.text) && String(dueAlert.key).includes('abc1234567'),
        JSON.stringify(dueAlert),
    )
    const newAlert = newRule?.check({ m: dailyMeasured })
    check(
        'the new slow reds of that record raise one card reminder naming them',
        Boolean(newAlert) && newRule.level === 'wake' && newAlert.text.includes('new_one') &&
            newAlert.text.includes('new_two') && newAlert.text.includes('2 条'),
        JSON.stringify(newAlert),
    )
    const noneAlert = dueRule?.check({ m: { dailyAll: { none: true } }, limits: DEFAULT_LIMITS })
    check('no landed daily-all record at all is also a reminder', Boolean(noneAlert) && /还没有/.test(noneAlert.text), JSON.stringify(noneAlert))
}

fs.rmSync(dir, { recursive: true, force: true })
console.log(`\noversight-new-reds: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
