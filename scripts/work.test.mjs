// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-check of `scripts/work.mjs`, on a throw-away repository with a pinned clock.
 *
 * `gh/integration` holds one commit beyond the base. The items cover each reading the tool makes:
 * a branch whose content is already in integration under a different commit, a branch that is
 * behind, a development item with no commit for more than a day (its branch is found by name, not
 * listed), a design item that stayed too long with a branch that does not exist, a merge item whose
 * last hand-over is old, and a finished item that must not be listed. `new` must refuse a name that
 * exists or is not a plain lowercase name, and `--json` must carry the same facts as the text.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'
import { tempDir } from './lib/temp-dir.mjs'
import { tempDirExitProbe } from './lib/temp-dir-probe.mjs'
import { fileURLToPath } from 'node:url'

const tool = path.join(path.dirname(fileURLToPath(import.meta.url)), 'work.mjs')
const NOW = '2026-11-30T20:00+08:00'
const hoursBefore = (h) => new Date(Date.parse(NOW) - h * 3600 * 1000).toISOString()
const stampBefore = (h) => {
    const shifted = new Date(Date.parse(NOW) - h * 3600 * 1000 + 8 * 3600 * 1000).toISOString()
    return `${shifted.slice(0, 16)}+08:00`
}

function git(cwd, args, when) {
    const env = { ...process.env, GIT_AUTHOR_NAME: 't', GIT_AUTHOR_EMAIL: 't@t', GIT_COMMITTER_NAME: 't', GIT_COMMITTER_EMAIL: 't@t' }
    if (when) env.GIT_AUTHOR_DATE = env.GIT_COMMITTER_DATE = when
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', env })
    assert.equal(run.status, 0, `git ${args.join(' ')}: ${run.stderr}`)
    return run.stdout.trim()
}

function commit(cwd, file, text, when, message) {
    fs.writeFileSync(path.join(cwd, file), text)
    git(cwd, ['add', file])
    git(cwd, ['commit', '-q', '-m', message], when)
    return git(cwd, ['rev-parse', 'HEAD'])
}

function writeItem(root, id, fields, history) {
    const dir = path.join(root, 'internal', 'work', id)
    fs.mkdirSync(dir, { recursive: true })
    const toml = [
        `title = "${id}"`,
        `owner = "${fields.owner ?? 'coordinator'}"`,
        `stage = "${fields.stage}"`,
        `since = "${fields.since}"`,
        `branches = ${JSON.stringify(fields.branches ?? [])}`,
        'criteria = []',
        `links = ${JSON.stringify(fields.links ?? [])}`,
        '',
    ].join('\n')
    fs.writeFileSync(path.join(dir, 'item.toml'), toml)
    fs.writeFileSync(path.join(dir, 'history.md'), history ?? `# ${id}\n\n## ${fields.since} 协调者：阶段\n\n立项。\n`)
}

function fixture() {
    const root = tempDir('work-test-')
    git(root, ['init', '-q', '-b', 'main'])
    const base = commit(root, 'base.txt', 'base\n', hoursBefore(100), 'base')
    // integration: base plus two commits; develop: base plus the first only.
    const first = commit(root, 'a.txt', 'a\n', hoursBefore(60), 'a on integration')
    git(root, ['update-ref', 'refs/remotes/gh/develop', first])
    commit(root, 'b.txt', 'b\n', hoursBefore(50), 'b on integration')
    git(root, ['update-ref', 'refs/remotes/gh/integration', 'HEAD'])
    // Same content as integration under different commits: not ancestors, equal merged tree.
    git(root, ['checkout', '-q', '-b', 'lane/merged', base])
    commit(root, 'a.txt', 'a\n', hoursBefore(5), 'a again')
    commit(root, 'b.txt', 'b\n', hoursBefore(4), 'b again')
    // Behind by two commits, with content of its own.
    git(root, ['checkout', '-q', '-b', 'lane/behind', base])
    commit(root, 'own.txt', 'own\n', hoursBefore(2), 'own work')
    // Found by name only, silent for thirty hours.
    git(root, ['checkout', '-q', '-b', 'dm/quiet', base])
    commit(root, 'quiet.txt', 'q\n', hoursBefore(30), 'quiet work')
    // A remote-only branch that matches by name.
    git(root, ['update-ref', 'refs/remotes/origin/lane/faraway', 'HEAD'])
    git(root, ['checkout', '-q', 'main'])

    writeItem(root, 'merged', { stage: '合并', since: stampBefore(1), branches: ['lane/merged'], hands: ['lane-a'] })
    writeItem(root, 'behind', { stage: '开发', since: stampBefore(3), branches: ['lane/behind'], owner: 'decision-maker' })
    writeItem(root, 'quiet', { stage: '开发', since: stampBefore(40) })
    writeItem(root, 'faraway', { stage: '开发', since: stampBefore(1) })
    writeItem(root, 'ghost', { stage: '设计', since: stampBefore(26), branches: ['lane/ghost'] })
    writeItem(
        root,
        'handed',
        { stage: '合并', since: stampBefore(30) },
        `# handed\n\n## ${stampBefore(30)} 协调者：阶段\n\n立项。\n\n## ${stampBefore(1)} 车道：交接\n\n交回。\n`,
    )
    writeItem(root, 'fresh', { stage: '讨论', since: stampBefore(1) })
    writeItem(root, 'finished', { stage: '完成', since: stampBefore(200) })
    return root
}

