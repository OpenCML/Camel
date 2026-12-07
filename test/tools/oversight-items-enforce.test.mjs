// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The item held down in the flow: a dispatch must name the item it is filed under and the item must be
// on the pushed line (the channel's `/oversee/say` refuses both before anything is queued); the hands
// on an item are read from the channel's own binding log; a dispatch a item's history does not record
// is named; and an item in development nobody holds is a reminder of its own.
//
// The same functions the route and the watch call are read here, not a copy of their logic: the
// channel's status for a refused body is `sayStatus(sayProblem(...))`, the hands are
// `handsFrom(bindingRows(log))`, and the reminder is the rule's own `check`.

import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '../..')
const plugin = path.join(root, 'internal/tools/camel-oversight')
const items = await import(pathToFileURL(path.join(plugin, 'items.js')).href)
const { RULES } = await import(pathToFileURL(path.join(plugin, 'rules.js')).href)
const { sayProblem, sayStatus, titleItem, bindingRows, handsFrom, unrecordedDispatches } = items

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const IDS = ['tools', 'tools-2', 'ssa', 'misc']

// ---- ① a dispatch names its item, and the item is on the pushed line ---------------------------
{
    const missing = sayProblem({ item: null, text: '[tools] 做一件事', ids: IDS })
    check('a dispatch with no item is refused, and the refusal says what to send', sayProblem({ item: null, text: 'whatever', ids: IDS }) === 'a dispatch must name the item it is for: "item": "<id under internal/work/>"', sayProblem({ item: null, text: 'whatever', ids: IDS }))
    check('that refusal is a 400', sayStatus(missing) === 400, String(sayStatus(missing)))

    const unknown = sayProblem({ item: 'no-such-item', text: '[no-such-item] 做一件事', ids: IDS, ref: 'gh/integration@abc1234' })
    check('an item that is not on the pushed line is refused as 404', sayStatus(unknown) === 404, String(sayStatus(unknown)))
    check('the refusal names the ref and the file it looked for', unknown === "no item 'no-such-item' on gh/integration@abc1234 (internal/work/no-such-item/item.toml)", unknown)

    check('a valid item with a card titled by it is queued (202)', sayStatus(sayProblem({ item: 'tools', text: '[tools] 把事项强制住', ids: IDS })) === 202, String(sayStatus(sayProblem({ item: 'tools', text: '[tools] 把事项强制住', ids: IDS }))))
    check('the title may name the item without brackets', sayProblem({ item: 'ssa', text: 'ssa · 一条待办', ids: IDS }) === null)
    check('a title that starts with another item is refused, and says which two', sayProblem({ item: 'tools', text: '[ssa] 一条待办', ids: IDS }) === "the title starts with item 'ssa' but the dispatch is filed under 'tools': one dispatch, one item", sayProblem({ item: 'tools', text: '[ssa] 一条待办', ids: IDS }))
    // A dispatch is written as prose ("拍板：…") and only the item in the body files it: a title with no
    // number at all is accepted, which is the live channel's own shape.
    check('a title that names no item at all is accepted', sayProblem({ item: 'tools', text: '拍板：三件事', ids: IDS }) === null, sayProblem({ item: 'tools', text: '拍板：三件事', ids: IDS }))
    check('the longest item wins: tools-2 is not read as tools', titleItem('tools-2 · 一件事', IDS) === 'tools-2' && titleItem('[tools-2] 一件事', IDS) === 'tools-2')
    check('a hyphenated word that is not an item names none', titleItem('toolshed 一件事', IDS) === null)
    check('a steer with no item is refused by the same rule', sayStatus(sayProblem({ item: null, text: '拍板：改一下', ids: IDS })) === 400 && sayProblem({ item: 'tools', text: '拍板：改一下', ids: IDS }) === null)
}

