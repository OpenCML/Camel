// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The self-check of lines.mjs over a scratch repository. Run: node scripts/lines.test.mjs
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'

const tool = path.join(path.dirname(fileURLToPath(import.meta.url)), 'lines.mjs')
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'lines-test-'))
const git = (...args) => {
    const out = spawnSync('git', ['-C', root, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' })
    assert.equal(out.status, 0, out.stderr)
    return out.stdout.trim()
}
const lines = (...args) => {
    const out = spawnSync(process.execPath, [tool, '--root', root, ...args], { encoding: 'utf8' })
    return { rc: out.status, text: out.stdout + out.stderr }
}
const file = (name) => path.join(root, 'internal/work/lines/front', name)

try {
    git('init', '-q')
    fs.mkdirSync(file(''), { recursive: true })
    fs.writeFileSync(file('line.toml'), 'title = "t"\nkind = "standing"\nseats = 1\ndone = ["d"]\nnext = "n"\n')
    git('commit', '-q', '--allow-empty', '-m', 'base')
    const base = git('rev-parse', 'HEAD')
    git('checkout', '-q', '-b', 'side')
    git('commit', '-q', '--allow-empty', '-m', 'work')
    const side = git('rev-parse', 'HEAD')
    git('update-ref', 'refs/remotes/origin/integration', base)
    git('update-ref', 'refs/remotes/origin/lane/C-9-1-work', side)

    assert.equal(lines('add', 'front', 'C-9-1', '--do', 'a', '--done', 'b').rc, 0)
    assert.equal(lines('add', 'front', 'C-9-2', '--do', 'a', '--done', 'b', '--after', 'C-9-1').rc, 0)
    const before = fs.readFileSync(file('cards.toml'), 'utf8')
    assert.match(lines('add', 'front', 'C-9-3', '--do', 'a').text, /缺 done/)
    assert.match(lines('add', 'front', 'C-9-1', '--do', 'a', '--done', 'b').text, /编号重复/)
    assert.equal(fs.readFileSync(file('cards.toml'), 'utf8'), before, 'a refused card is not written')

    assert.match(lines('cards').text, /C-9-1 {2}没人做[^]*C-9-2 {2}等前面的/)
    const state = path.join(root, 'state.json')
    fs.writeFileSync(state, JSON.stringify({ lanes: { lanes: [{ name: 'x', lane: 'lane/C-9-1-work' }] } }))
    assert.match(lines('cards', '--state', state).text, /C-9-1 {2}在做/)
    fs.writeFileSync(file('history.md'), `- 交回：lane/C-9-1-work@${side.slice(0, 7)} 时刻 x\n`)
    assert.match(lines('cards', '--state', state).text, /C-9-1 {2}已交回/)
    fs.writeFileSync(state, JSON.stringify({ lanes: { lanes: [{ id: 'x', lane: 'lane/C-9-1-work' }] }, lines: { halted: [['front', 'no commit']], gates: [{ line: 'front', verdict: 'forced' }] } }))
    assert.match(lines('--state', state).text, /停着：no commit.*强行通过 1 次/)

    assert.match(lines('close', 'C-9-1', '--commit', side, '--result', 'r').text, /is not on/)
    git('checkout', '-q', '--detach', base)
    git('merge', '-q', '--no-ff', '-m', 'Merge lane/C-9-1-work into integration', side)
    git('update-ref', 'refs/remotes/origin/integration', 'HEAD')
    assert.match(lines('cards').text, /C-9-1 {2}已合入/)
    assert.equal(lines('close', 'C-9-1', '--commit', side, '--result', 'two places became one').rc, 0)
    assert.match(lines('cards').text, /^front {2}C-9-2 {2}没人做/)
    assert.match(lines().text, /上次结果 .*two places became one/)
    assert.match(lines('add', 'front', 'C-9-1', '--do', 'a', '--done', 'b').text, /已经关掉/)
    assert.equal(lines('close', 'C-9-2', '--drop', 'no need').rc, 0)
    assert.match(lines('check').text, /0 open card\(s\), 2 closed/)
    assert.match(lines().text, /two places became one/, 'a dropped card is not a result')

    const text = (...cards) => cards.map(([id, what]) => `[[card]]\nid = "${id}"\ndo = "${what}"\ndone = "d"\n`).join('\n')
    const merge = (...sides) => {
        const files = sides.map((side, i) => path.join(root, `side${i}`))
        sides.forEach((side, i) => fs.writeFileSync(files[i], text(...side)))
        return { rc: lines('merge', ...files).rc, text: fs.readFileSync(files[1], 'utf8') }
    }
    const [one, two, three] = [['C-8-1', 'a'], ['C-8-2', 'b'], ['C-8-3', 'c']]
    assert.deepEqual(merge([one], [one, two], [one, three]), { rc: 0, text: text(one, two, three) }, 'each side opened a card')
    assert.deepEqual(merge([one, two], [two], [one, ['C-8-2', 'new']]), { rc: 0, text: text(['C-8-2', 'new']) }, 'one side closed, the other changed another card')
    assert.equal(merge([one], [['C-8-1', 'x']], [['C-8-1', 'y']]).rc, 1, 'one card changed two ways')
    assert.match(merge([one], [], [['C-8-1', 'y']]).text, /<<<<<<</, 'closed here and changed there')

    fs.appendFileSync(file('line.toml'), 'stage = "x"\n')
    assert.equal(lines('check').rc, 1)
    console.log('lines.mjs: all checks passed')
} finally {
    fs.rmSync(root, { recursive: true, force: true })
}