function run(root, args) {
    // The listing logic is read with no channel (`--log none`): who is on an item comes from the
    // channel's log on the machine, and a self-check must not depend on that. The cases that read hands
    // pass a `--state` file of their own.
    const quiet = args.includes('--state') || args.includes('--log') ? [] : ['--log', 'none']
    const result = spawnSync('node', [tool, '--root', root, '--no-fetch', '--now', NOW, ...quiet, ...args], { encoding: 'utf8' })
    return { status: result.status, out: result.stdout, err: result.stderr }
}

const root = fixture()

test('list omits finished items and orders by stage, overrun first', () => {
    const { status, out } = run(root, [])
    assert.equal(status, 0)
    const ids = out.trim().split('\n').slice(1).map((line) => line.trim().replace(/^!\s*/, '').split(/\s+/)[0])
    assert.ok(!ids.includes('finished'))
    assert.deepEqual(ids, ['ghost', 'fresh', 'quiet', 'behind', 'faraway', 'handed', 'merged'].sort((a, b) => order(a) - order(b) || tie(a, b)))
})

// Stage order, then overrun first, then longest stay; mirrors the tool's documented ordering.
const STAGE = { ghost: 1, fresh: 0, quiet: 2, behind: 2, faraway: 2, handed: 3, merged: 3 }
const OVER = { ghost: 1, quiet: 1, handed: 0 }
const STAY = { ghost: 26, fresh: 1, quiet: 40, behind: 3, faraway: 1, handed: 30, merged: 1 }
function order(id) {
    return STAGE[id]
}
function tie(a, b) {
    return (OVER[b] ?? 0) - (OVER[a] ?? 0) || STAY[b] - STAY[a] || a.localeCompare(b)
}

test('a branch whose content is already in integration is reported as such', () => {
    const line = run(root, []).out.split('\n').find((l) => l.includes(' merged '))
    assert.match(line, /lane\/merged 已在integration/)
    assert.doesNotMatch(line, /已在develop/)
    assert.doesNotMatch(line, /!!/)
})

test('a behind branch carries its distance and no overrun', () => {
    const line = run(root, []).out.split('\n').find((l) => l.includes(' behind '))
    assert.match(line, /lane\/behind 落后2/)
    assert.match(line, / D /)
    assert.doesNotMatch(line, /!!/)
})

test('development with no commit for two hours is flagged, the branch found by name', () => {
    const line = run(root, []).out.split('\n').find((l) => l.includes(' quiet '))
    assert.match(line, /^!/)
    assert.match(line, /dm\/quiet/)
    assert.match(line, /开发两小时无新提交/)
})

test('a remote-only branch matching the item name is found', () => {
    const line = run(root, []).out.split('\n').find((l) => l.includes(' faraway '))
    assert.match(line, /lane\/faraway 落后2/)
})

test('a branch that exists nowhere is reported missing; design stays flagged past a day', () => {
    const line = run(root, []).out.split('\n').find((l) => l.includes(' ghost '))
    assert.match(line, /lane\/ghost 不见/)
    assert.match(line, /^!/)
    assert.match(line, /设计超一天/)
})

test('merge limit counts from the last hand-over, not from the start of the stage', () => {
    const lines = run(root, []).out.split('\n')
    const handed = lines.find((l) => l.includes(' handed '))
    assert.doesNotMatch(handed, /!!/)
    const stale = run(root, ['--json']).out
    assert.equal(JSON.parse(stale).rows.find((r) => r.id === 'handed').overrun.length, 0)
})