// ---- ② the hands on an item come from the binding log, and an old row still counts ------------
{
    const log = [
        { kind: 'bind', at: 1, agent: 'lane-a', slot: 'dev', lane: 'lane/tools-x', item: 'tools' },
        { kind: 'bind', at: 2, agent: 'lane-b', slot: 'dev', lane: 'lane/ssa-y' }, // written before the item was required
        { kind: 'bind', at: 3, agent: 'lane-c', slot: 'dev', lane: 'lane/ssa-z', item: 'ssa' },
        { kind: 'bind', at: 4, agent: 'lane-a', slot: 'dev', lane: 'lane/misc-w', item: 'misc' }, // rebound: replaces its row
        { kind: 'unbind', at: 5, agent: 'lane-c' },
        { kind: 'say', at: 6, id: 'D-1202-027', item: 'tools', text: '[tools] 一件事' },
        { kind: 'say', at: 7, id: 'D-1202-028', item: 'tools', text: '[tools] 又一件' },
    ]
    const rows = bindingRows(log)
    check('a binding log replays to one row per agent', rows.length === 2 && rows.map((row) => row.agent).sort().join(',') === 'lane-a,lane-b', JSON.stringify(rows.map((row) => row.agent)))
    check('the later binding of an agent replaces the earlier one', rows.find((row) => row.agent === 'lane-a').item === 'misc')
    check('an unbind removes the row', !rows.some((row) => row.agent === 'lane-c'))
    const hands = handsFrom(rows, IDS)
    check('a row names its own item', hands.some((one) => one.item === 'misc' && one.who === 'lane-a'), JSON.stringify(hands))
    check('a row without an item is read from its lane name', hands.some((one) => one.item === 'ssa' && one.who === 'lane-b'), JSON.stringify(hands))
    check('a row whose lane names no item is not counted', hands.filter((one) => one.who === 'lane-b').length === 1)
    // The channel log on the machine this runs on is the same shape, so the items it lists show hands.
    check('every hand names an item that is on the line', hands.every((one) => IDS.includes(one.item)))
}

// ---- ③ a dispatch the item's history does not record is named --------------------------------
{
    const entries = [
        { kind: 'say', id: 'D-1202-027', item: 'tools' },
        { kind: 'say', id: 'D-1202-028', item: 'tools' },
        { kind: 'say', id: 'D-1202-029', item: 'ssa' },
        { kind: 'ack', id: 'D-1202-030' },
    ]
    const history = '## 2026-12-02T09:00+08:00 决策者：派工\n\nD-1202-027 说了什么。\n'
    const lost = unrecordedDispatches(history, entries)
    check('a dispatch its item history does not name is reported, with its item', JSON.stringify(lost) === JSON.stringify([{ item: 'tools', id: 'D-1202-028' }, { item: 'ssa', id: 'D-1202-029' }]), JSON.stringify(lost))
    const recorded = unrecordedDispatches(`${history}\nD-1202-028、D-1202-029 也记了。\n`, entries)
    check('a dispatch the history names is not reported', recorded.length === 0, JSON.stringify(recorded))
    const silence = unrecordedDispatches('什么也没写。\n', [{ kind: 'say', item: null, id: 'D-1202-031' }])
    check('a say with no item is not reported against any item', silence.length === 0, JSON.stringify(silence))
}

// ---- ④ an item in development nobody holds is a reminder -------------------------------------
{
    const rule = RULES.find((one) => one.id === 'item-unattended')
    check('the rule exists and wakes the coordinator', Boolean(rule) && rule.level === 'wake', rule && rule.level)
    const row = (id, stage, hands) => ({ id, stage, hands })
    const fired = rule.check({ items: { rows: [row('tools', '开发', []), row('ssa', '开发', ['lane-a']), row('misc', '搁置', [])] } })
    check('an item in development with no hand fires it, and the text names the item', Boolean(fired) && fired.text.includes('tools') && !fired.text.includes('ssa') && !fired.text.includes('misc'), fired && fired.text)
    check('a held item, another stage, and an unreadable table are quiet', rule.check({ items: { rows: [row('ssa', '开发', ['lane-a'])] } }) === null && rule.check({ items: { rows: [row('misc', '搁置', [])] } }) === null && rule.check({ items: { unreadable: 'no git' } }) === null)
    check('an overrun item still wakes through item-overrun (unchanged)', RULES.find((one) => one.id === 'item-overrun').level === 'wake')
}

