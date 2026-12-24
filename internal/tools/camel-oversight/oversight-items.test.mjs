// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Work items in the oversight plugin: the reader in internal/tools/camel-oversight/items.js (reading a
// ref with `git show`, the stage limits, the branches no item claims), the other side's helper
// rows in slots.js, and the rules `item-overrun`, `branch-orphan` and `lanes-below`'s item judgement.
// Run without the host, against a throw-away repository.

import '../../../test/tools/git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = here
const load = (file) => import(pathToFileURL(path.join(plugin, file)).href)
const items = await load('items.js')
const { applyEntry, classify, ITEM_SLOTS, EXTERNAL_SLOT } = await load('slots.js')
const { RULES, DEFAULT_LIMITS } = await load('rules.js')

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

// ---- the item.toml subset -------------------------------------------------------------------
{
    const data = items.parseItemToml('# a comment\ntitle = "a \\"b\\" c"\nstage = "开发"   # trailing\nbranches = ["lane/x", "dm/y"]\ncriteria = []\n')
    check('strings, escapes, comments and arrays are read', data.title === 'a "b" c' && data.stage === '开发' && data.branches.join() === 'lane/x,dm/y' && data.criteria.length === 0, JSON.stringify(data))
    let threw = false
    try {
        items.parseItemToml('n = 3\n')
    } catch {
        threw = true
    }
    check('a value outside the subset is refused, not guessed', threw)
    const entries = items.historyEntries('## 2026-11-30T14:07+08:00 协调者：交接\n\n正文\n## 2026-11-30T15:00+08:00 决策者：阶段\n')
    check('history entries give their time and kind', entries.length === 2 && entries[0].kind === '交接' && entries[1].kind === '阶段')
}

// ---- a repository with items on a ref -------------------------------------------------------
const NOW = Date.parse('2026-11-30T20:00+08:00')
const hoursBefore = (h) => new Date(NOW - h * 3600_000).toISOString()
const stamp = (h) => `${new Date(NOW - h * 3600_000 + 8 * 3600_000).toISOString().slice(0, 16)}+08:00`
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-items-'))
const sh = (args, when) => {
    const env = { ...process.env, GIT_AUTHOR_NAME: 't', GIT_AUTHOR_EMAIL: 't@t', GIT_COMMITTER_NAME: 't', GIT_COMMITTER_EMAIL: 't@t' }
    if (when) env.GIT_AUTHOR_DATE = env.GIT_COMMITTER_DATE = when
    const run = spawnSync('git', ['-C', root, ...args], { encoding: 'utf8', env })
    if (run.status !== 0) throw new Error(`git ${args.join(' ')}: ${run.stderr}`)
    return run.stdout.trim()
}
const git = async (args) => sh(args)
const item = (id, fields) => {
    const dir = path.join(root, 'internal', 'work', id)
    fs.mkdirSync(dir, { recursive: true })
    fs.writeFileSync(
        path.join(dir, 'item.toml'),
        `title = "${id}"\nowner = "${fields.owner ?? 'coordinator'}"\nstage = "${fields.stage}"\nsince = "${stamp(fields.age)}"\nbranches = ${JSON.stringify(fields.branches ?? [])}\ncriteria = []\nlinks = []\n`,
    )
    fs.writeFileSync(path.join(dir, 'history.md'), fields.history ?? `# ${id}\n`)
}
sh(['init', '-q', '-b', 'main'])
fs.writeFileSync(path.join(root, 'base.txt'), 'base\n')
sh(['add', '.'])
sh(['commit', '-q', '-m', 'base'], hoursBefore(100))
const base = sh(['rev-parse', 'HEAD'])
sh(['update-ref', 'refs/remotes/origin/integration', base])
sh(['update-ref', 'refs/remotes/origin/develop', base])
const lane = (name, hours) => {
    sh(['checkout', '-q', '-b', name, base])
    fs.writeFileSync(path.join(root, `${name.replace(/\W/g, '_')}.txt`), 'x\n')
    sh(['add', '.'])
    sh(['commit', '-q', '-m', name], hoursBefore(hours))
}
lane('lane/work', 30) // silent for 30 hours: development overrun
lane('lane/stray', 3) // no item owns it
lane('dm/stray-two', 3)
sh(['checkout', '-q', 'main'])
item('work', { stage: '开发', age: 40 })
item('design', { stage: '设计', age: 2 })
item('unstarted', { stage: '开发', age: 3 }) // in development for three hours, no branch anywhere
item('fresh', { stage: '开发', age: 1 }) // in development for an hour, no branch yet: on time
item('slow', { stage: '合并', age: 20, history: `# slow\n\n## ${stamp(20)} 协调者：阶段\n\nx\n\n## ${stamp(1)} 车道：交接\n\ny\n` })
item('late', { stage: '合并', age: 20, history: `# late\n\n## ${stamp(5)} 车道：读数\n\ny\n` })
item('over', { stage: '讨论', age: 30 })
const readingLate = (id) => `# ${id}

## ${stamp(5)} 车道：读数

y
`
item('merged', { stage: '合并', age: 20, branches: ['lane/gone'], history: readingLate('merged') }) // branch deleted, merge message on the line
item('unseen', { stage: '合并', age: 20, branches: ['dm/unseen'], history: readingLate('unseen') }) // branch this machine cannot see, no merge message
item('closed', { stage: '完成', age: 100 })
fs.writeFileSync(path.join(root, 'internal', 'work', 'README.md'), 'not an item\n')
fs.mkdirSync(path.join(root, 'internal', 'work', 'lines', 'one'), { recursive: true })
fs.writeFileSync(path.join(root, 'internal', 'work', 'lines', 'one', 'cards.toml'), '[[card]]\nid = "C-1-7"\n')
sh(['add', '.'])
sh(['commit', '-q', '-m', 'items'], hoursBefore(1))
sh(['commit', '-q', '--allow-empty', '-m', 'Merge lane/gone into integration'], hoursBefore(1))
sh(['update-ref', 'refs/remotes/origin/integration', 'HEAD'])
fs.rmSync(path.join(root, 'internal', 'work', 'work'), { recursive: true }) // the working tree no longer has it