test('merge overruns when the last hand-over is more than two hours old', () => {
    writeItem(
        root,
        'late',
        { stage: '合并', since: stampBefore(10) },
        `# late\n\n## ${stampBefore(10)} 协调者：阶段\n\n立项。\n\n## ${stampBefore(4)} 车道：读数\n\n读数。\n`,
    )
    const row = JSON.parse(run(root, ['--json']).out).rows.find((r) => r.id === 'late')
    assert.match(row.overrun[0], /合并交回后超两小时/)
    fs.rmSync(path.join(root, 'internal', 'work', 'late'), { recursive: true })
})

test('without the channel state the people are said to be on the channel; with it they are listed', () => {
    assert.match(run(root, []).out, /^经手人：没有通道日志/)
    const state = path.join(root, 'state.json')
    fs.writeFileSync(state, JSON.stringify({ lanes: { lanes: [{ name: 'lane-a', item: 'merged' }, { name: 'other' }], external: [{ agent: 'dm-x', item: 'merged' }] } }))
    const out = run(root, ['--state', state]).out
    assert.doesNotMatch(out, /没有通道日志/)
    assert.match(out.split('\n').find((l) => l.includes(' merged ')), /lane-a,dm-x/)
    assert.equal(JSON.parse(run(root, ['--state', state, '--json']).out).rows.find((r) => r.id === 'merged').hands.length, 2)
})

test('items can be read from a git ref instead of the working tree', () => {
    git(root, ['add', 'internal'])
    git(root, ['commit', '-q', '-m', 'items'], hoursBefore(0))
    git(root, ['update-ref', 'refs/remotes/origin/staged', 'HEAD'])
    const { status, out } = run(root, ['--ref', 'origin/staged', '--json'])
    assert.equal(status, 0)
    assert.equal(JSON.parse(out).rows.length, 7)
})

test('--json carries the same facts as the text', () => {
    const rows = JSON.parse(run(root, ['--json']).out).rows
    assert.equal(rows.length, 7)
    const merged = rows.find((r) => r.id === 'merged')
    assert.equal(merged.stage, '合并')
    assert.equal(merged.branches[0].inIntegration, true)
    assert.equal(merged.branches[0].inDevelop, false)
    const behind = rows.find((r) => r.id === 'behind')
    assert.equal(behind.branches[0].behind, 2)
    assert.equal(rows.find((r) => r.id === 'ghost').branches[0].found, false)
})

test('show prints the item file, the branch states and the history', () => {
    const { status, out } = run(root, ['show', 'merged'])
    assert.equal(status, 0)
    assert.ok(out.indexOf('title = "merged"') < out.indexOf('lane/merged 已在integration'))
    assert.ok(out.indexOf('lane/merged 已在integration') < out.indexOf('立项。'))
    const json = JSON.parse(run(root, ['show', 'merged', '--json']).out)
    assert.equal(json.id, 'merged')
    assert.match(json.itemToml, /stage = "合并"/)
    assert.match(json.history, /立项/)
    assert.notEqual(run(root, ['show', 'nothing']).status, 0)
})

