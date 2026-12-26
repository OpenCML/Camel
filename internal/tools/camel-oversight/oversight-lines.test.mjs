// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The self-check of lines.js. Run: node internal/tools/camel-oversight/oversight-lines.test.mjs
import assert from 'node:assert/strict'
import { RULES } from './rules.js'
import { HOUR, MINUTE, handsOf, haltedLines, judgeBind, judgeSay, loadLines, readRefs, readTrees, strays, bindProblem, cardOfBranch, cardState, problems, readLine, report, sayProblem, stopped, writeCards } from './lines.js'

let ran = 0
const check = (name, body) => {
    try {
        body()
        ran++
    } catch (error) {
        console.error(`FAIL ${name}\n${error.message}`)
        process.exitCode = 1
    }
}

const head = (kind, more = '') => `title = "t"\nkind = "${kind}"\ndone = ["d"]\nnext = "n"\n${more}`
const card = (id, more = '') => `[[card]]\nid = "${id}"\ndo = "a"\ndone = "b"\n${more}`
const front = readLine('front', head('standing', 'seats = 2 # lanes\nrank = 1\n'), card('C-1216-48') + card('C-1216-4'))
const bugs = readLine('bugs', head('defect', 'seats = 1\n'), card('C-1216-50') + card('C-1216-51'))
const lang = readLine('lang', head('normal', 'rank = 1\n'), card('C-1216-60', 'after = ["C-1216-48"]\n'))
const lines = [front, bugs, lang]
const rows = [
    { agent: 'a', card: 'C-1216-48' },
    { agent: 'b', card: 'C-1216-4' },
    { agent: 'c', card: 'C-1216-50' },
    { agent: 'd', card: 'C-1216-60' },
]