const lines = { integration: 'origin/integration', develop: 'origin/develop' }
const source = items.gitSource(git, 'origin/integration')
const all = await items.readAll(git, source, lines, NOW)
const byId = new Map(all.rows.map((row) => [row.id, row]))
check('items are read from the ref, not the working tree', byId.has('work') && all.ids.includes('work'))
check('a file beside the item directories is not an item', !all.ids.includes('README.md'))
check('finished items are left out', !byId.has('closed'))
check('development with no commit for two hours overruns', byId.get('work').overrun.length === 1 && /开发两小时无新提交/.test(byId.get('work').overrun[0]))
check('development two hours in with no branch says so', /开发两小时还没有分支/.test(byId.get('unstarted').overrun[0] ?? ''), JSON.stringify(byId.get('unstarted').overrun))
check('development an hour in with no branch is on time', byId.get('fresh').overrun.length === 0, JSON.stringify(byId.get('fresh').overrun))
check('a design item inside its day is on time', byId.get('design').overrun.length === 0)
check('merge counts from the last hand-over', byId.get('slow').overrun.length === 0 && byId.get('late').overrun.length === 1)
check('discussion over a day overruns', /讨论超一天/.test(byId.get('over').overrun[0] ?? ''))
check('the lane named for the item is found without being listed', byId.get('work').branches.some((b) => b.name === 'lane/work' && b.found))
check('rows are ordered by stage', all.rows.map((r) => r.stage).join() === ['讨论', '设计', '开发', '开发', '开发', '合并', '合并', '合并', '合并'].join())