test('new creates both files, then refuses the same id and malformed ids', () => {
    const made = run(root, ['new', 'fresh-one', 'a "quoted" title', '--owner', 'decision-maker'])
    assert.equal(made.status, 0, made.err)
    const dir = path.join(root, 'internal', 'work', 'fresh-one')
    const toml = fs.readFileSync(path.join(dir, 'item.toml'), 'utf8')
    assert.match(toml, /^title = "a \\"quoted\\" title"$/m)
    assert.match(toml, /^owner = "decision-maker"$/m)
    assert.match(toml, /^stage = "讨论"$/m)
    assert.match(toml, /^since = "2026-11-30T20:00\+08:00"$/m)
    assert.match(fs.readFileSync(path.join(dir, 'history.md'), 'utf8'), /^## 2026-11-30T20:00\+08:00 决策者：阶段$/m)
    const again = run(root, ['new', 'fresh-one', 'x', '--owner', 'coordinator'])
    assert.notEqual(again.status, 0)
    assert.match(again.err, /already exists/)
    assert.notEqual(run(root, ['new', 'Bad_Id', 'x', '--owner', 'coordinator']).status, 0)
    assert.notEqual(run(root, ['new', 'no-owner', 'x']).status, 0)
    assert.equal(fs.existsSync(path.join(root, 'internal', 'work', 'Bad_Id')), false)
    const listed = JSON.parse(run(root, ['--json']).out).rows.find((r) => r.id === 'fresh-one')
    assert.equal(listed.stage, '讨论')
})

// ---- `--check`: the item files, the paths they link to, the branches they name -------------------

// A tree of its own: the item below links to what is there (a file, a directory written with a
// trailing slash, and its own history file), names a branch that exists, names a path in the archived
// submission repository, and carries a sentence with no path in it. One of each kind, so a case that
// changes one of them cannot be read as a change in another.
function checkFixture() {
    const root = tempDir('work-check-')
    git(root, ['init', '-q', '-b', 'main'])
    fs.mkdirSync(path.join(root, 'docs', 'dir'), { recursive: true })
    commit(root, 'docs/a.md', 'a\n', hoursBefore(10), 'a doc')
    commit(root, 'docs/dir/b.md', 'b\n', hoursBefore(9), 'a doc in a directory')
    git(root, ['branch', 'lane/ok'])
    // A neighbour item and a file beside this one: the two ways a link is written relative to the items.
    writeItem(root, 'neighbour', { stage: '开发', since: stampBefore(1) })
    fs.mkdirSync(path.join(root, 'internal', 'work', 'good', 'notes'), { recursive: true })
    fs.writeFileSync(path.join(root, 'internal', 'work', 'good', 'notes', 'log.md'), 'log\n')
    writeItem(root, 'good', {
        stage: '开发',
        since: stampBefore(1),
        branches: ['lane/ok'],
        links: ['docs/a.md', 'docs/dir/', 'notes/log.md', 'neighbour/history.md', 'CC2027/submission', '设计依据：原则 3.3（有限区间是计数形式）'],
    })
    return root
}

const checkRoot = checkFixture()
const itemFile = (id) => path.join(checkRoot, 'internal', 'work', id)
const dropItem = (id) => fs.rmSync(itemFile(id), { recursive: true, force: true })

test('--check passes a tree whose links and branch names are real, and says what it did not judge', () => {
    const { status, out } = run(checkRoot, ['--check'])
    assert.equal(status, 0, out)
    // Four path-shaped links (a file, a directory, one beside the item, one beside the items), one
    // external, one prose.
    assert.match(out, /^links: 4 path-shaped, judged$/m)
    assert.match(out, /^external: 1$/m)
    assert.match(out, /^prose: 1 \(not a path\), not judged$/m)
    assert.match(out, /^branches: 1 named$/m)
    assert.match(out, /^work: 2 item\(s\) read$/m)
})

test('--check refuses a link whose path is not in the tree, and names the item file and the line', () => {
    writeItem(checkRoot, 'broken-link', { stage: '开发', since: stampBefore(1), links: ['docs/nothere.md'] })
    const { status, out } = run(checkRoot, ['--check'])
    assert.equal(status, 1, out)
    assert.match(out, /internal\/work\/broken-link\/item\.toml:7: docs\/nothere\.md -- no such path/)
    dropItem('broken-link')
    assert.equal(run(checkRoot, ['--check']).status, 0)
})

test('--check does not judge a path in the other repository, and reports how many it passed over', () => {
    writeItem(checkRoot, 'other-repo', { stage: '开发', since: stampBefore(1), links: ['CC2027/whatever/x.sh'] })
    const { status, out } = run(checkRoot, ['--check'])
    assert.equal(status, 0, out)
    assert.match(out, /^external: 2$/m)
    dropItem('other-repo')
})

test('--check refuses a branch that is not a local ref, and one named twice', () => {
    writeItem(checkRoot, 'gone', { stage: '开发', since: stampBefore(1), branches: ['lane/not-there'] })
    let reading = run(checkRoot, ['--check'])
    assert.equal(reading.status, 1, reading.out)
    assert.match(reading.out, /internal\/work\/gone\/item\.toml:5: lane\/not-there -- no such branch/)
    dropItem('gone')
    writeItem(checkRoot, 'twice', { stage: '开发', since: stampBefore(1), branches: ['lane/ok', 'lane/ok'] })
    reading = run(checkRoot, ['--check'])
    assert.equal(reading.status, 1, reading.out)
    assert.match(reading.out, /lane\/ok -- named twice/)
    dropItem('twice')
    assert.equal(run(checkRoot, ['--check']).status, 0)
})

test('a failing child removes its temporary directory', () => {
    const probe = tempDirExitProbe({ fail: 'throw' })
    assert.equal(probe.status, 1)
    assert.equal(probe.removed, true)
})
