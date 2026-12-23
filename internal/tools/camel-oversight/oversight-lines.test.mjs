// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The self-check of lines.js. Run: node internal/tools/camel-oversight/oversight-lines.test.mjs
import assert from 'node:assert/strict'
import { HOUR, MINUTE, bindProblem, cardOfBranch, cardState, problems, readLine, report, sayProblem, stopped, writeCards } from './lines.js'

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
    assert.equal(cardState(lang.cards[0], { ...none, hands: 1 }, open), '等前面的')
    assert.equal(cardState(plain, { ...none, landed: true }, open), '已合入')
    assert.equal(cardState(plain, { hands: 1, landed: true, open: [{ handedBack: false }] }, open), '在做')
    assert.equal(cardState(plain, { hands: 1, landed: false, open: [{ handedBack: true }] }, open), '已交回')
    assert.equal(cardState(plain, none, open), '没人做')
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
    assert.match(bindProblem(lines, rows, { agent: 'd', card: 'C-9-9' }), /没有这张卡/)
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

console.log(`${ran} checks passed`)