// ---- a git that fails is not "no item" -------------------------------------------------------
{
    const rejects = async (run) => {
        try {
            await run()
            return false
        } catch {
            return true
        }
    }
    check('a ref that does not exist cannot be listed, it is not an empty list', await rejects(() => items.gitSource(git, 'origin/nowhere').ids()))
    check('a ref that has no item directory lists nothing', (await items.gitSource(git, 'origin/develop').ids()).length === 0)
    const integration = items.gitSource(git, 'origin/integration')
    check('a file the item does not have reads as null', (await integration.read('work', 'nothing.md')) === null)
    const failing = async () => {
        throw new Error('fatal: unable to read tree')
    }
    check('a git that fails while listing is an error, not an empty list', await rejects(() => items.gitSource(failing, 'origin/integration').ids()))
    check('a git that fails while reading is an error, not a missing file', await rejects(() => items.gitSource(failing, 'origin/integration').read('work', 'item.toml')))
}

{
    // A branch listed and then deleted before it is read: the refs map still names it, the repository
    // no longer has it.
    const refs = new Map([['lane/vanished', 'refs/heads/lane/vanished']])
    const targets = await items.loadTargets(git, lines)
    const item = { id: 'vanished', title: 't', stage: '开发', owner: 'o', since: null, sinceText: null, history: '', branches: ['lane/vanished'] }
    let row = null
    try {
        row = await items.evaluate(git, item, refs, targets, NOW)
    } catch {}
    check('a branch deleted between listing and reading is not found, not an error', row?.branches[0]?.found === false, JSON.stringify(row?.branches))
}

sh(['branch', 'lane/C-1-7-words', 'lane/stray'])
all.refs.set('lane/C-1-7-words', 'refs/heads/lane/C-1-7-words')
const orphans = await items.orphanBranches(git, all, lines)
check('branches no card and no item claims are the orphans', orphans.join() === 'dm/stray-two,lane/stray', orphans.join())

const withHands = items.attachHands(all.rows, [{ item: 'work', who: 'lane-a' }, { item: 'work', who: 'dm-b' }])
check('hands are joined by item number', withHands.find((r) => r.id === 'work').hands.join() === 'lane-a,dm-b' && withHands.find((r) => r.id === 'design').hands.length === 0)

// ---- the other side's helper rows --------------------------------------------------------
{
    const table = new Map()
    applyEntry(table, { kind: 'bind', agent: 'dm-b', slot: 'dm', item: 'work', at: 1 })
    applyEntry(table, { kind: 'bind', agent: 'a1', slot: 'dev', lane: 'lane/x', item: 'design', at: 2 })
    const out = classify([{ id: 'a1', name: 'n', activity: 'running' }], table)
    check('a dm row is not stale and not a child', out.stale.length === 0 && out.external.length === 1 && out.external[0].item === 'work')
    check('a dm row fills no development slot', out.slots.dev.total === 1)
    check('the item is carried onto the child', out.members[0].item === 'design')
    check('dev, misc and dm rows need an item', ['dev', 'misc', EXTERNAL_SLOT].every((slot) => ITEM_SLOTS.includes(slot)) && !ITEM_SLOTS.includes('merge'))
}