// ---- ⑤ `node scripts/work.mjs` reads a fixture item, its hands and its ledger ------------------
{
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'work-items-'))
    const write = (file, text) => {
        fs.mkdirSync(path.dirname(path.join(dir, file)), { recursive: true })
        fs.writeFileSync(path.join(dir, file), text)
    }
    write('internal/work/tools/item.toml', 'title = "工具"\nowner = "coordinator"\nstage = "开发"\nsince = "2026-12-01T00:00+08:00"\nbranches = []\ncriteria = []\nlinks = []\n')
    write('internal/work/tools/history.md', '# 工具\n\n## 2026-12-01T09:00+08:00 决策者：派工\n\nD-1202-027 一件。\n')
    write('internal/work/ssa/item.toml', 'title = "SSA"\nowner = "coordinator"\nstage = "设计"\nsince = "2026-12-01T00:00+08:00"\nbranches = []\ncriteria = []\nlinks = []\n')
    write('internal/work/ssa/history.md', '# SSA\n')
    const logFile = path.join(dir, 'channel.jsonl')
    fs.writeFileSync(logFile, [
        JSON.stringify({ kind: 'bind', at: 1, agent: 'lane-tools-x', slot: 'dev', lane: 'lane/tools-x', item: 'tools' }),
        JSON.stringify({ kind: 'say', at: 2, id: 'D-1202-027', item: 'tools', text: '[tools] 一件' }),
        JSON.stringify({ kind: 'say', at: 3, id: 'D-1202-028', item: 'tools', text: '[tools] 又一件' }),
        '',
    ].join('\n'))
    const git = (args) => spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' })
    git(['init', '--quiet'])
    git(['add', '-A'])
    git(['-c', 'user.name=t', '-c', 'user.email=t@example.invalid', 'commit', '--quiet', '-m', 'fixture'])
    const work = path.join(root, 'scripts/work.mjs')
    const run = (extra) => spawnSync(process.execPath, [work, '--root', dir, '--no-fetch', '--now', '2026-12-02T09:00:00+08:00', ...extra], { encoding: 'utf8' })
    const withLog = run(['--log', logFile])
    check('work.mjs reads the fixture items', withLog.status === 0 && /tools/.test(withLog.stdout) && /ssa/.test(withLog.stdout), withLog.stderr.trim())
    check('a bound lane shows as the hand on its item', /lane-tools-x/.test(withLog.stdout), withLog.stdout.split('\n').find((line) => line.includes('tools')) || '')
    check('a dispatch the history does not record is marked, the recorded one is not', /派工未落账：D-1202-028（事项 tools）/.test(withLog.stdout) && !/派工未落账：[^\n]*D-1202-027/.test(withLog.stdout), withLog.stdout)
    const json = run(['--log', logFile, '--json'])
    const parsed = JSON.parse(json.stdout)
    check('--json carries the same ledger', parsed.rows.find((row) => row.id === 'tools').unrecorded.join(',') === 'D-1202-028（事项 tools）', json.stdout.slice(0, 200))
    // A file that does not parse is one item's problem: the table still reads, the file is named with
    // where it stands, and the exit code says the reading is not clean.
    write('internal/work/bad/item.toml', 'title = "坏"\ncriteria = [ { a = 1 } ]\n')
    const withBad = run(['--log', logFile])
    check('an item file that does not parse is named with file, line and column', withBad.status === 1 && /internal\/work\/bad\/item\.toml:2:\d+ 读不通/.test(withBad.stdout), withBad.stdout.split('\n').slice(-2).join(' | '))
    check('the rest of the table is still a reading when one file does not parse', /tools/.test(withBad.stdout) && /ssa/.test(withBad.stdout), withBad.stdout.slice(0, 160))
    write('internal/work/bad/item.toml', 'title = "好"\ncriteria = ["a"]\n')
    const fixed = run(['--log', logFile])
    check('with the file fixed the exit code goes back to 0', fixed.status === 0 && !/读不通/.test(fixed.stdout), `status=${fixed.status}`)
    const noLog = run(['--log', 'none'])
    check('with no channel log it says so instead of claiming nobody holds the item', /没有通道日志/.test(noLog.stdout) && noLog.status === 0, noLog.stdout.split('\n')[0])
    const show = run(['--log', logFile, 'show', 'tools'])
    check('show prints the hand and the unrecorded dispatch', /经手人：lane-tools-x/.test(show.stdout) && /派工未落账：D-1202-028/.test(show.stdout), show.stdout)
    fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`\noversight-items-enforce: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