check('a file reads, and what is written reads back the same', () => {
    assert.equal(front.seats, 2)
    const cards = [{ id: 'C-1-1', do: 'say "x" \\ y\nz', done: 'b', after: ['C-1-2'], hold: 'h', page: '' }]
    assert.deepEqual(readLine('l', head('normal'), writeCards(cards)).cards, cards)
})
check('a row that cannot be read throws with its number', () => {
    assert.throws(() => readLine('l', head('normal') + 'pause = nope\n', ''), /l\/line\.toml:5/)
    assert.throws(() => readLine('l', head('normal') + 'next = "again"\n', ''), /given twice/)
    assert.throws(() => readLine('l', head('normal'), 'id = "C-1-1"\n'), /outside a \[\[card\]\]/)
})
check('lines written by the rules have no problem', () => assert.deepEqual(problems(lines), []))
check('each broken rule of writing is named', () => {
    const say = (line, closed) => problems([line], closed).join('\n')
    assert.match(say(readLine('l', head('normal'), '[[card]]\nid = "C-1-1"\ndo = "a"\n')), /缺 done/)
    assert.match(say(readLine('l', head('normal'), `[[card]]\nid = "C-1-1"\ndo = "${'字'.repeat(201)}"\ndone = "b"\n`)), /do 有 201 字/)
    assert.equal(say(readLine('l', head('normal'), `[[card]]\nid = "C-1-1"\ndo = "${'字'.repeat(200)}"\ndone = "b"\n`)), '')
    assert.match(say(readLine('l', head('normal'), card('C-1-1') + card('C-1-1'))), /编号重复/)
    assert.match(say(readLine('l', head('normal'), card('C-1-1')), new Set(['C-1-1'])), /已经关掉/)
    assert.match(say(readLine('l', head('normal'), card('C-1-1', 'after = ["C-1-9"]\n'))), /不存在的卡 C-1-9/)
    assert.equal(say(readLine('l', head('normal'), card('C-1-1', 'after = ["C-1-9"]\n')), new Set(['C-1-9'])), '')
    assert.match(say(readLine('l', head('normal'), card('C-1-1', 'after = ["C-1-2"]\n') + card('C-1-2', 'after = ["C-1-1"]\n'))), /绕回自己/)
    assert.match(say(readLine('l', head('standing'), '')), /要写 seats/)
    assert.match(say(readLine('l', head('normal', 'seats = 1\n'), '')), /不写 seats/)
    assert.match(say(readLine('l', head('idea'), '')), /kind 只能是/)
    assert.match(say(readLine('l', head('normal', 'stage = "x"\n'), '')), /不认识的字段 stage/)
})
check('a branch goes to the longest id it starts with', () => {
    const ids = ['C-1216-4', 'C-1216-48', 'C-1216-48-2']
    assert.equal(cardOfBranch(ids, 'lane/C-1216-48-select'), 'C-1216-48')
    assert.equal(cardOfBranch(ids, 'lane/C-1216-48-2-select'), 'C-1216-48-2')
    assert.equal(cardOfBranch(ids, 'lane/C-1216-4'), 'C-1216-4')
    assert.equal(cardOfBranch(ids, 'lane/C-1216-49'), null)
    assert.equal(cardOfBranch(ids, 'fsh-dev'), null)
})
check('the first state that holds is the state', () => {
    const none = { hands: 0, open: [], landed: false }
    const open = (id) => id === 'C-1216-48'
    const plain = front.cards[0]
    assert.equal(cardState({ ...plain, hold: 'x' }, { ...none, hands: 1 }, open), '搁置')
    assert.equal(cardState(lang.cards[0], none, open), '等前面的')
    assert.equal(cardState(lang.cards[0], { ...none, hands: 1 }, open), '在做')
    assert.equal(cardState(lang.cards[0], { ...none, open: [{ handedBack: true }] }, open), '已交回')
    assert.equal(cardState(plain, { ...none, landed: true }, open), '已合入')
    assert.equal(cardState(plain, { hands: 1, landed: true, open: [{ handedBack: false }] }, open), '在做')
    assert.equal(cardState(plain, { hands: 1, landed: false, open: [{ handedBack: true }] }, open), '已交回')
    assert.equal(cardState(plain, none, open), '没人做')
    assert.equal(cardState(plain, { ...none, hands: 1, landed: true }, open), '在做')
})
check('a standing seat is not taken away, whatever the reason given', () => {
    assert.match(bindProblem(lines, rows, { agent: 'a', card: 'C-1216-60' }), /占着常驻线 front/)
    assert.match(bindProblem(lines, rows, { agent: 'a', card: 'C-1216-51', blocks: '发布' }), /占着常驻线 front/)
    assert.match(bindProblem(lines, rows, { agent: 'a', card: null }), /占着常驻线 front/)
    assert.equal(bindProblem(lines, rows, { agent: 'a', card: 'C-1216-4' }), null)
    assert.equal(bindProblem(lines, [...rows, { agent: 'e', card: 'C-1216-4' }], { agent: 'a', card: 'C-1216-60' }), null)
    assert.equal(bindProblem([{ ...front, pause: 'w' }, bugs, lang], rows, { agent: 'a', card: 'C-1216-60' }), null)
})
check('defects stay within their seats unless they hold something up', () => {
    assert.match(bindProblem(lines, rows, { agent: 'd', card: 'C-1216-51' }), /名额已满/)
    assert.equal(bindProblem(lines, rows, { agent: 'd', card: 'C-1216-51', blocks: '发布' }), null)
    assert.equal(bindProblem(lines, rows, { agent: 'c', card: 'C-1216-51' }), null)
    assert.match(bindProblem(lines, rows, { agent: 'd', card: 'C-9-9' }), /没有这张卡.*快车道/)
    assert.match(bindProblem(lines, rows, { agent: 'd', card: 'internal/work/lines/lang/cards.toml' }), /填卡号/)
})
check('a standing line stops when it is short of hands or without a commit', () => {
    const now = 100 * HOUR
    const seen = { hands: 2, shortSince: null, movedAt: now, busy: false }
    assert.equal(stopped(front, seen, now), null)
    assert.match(stopped(front, { ...seen, hands: 1, shortSince: now - 30 * MINUTE }, now), /只有 1 条/)
    assert.equal(stopped(front, { ...seen, hands: 1, shortSince: now - 29 * MINUTE }, now), null)
    assert.match(stopped(front, { ...seen, movedAt: now - 3 * HOUR }, now), /3 小时 没有新提交/)
    assert.equal(stopped(front, { ...seen, movedAt: now - 3 * HOUR, busy: true }, now), null)
    assert.equal(stopped({ ...front, pause: 'w' }, { ...seen, hands: 0, shortSince: 0 }, now), null)
    assert.equal(stopped(lang, { ...seen, hands: 0, shortSince: 0, movedAt: 0 }, now), null)
})
check('while a standing line is stopped, only three kinds of dispatch pass', () => {
    const halted = new Map([['front', 'front：停了']])
    assert.match(sayProblem(lines, halted, { about: 'lang' }), /常驻线停着/)
    assert.match(sayProblem(lines, halted, { about: 'C-1216-50' }), /常驻线停着/)
    assert.equal(sayProblem(lines, halted, { about: 'C-1216-48' }), null)
    assert.equal(sayProblem(lines, halted, { about: '', reply: 'm-1' }), null)
    assert.equal(sayProblem(lines, halted, { about: 'C-1216-50', blocks: '发布' }), null)
    assert.equal(sayProblem(lines, new Map(), { about: 'lang' }), null)
    assert.match(sayProblem(lines, new Map(), { about: 'release-0-3-0', blocks: '发布' }), /没有这一个/)
})
check('the report puts standing lines first and names one without a result', () => {
    const now = 100 * HOUR
    const view = (line) => ({ states: ['在做'], stopped: null, result: line.id === 'front' ? { at: now - 25 * HOUR, text: 'r' } : null, forced: line.id === 'bugs' ? 2 : 0 })
    const out = report([lang, bugs, front], view, now)
    assert.match(out[0], /^front.*24 小时没有结果/)
    assert.match(out[1], /^bugs.*强行通过 2 次/)
    assert.match(out[2], /^lang.*还没有结果$/)
})