// ---- the rules ------------------------------------------------------------------------------
const table = { rows: withHands, orphans }
const rule = (id) => RULES.find((r) => r.id === id)
{
    const found = rule('item-overrun').check({ items: table })
    check('item-overrun names each overdue item that is not landed, with its stage', found && ['work', 'late', 'over', 'unseen'].every((id) => found.text.includes(id)) && !found.text.includes('merged') && !found.text.includes('design（'), found && found.text)
    const landedRows = rule('item-landed').check({ items: table })
    check('only the item whose branch has its merge message on the line is landed; branches this machine cannot see, with no message, are not', landedRows && landedRows.text.includes('merged') && !landedRows.text.includes('unseen') && !landedRows.text.includes('late'), landedRows && landedRows.text)
    check('a branch not found is marked with the merge commit when the line holds its message, and not otherwise', byId.get('merged').branches[0].mergedByMessage?.length === 40 && byId.get('unseen').branches[0].mergedByMessage === undefined && byId.get('merged').branches[0].found === false)
    const quiet = rule('item-overrun').check({ items: { rows: withHands.filter((r) => r.overrun.length === 0), orphans: [] } })
    check('item-overrun is silent when nothing is overdue', quiet === null)
    check('item-overrun is silent when the table cannot be read', rule('item-overrun').check({ items: { unreadable: 'x' } }) === null)
}
// Merge-stage rows past their limit: a branch not yet in, a branch in, and no branch to be found.
{
    const stuck = { id: 'stuck', stage: '合并', overrun: ['合并交回后超两小时'], branches: [{ name: 'lane/stuck', found: true, inIntegration: false }] }
    const landed = { id: 'landed', stage: '合并', overrun: ['合并交回后超两小时'], branches: [{ name: 'lane/landed', found: true, inIntegration: true }] }
    const gone = { id: 'gone', stage: '合并', overrun: ['合并交回后超两小时'], branches: [{ name: 'lane/gone', found: false, mergedByMessage: 'a'.repeat(40) }] }
    const unseen = { id: 'unseen', stage: '合并', overrun: ['合并交回后超两小时'], branches: [{ name: 'dm/unseen', found: false }] }
    const half = { id: 'half', stage: '合并', overrun: ['合并交回后超两小时'], branches: [{ name: 'lane/a', found: true, inIntegration: true }, { name: 'lane/b', found: true, inIntegration: false }] }
    const rows = { rows: [stuck, landed, gone, half, unseen], orphans: [] }
    const overrun = rule('item-overrun').check({ items: rows })
    check('item-overrun keeps the rows whose branch is not in the integration line', overrun && overrun.text.includes('stuck') && overrun.text.includes('half') && overrun.text.includes('unseen') && !overrun.text.includes('landed') && !overrun.text.includes('gone'), overrun && overrun.text)
    const landedFound = rule('item-landed').check({ items: rows })
    check('item-landed names the rows whose found branches are all in, or whose merge message is on the line, and says what to do; a branch nobody can see and no message do not count', landedFound && landedFound.text.includes('已合入、阶段没转 2 件') && landedFound.text.includes('landed') && landedFound.text.includes('gone') && !landedFound.text.includes('stuck') && !landedFound.text.includes('unseen') && landedFound.text.includes('验收'), landedFound && landedFound.text)
    check('item-landed is quiet, and its key is its own set', rule('item-landed').level === 'quiet' && landedFound.key === 'gone,landed', landedFound && landedFound.key)
    check('item-overrun is silent when every late row has landed', rule('item-overrun').check({ items: { rows: [landed, gone], orphans: [] } }) === null)
    check('item-landed ignores a row with no branch at all', rule('item-landed').check({ items: { rows: [{ id: 'bare', stage: '合并', overrun: ['x'], branches: [] }], orphans: [] } }) === null)
    check('item-landed is silent when nothing has landed', rule('item-landed').check({ items: { rows: [stuck, half], orphans: [] } }) === null)
}
{
    const idle = { status: 'idle', since: 0 }
    const items = { rows: [{ id: 'a-design', stage: '设计', hands: [] }, { id: 'b-dev', stage: '开发', hands: ['x'] }, { id: 'c-merged', stage: '合并', hands: [] }], orphans: [] }
    const at = (over) => rule('coordinator-idle').check({ target: idle, now: 5 * 60_000, lanes: { slots: { dev: { running: 0 } } }, items, limits: DEFAULT_LIMITS, ...over })
    const found = at({})
    check('coordinator-idle names the items in design or development without a hand', found && found.text.includes('a-design') && !found.text.includes('b-dev') && !found.text.includes('c-merged'), found && found.text)
    const cards = { memo: { front: { waiting: ['C-1216-48'] }, defects: { waiting: [] } } }
    const byCards = at({ lines: cards, items: { unconfigured: true } })
    check('coordinator-idle names the cards nobody has, where the lines hold the work', byCards && byCards.text.includes('没人做的卡 1 张：C-1216-48'), byCards && byCards.text)
    check('coordinator-idle is silent when every card has a lane', at({ lines: { memo: { front: { waiting: [] } } }, items: { unconfigured: true } }) === null)
    check('coordinator-idle is silent while a lane runs', at({ lanes: { slots: { dev: { running: 1 } } } }) === null)
    check('coordinator-idle is silent when no item is in design or development', at({ items: { rows: [{ id: 'c-merged', stage: '合并', hands: [] }], orphans: [] } }) === null)
}
{
    const found = rule('branch-orphan').check({ items: table })
    check('branch-orphan lists the unclaimed branches', found && found.text.includes('lane/stray') && found.text.includes('dm/stray-two'), found && found.text)
    check('branch-orphan is silent with none', rule('branch-orphan').check({ items: { rows: [], orphans: [] } }) === null)
}
{
    const row = (branch, ahead, code = true) => ({ branch, ahead, code })
    const at = (deliveries) => rule('branch-noisy').check({ m: { branches: { deliveries } }, limits: DEFAULT_LIMITS })
    const found = at([row('lane/a', 7), row('lane/b', 8), row('lane/c', 12)])
    check('branch-noisy names the branches at or above the limit with their counts and says to tidy before handing back',
        found && found.text.includes('lane/b（8 笔）') && found.text.includes('lane/c（12 笔）') && !found.text.includes('lane/a') && found.text.includes('在读数之前做'), found && found.text)
    check('branch-noisy is silent just under the limit', at([row('lane/a', 7)]) === null)
    check('branch-noisy is silent for a branch that touches no code, however many commits', at([row('lane/docs', 20, false)]) === null)
    check('branch-noisy judges dm/ branches too', (at([row('dm/x', 9)]) || {}).text?.includes('dm/x（9 笔）'))
    check('branch-noisy is silent when the branches cannot be read', rule('branch-noisy').check({ m: { branches: { unreadable: 'x' } }, limits: DEFAULT_LIMITS }) === null)
    check('branch-noisy has a quiet level and a hold', rule('branch-noisy').level === 'quiet' && rule('branch-noisy').hold === 0)
}
{
    // `design`, `unstarted` and `fresh` have nobody on them; `work` has two people.
    const slots = { dev: { running: 2, total: 2 } }
    const lanes = { slots, lanes: [] }
    const found = rule('lanes-below').check({ m: {}, lanes, items: table, limits: DEFAULT_LIMITS })
    check('lanes-below lists the design and development items nobody is on', found && found.text.includes('design') && !found.text.includes('、work') && found.text.includes('没人经手的设计、开发事项 3 件') && found.text.includes('unstarted'), found && found.text)
    const full = rule('lanes-below').check({ m: {}, lanes: { slots: { dev: { running: 15, total: 15 } }, lanes: [] }, items: table, limits: DEFAULT_LIMITS })
    check('lanes-below is silent when the development slots are full', full === null)
}

{
    const names = ['lane/ssa', 'lane/ssa-2', 'lane/ssa-fold-arrays', 'dm/ssa-x', 'lane/ssa-x-foo', 'lane/ssa-x-2', 'lane/sssa', 'lane/other-thing']
    const refs = new Map(names.map((n) => [n, n]))
    const ids = ['ssa', 'ssa-x', 'other']
    const owned = (id) => items.branchNames({ id, branches: [] }, refs, ids)
    check('a branch with a descriptive suffix belongs to the item whose id it starts with', owned('ssa').includes('lane/ssa-fold-arrays') && owned('other').join() === 'lane/other-thing', JSON.stringify([owned('ssa'), owned('other')]))
    check('with two ids that are prefixes of each other the longer one owns its branches', JSON.stringify(owned('ssa-x')) === JSON.stringify(['dm/ssa-x', 'lane/ssa-x-foo', 'lane/ssa-x-2']) && !owned('ssa').includes('lane/ssa-x-foo') && !owned('ssa').includes('dm/ssa-x'), JSON.stringify([owned('ssa'), owned('ssa-x')]))
    check('the id alone and the id with a number still belong to the item, and a name that only shares letters does not', owned('ssa').includes('lane/ssa') && owned('ssa').includes('lane/ssa-2') && !owned('ssa').includes('lane/sssa'), JSON.stringify(owned('ssa')))
    check('a name no id is a prefix of has no owner', items.branchOwner(ids, 'sssa') === null && items.branchOwner(ids, 'ssa-x-foo') === 'ssa-x' && items.branchOwner(ids, 'ssa') === 'ssa')
}