const trees = new Map([['d:/wt/a', 'lane/C-1216-4-now'], ['d:/wt/z', 'lane/C-1216-999-unknown']])
const members = [
    { id: 'a', name: 'na', activity: 'running', slot: 'dev', worktree: 'D:\\wt\\A', lane: 'lane/C-1216-48-before' },
    { id: 'b', name: 'nb', activity: 'running', slot: 'dev', worktree: null, lane: 'lane/C-1216-48-x' },
    { id: 'z', name: 'nz', activity: 'running', slot: 'buffer', worktree: 'D:/wt/z', lane: null },
    { id: 'm', name: 'nm', activity: 'running', slot: 'merge', worktree: 'D:/wt/m', lane: 'merge-seat' },
]
check('a child works on what its worktree has checked out, not on what its row says', () => {
    const hands = handsOf(lines, members, trees)
    assert.deepEqual(hands.map((row) => [row.agent, row.card]), [['a', 'C-1216-4'], ['b', 'C-1216-48'], ['z', null]])
    const found = strays(lines, hands, members).map((one) => one.text)
    assert.equal(found.length, 2)
    assert.match(found[0], /绑的是 C-1216-48，实际在做 C-1216-4/)
    assert.match(found[1], /不是任何一张卡/)
})
check('a stopped line is timed from the first look that saw it short, and from a commit or a new card', () => {
    const hands = handsOf(lines, members.slice(0, 1), trees)
    const none = { open: [], landed: new Map() }
    const start = 100 * HOUR
    const first = haltedLines(lines, hands, none, [], {}, start)
    assert.equal(first.halted.size, 0)
    assert.match(haltedLines(lines, hands, none, [], first.memo, start + 30 * MINUTE).halted.get('front'), /只有 1 条/)
    const full = handsOf(lines, members.slice(0, 2), trees)
    const took = haltedLines(lines, full, none, [], first.memo, start + 30 * MINUTE)
    assert.equal(took.halted.size, 0)
    const later = start + 4 * HOUR
    assert.match(haltedLines(lines, full, none, [], took.memo, later).halted.get('front'), /没有新提交/)
    assert.equal(haltedLines(lines, full, { open: [], landed: new Map([['lane/C-1216-48-x', later - HOUR]]) }, [], took.memo, later).halted.size, 0)
    assert.equal(haltedLines(lines, full, none, ['lane/C-1216-48-x'], took.memo, later).halted.size, 0)
    assert.equal(haltedLines(lines, full, { open: [{ name: 'lane/C-1216-48-x', at: later - HOUR }], landed: new Map() }, [], took.memo, later).halted.size, 0)
})
check('an empty seat is no stop while every card left waits for another one', () => {
    const none = { open: [], landed: new Map() }
    const held = readLine('front', head('standing', 'seats = 2\n'), card('C-1216-48') + card('C-1216-4', 'after = ["C-1216-48"]\n'))
    const look = (line, memo, now) => haltedLines([line], rows.slice(0, 1), none, [], memo, now)
    assert.equal(look(held, look(held, {}, HOUR).memo, 2 * HOUR).halted.size, 0)
    const free = readLine('front', head('standing', 'seats = 2\n'), card('C-1216-48') + card('C-1216-4'))
    assert.equal(look(free, look(free, {}, HOUR).memo, 2 * HOUR).halted.size, 1)
})
check('a look keeps, for every line, the cards a lane could start on and none has', () => {
    const none = { open: [], landed: new Map() }
    const waiting = (all) => Object.fromEntries(Object.entries(haltedLines(all, rows.slice(0, 1), none, [], {}, HOUR).memo).map(([id, one]) => [id, one.waiting]))
    assert.deepEqual(waiting(lines), { front: ['C-1216-4'], bugs: ['C-1216-50', 'C-1216-51'], lang: [] })
    assert.deepEqual(waiting([{ ...bugs, pause: 'p' }]), { bugs: [] })
})
check('a look names the open cards whose branches have all landed, an hour after the last one', () => {
    const landed = { open: [], landed: new Map([['lane/C-1216-50-x', HOUR]]) }
    const names = (refs, hands, now) => haltedLines(lines, hands, refs, [], {}, now).memo.bugs.landed
    assert.deepEqual(names(landed, rows.slice(0, 1), 2 * HOUR), ['C-1216-50'])
    assert.deepEqual(names(landed, rows.slice(0, 1), 2 * HOUR - MINUTE), [])
    assert.deepEqual(names({ ...landed, open: [{ name: 'lane/C-1216-50-y', at: HOUR, handedBack: true }] }, rows.slice(0, 1), 2 * HOUR), [])
    const said = RULES.find((one) => one.id === 'landed-cards').check({ lines: { memo: { bugs: { landed: ['C-1216-50'] }, front: {} } } })
    assert.match(said.text, /1 张：C-1216-50/)
})
check('a branch whose card waits for another, or is put aside, is not one the merging is late for', () => {
    const refs = { open: ['lane/C-1216-4-x', 'lane/C-1216-48-x'].map((name) => ({ name, at: 0, handedBack: false })), landed: new Map() }
    const late = (extra) => {
        const line = readLine('front', head('standing', 'seats = 1\n'), card('C-1216-48') + card('C-1216-4', extra))
        const memo = haltedLines([line], [], refs, [], {}, HOUR).memo
        const rows = [{ branch: 'lane/C-1216-4-x', waitHours: 20 }, { branch: 'lane/C-1216-48-x', waitHours: 14 }]
        return RULES.find((one) => one.id === 'merge-stalled').check({ m: { branches: { rows } }, limits: { maxWaitHours: 12 }, lines: { memo } }).key
    }
    assert.equal(late(''), 'lane/C-1216-4-x')
    assert.equal(late('after = ["C-1216-48"]\n'), 'lane/C-1216-48-x')
    assert.equal(late('hold = "h"\n'), 'lane/C-1216-48-x')
})
check('a gate that watches lets through what a gate that refuses stops, and a reason passes both', () => {
    const take = { agent: 'a', slot: 'dev', card: 'C-1216-60' }
    assert.equal(judgeBind({ mode: 'watch', lines }, rows, take).verdict, 'would-refuse')
    assert.equal(judgeBind({ mode: 'refuse', lines }, rows, take).verdict, 'refused')
    const forced = judgeBind({ mode: 'refuse', lines }, rows, { ...take, force: 'r' })
    assert.equal(forced.verdict, 'forced')
    assert.match(forced.why, /强行通过：r/)
    assert.equal(judgeBind({ mode: 'refuse', lines }, rows, { agent: 'a', slot: 'buffer' }).verdict, 'refused')
    assert.equal(judgeBind({ mode: 'refuse', lines }, rows, { agent: 'a', slot: null }).verdict, 'refused')
    assert.equal(judgeBind({ mode: 'refuse', lines }, rows, { agent: 'q', slot: 'dev' }).verdict, 'refused')
    assert.equal(judgeBind({ mode: 'refuse', lines }, rows, { agent: 'q', slot: 'merge' }).verdict, 'pass')
    const halted = new Map([['front', 'x']])
    assert.deepEqual(judgeSay({ mode: 'refuse', lines }, halted, { about: 'C-1216-60' }).verdict, 'refused')
    assert.deepEqual(judgeSay({ mode: 'refuse', lines }, halted, { about: 'front' }), { verdict: 'pass', why: '', line: 'front' })
})
{
    const files = { 'policy.toml': 'mode = "refuse"\n', 'front/line.toml': head('standing', 'seats = 1\n'), 'front/cards.toml': card('C-1-1'), 'front/history.md': '## 2026-01-01T00:00+08:00 关卡 C-1-2（abcdef1234）：r\n' }
    const git = async (args) => args[0] === 'ls-tree' ? Object.keys(files).map((f) => `internal/work/lines/${f}`).join('\n') : files[args[1].split(':internal/work/lines/')[1]]
    const data = await loadLines(git, 'x')
    const absent = await loadLines(async () => '', 'x')
    const read = await readTrees(async () => 'worktree D:/wt/A\nHEAD 1\nbranch refs/heads/lane/x\n\nworktree D:/wt/b\nHEAD 1\ndetached\n')
    const refs = await readRefs(async (args) => (args[0] === 'log' ? '20 Merge the batch built at 12ab: lane/a, dm/b\n10 Merge lane/c into integration\n5 Merge lane/a into integration\n5 generated files' : ''), 'origin', new Map())
    check('a branch has landed whether it was merged alone or in a batch', () => assert.deepEqual([...refs.landed], [['lane/a', 20000], ['dm/b', 20000], ['lane/c', 10000]]))
    check('the lines are read off a ref, and a ref without any reads as none', () => {
        assert.equal(data.mode, 'refuse')
        assert.equal(data.lines[0].cards[0].id, 'C-1-1')
        assert.equal(data.closed.get('C-1-2').text, 'r')
        assert.equal(absent, null)
        assert.deepEqual([...read], [['d:/wt/a', 'lane/x']])
    })
}

console.log(`${ran} checks passed`)