// The plugin loads measure.js as a single copy under its hot directory, where it cannot import its
// neighbours. Copied alone into an empty directory and run from there (with its own home, so the hot
// directory is a throw-away), it still reads the arrival class of each delivery branch.
{
    const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-hot-'))
    const repo = path.join(sandbox, 'repo')
    fs.mkdirSync(repo)
    const g = (args) => {
        const env = { ...process.env, GIT_AUTHOR_NAME: 't', GIT_AUTHOR_EMAIL: 't@t', GIT_COMMITTER_NAME: 't', GIT_COMMITTER_EMAIL: 't@t' }
        const run = spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', env })
        if (run.status !== 0) throw new Error(`git ${args.join(' ')}: ${run.stderr}`)
        return run.stdout.trim()
    }
    g(['init', '--quiet', '--initial-branch=integration'])
    // The whole of the scripts, as the pushed line has them: which of them are needed is the reading's to find.
    for (const dir of ['scripts', 'scripts/lib']) {
        fs.mkdirSync(path.join(repo, dir), { recursive: true })
        for (const name of fs.readdirSync(path.resolve(here, '../../..', dir)).filter((one) => /\.m?js$/.test(one))) {
            fs.copyFileSync(path.resolve(here, '../../..', dir, name), path.join(repo, dir, name))
        }
    }
    fs.writeFileSync(path.join(repo, 'scripts', 'generated-files.json'), '{"generated":[]}\n')
    g(['add', '-A'])
    g(['commit', '--quiet', '-m', 'tip'])
    g(['update-ref', 'refs/remotes/origin/integration', 'HEAD'])
    g(['update-ref', 'refs/remotes/origin/develop', 'HEAD'])
    for (const [name, file] of [['lane/code', 'src/a.cpp'], ['lane/docs', 'internal/reports/a.md']]) {
        g(['checkout', '--quiet', '-b', name, 'integration'])
        fs.mkdirSync(path.dirname(path.join(repo, file)), { recursive: true })
        fs.writeFileSync(path.join(repo, file), 'x\n')
        g(['add', '-A'])
        g(['commit', '--quiet', '-m', name])
    }
    const alone = path.join(sandbox, 'alone')
    fs.mkdirSync(alone)
    fs.copyFileSync(path.join(plugin, 'measure.js'), path.join(alone, 'measure.mjs'))
    fs.writeFileSync(
        path.join(alone, 'run.mjs'),
        `import { pathToFileURL } from 'node:url'\nconst { measure } = await import(pathToFileURL(${JSON.stringify(path.join(alone, 'measure.mjs'))}).href)\n` +
            `const r = await measure({ repo: ${JSON.stringify(repo)}, fetch: false })\nconsole.log(JSON.stringify({ d: r.branches.deliveries, e: r.branches.deliveriesError }))\n`,
    )
    const home = path.join(sandbox, 'home')
    fs.mkdirSync(home)
    const out = spawnSync(process.execPath, [path.join(alone, 'run.mjs')], { encoding: 'utf8', env: { ...process.env, HOME: home, USERPROFILE: home } })
    let got = null
    try {
        got = JSON.parse(out.stdout.trim().split('\n').pop())
    } catch {}
    const byName = Object.fromEntries(((got && got.d) || []).map((one) => [one.branch, one.code]))
    check('measure.js copied alone still reads each delivery branch\'s class through the pushed reading-scope', got && got.e === null && byName['lane/code'] === true && byName['lane/docs'] === false, `${out.stdout}${out.stderr}`)
    fs.rmSync(sandbox, { recursive: true, force: true })
}

// ---- a local branch that fell behind its remote is not read as the branch ----------------------
// A tree that has not pulled keeps an old local copy of a branch the remote has moved on; reading the
// local copy would make a lane that has landed work read as idle, so the reading takes the remote's.
{
    const repo = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-refs-'))
    const run = (args, when) => {
        const env = { ...process.env, GIT_AUTHOR_NAME: 't', GIT_AUTHOR_EMAIL: 't@t', GIT_COMMITTER_NAME: 't', GIT_COMMITTER_EMAIL: 't@t' }
        if (when) env.GIT_AUTHOR_DATE = env.GIT_COMMITTER_DATE = when
        const out = spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', env })
        if (out.status !== 0) throw new Error(`git ${args.join(' ')}: ${out.stderr}`)
        return out.stdout.trim()
    }
    run(['init', '--quiet', '--initial-branch=main'])
    run(['commit', '--quiet', '--allow-empty', '-m', 'old'], '2026-12-10T20:00:00+00:00')
    const old = run(['rev-parse', 'HEAD'])
    run(['commit', '--quiet', '--allow-empty', '-m', 'new'], '2026-12-11T20:00:00+00:00')
    const fresh = run(['rev-parse', 'HEAD'])
    run(['branch', 'lane-stale', old])
    run(['update-ref', 'refs/remotes/origin/lane-stale', fresh])
    run(['branch', 'lane-ahead', fresh])
    run(['update-ref', 'refs/remotes/origin/lane-ahead', old])
    const refs = await items.loadRefs(async (args) => run(args))
    check('a local branch behind its remote reads the remote', refs.get('lane-stale') === 'refs/remotes/origin/lane-stale', String(refs.get('lane-stale')))
    check('a local branch ahead of its remote reads the local one', refs.get('lane-ahead') === 'refs/heads/lane-ahead', String(refs.get('lane-ahead')))
    fs.rmSync(repo, { recursive: true, force: true })
}

// ---- the three hot-loaded files import only Node built-ins -------------------------------------
// The plugin writes each of rules.js, measure.js and items.js into its hot directory as a single
// `<name>-<blob>.mjs` and imports it from there (index.js, `reloadHot`), so a neighbour is not under a
// name a relative specifier could resolve: a relative import fails on the next hot reload, not in a
// test that copies the closure along. The contract is therefore checked on the three files alike, and
// it is checked here rather than assumed, so the day one of them gains a neighbour import it is this
// line that says so.
{
    const specifiers = (text) => [
        ...text.matchAll(/^\s*import\s+['"]([^'"]+)['"]/gm),
        ...text.matchAll(/^\s*import\s+[\s\S]*?\sfrom\s+['"]([^'"]+)['"]/gm),
        ...text.matchAll(/^\s*export\s+[\s\S]*?\sfrom\s+['"]([^'"]+)['"]/gm),
        // The dynamic form is the same failure in another syntax: `import(pathToFileURL(...))` names an
        // absolute URL and is fine, so only a literal in the parenthesis is taken.
        ...text.matchAll(/import\s*\(\s*['"]([^'"]+)['"]/g),
    ].map((m) => m[1])
    const offenders = []
    for (const file of ['rules.js', 'measure.js', 'items.js']) {
        for (const specifier of specifiers(fs.readFileSync(path.join(plugin, file), 'utf8'))) {
            if (!specifier.startsWith('node:')) offenders.push(`${file} imports ${specifier}`)
        }
    }
    // The reload runs the sync script the same way: one hashed copy in the hot directory.
    const syncScript = path.join(plugin, '..', 'sync-oversight-live.mjs')
    for (const specifier of specifiers(fs.readFileSync(syncScript, 'utf8'))) {
        if (!specifier.startsWith('node:')) offenders.push(`sync-oversight-live.mjs imports ${specifier}`)
    }
    check(
        'the hot-loaded files (rules.js, measure.js, items.js) and the sync script the reload runs import only node: built-ins',
        offenders.length === 0,
        `${offenders.join('; ')} -- the plugin loads this file as a single hashed copy in its hot directory, so a relative import cannot resolve there`,
    )
}

// ---- a git that cannot answer with `merge-tree --write-tree` is not "not in the line" ------------
// git 2.38 added the option and 2.34 (what the build host runs) refuses it. Refused, the question is
// asked again through the patch ids `git cherry` compares, so a branch whose change landed under
// another commit still reads as landed instead of reading as distance behind the line.
{
    const repo = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-oldgit-'))
    const env = { ...process.env, GIT_AUTHOR_NAME: 't', GIT_AUTHOR_EMAIL: 't@t', GIT_COMMITTER_NAME: 't', GIT_COMMITTER_EMAIL: 't@t' }
    const run = (args) => {
        const out = spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', env })
        if (out.status !== 0) throw new Error(`git ${args.join(' ')}: ${out.stderr}`)
        return out.stdout.trim()
    }
    run(['init', '-q', '-b', 'main'])
    fs.writeFileSync(path.join(repo, 'base.txt'), 'base\n')
    run(['add', '.'])
    run(['commit', '-q', '-m', 'base'])
    run(['checkout', '-q', '-b', 'lane/carried'])
    fs.writeFileSync(path.join(repo, 'change.txt'), 'change\n')
    run(['add', '.'])
    run(['commit', '-q', '-m', 'lane/carried'])
    run(['checkout', '-q', 'main'])
    fs.mkdirSync(path.join(repo, 'internal', 'work', 'carried'), { recursive: true })
    fs.writeFileSync(
        path.join(repo, 'internal', 'work', 'carried', 'item.toml'),
        `title = "carried"\nowner = "coordinator"\nstage = "开发"\nsince = "${stamp(40)}"\nbranches = ["lane/carried"]\ncriteria = []\nlinks = []\n`,
    )
    fs.writeFileSync(path.join(repo, 'internal', 'work', 'carried', 'history.md'), '# carried\n')
    run(['add', '-A'])
    run(['commit', '-q', '-m', 'items'])
    run(['cherry-pick', 'lane/carried'])
    run(['update-ref', 'refs/remotes/origin/integration', 'HEAD'])
    run(['update-ref', 'refs/remotes/origin/develop', 'HEAD'])
    const oldLines = { integration: 'origin/integration', develop: 'origin/develop' }
    const readCarried = async (aGit) => {
        const rows = (await items.readAll(aGit, items.gitSource(aGit, 'origin/integration'), oldLines, NOW)).rows
        return rows.find((row) => row.id === 'carried')
    }
    const refusing = async (args) => {
        if (args[0] === 'merge-tree') throw new Error(`git merge-tree: error: unknown option \`write-tree'`)
        return run(args)
    }
    const answered = await readCarried(async (args) => run(args))
    const refused = await readCarried(refusing)
    check(
        'a branch whose change landed under another commit reads as in the line',
        answered.branches[0].inIntegration === true && answered.branches[0].behind === 2,
        JSON.stringify(answered.branches[0]),
    )
    check(
        'a git that refuses merge-tree --write-tree still answers through the patch ids',
        refused.branches[0].inIntegration === true,
        JSON.stringify(refused.branches[0]),
    )
    // A reading that may ask nothing anew keeps what it knows and says the rest could not be told.
    let asked = 0
    const counting = async (args) => {
        if (args[0] === 'merge-tree') asked += 1
        return run(args)
    }
    const none = async (now, asks) => {
        asked = 0
        return (await items.readAll(counting, items.gitSource(counting, 'origin/integration'), oldLines, now, asks)).rows.find((row) => row.id === 'carried').branches[0].inIntegration
    }
    check('an answer that is known costs nothing', (await none(NOW, 0)) === true && asked === 0, String(asked))
    run(['checkout', '-q', 'lane/carried'])
    fs.writeFileSync(path.join(repo, 'more.txt'), 'more\n')
    run(['add', '.'])
    run(['commit', '-q', '-m', 'more'])
    check('a new tip that may not be asked about reads as unknown', (await none(NOW, 0)) === null && asked === 0, String(asked))
    check('one question is spent and no more', (await none(NOW, 1)) === false && asked === 1, String(asked))
    fs.rmSync(repo, { recursive: true, force: true })
}

fs.rmSync(root, { recursive: true, force: true })
console.log(`oversight-items: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 && checks > 0 ? 0 : 1)
