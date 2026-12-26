// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The whole plugin over a scratch repository and stand-in sessions: a binding and a dispatch go through
// the lines' rules as the pushed line states them, in both modes, and a push changes the rules in force.
// Run: node internal/tools/camel-oversight/oversight-gates.test.mjs
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { execFileSync } from '../../../scripts/lib/child-process.mjs'

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-gates-'))
process.env.USERPROFILE = process.env.HOME = path.join(top, 'home')
fs.mkdirSync(path.join(top, 'home', '.camel-oversight'), { recursive: true })
const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.join(top, 'repo')
const logFile = path.join(top, 'log.jsonl')
let ran = 0
let failed = 0
const check = (name, ok, detail = '') => {
    ran++
    if (ok) return
    failed++
    console.log(`FAIL ${name}: ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`)
}
const git = (...args) => execFileSync('git', ['-C', root, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' }).trim()
const push = (files, message) => {
    for (const [name, text] of Object.entries(files)) {
        const at = path.join(root, name)
        fs.mkdirSync(path.dirname(at), { recursive: true })
        fs.writeFileSync(at, text)
    }
    git('add', '-A')
    git('commit', '-q', '--allow-empty', '-m', message)
    git('update-ref', 'refs/remotes/origin/integration', 'HEAD')
}
const line = (kind, seats) => `title = "t"\nkind = "${kind}"\n${seats ? `seats = ${seats}\n` : ''}done = ["d"]\nnext = "n"\n`
const card = (id) => `[[card]]\nid = "${id}"\ndo = "a"\ndone = "b"\n`
const L = 'internal/work/lines'

const agents = new Map()
const boss = { inject() {}, id: 'boss', status: 'running', session: { header: {} }, inbox: { nextTurn: [], nextStep: [], remove(id) { const at = this.nextTurn.findIndex((m) => m.id === id); if (at >= 0) this.nextTurn.splice(at, 1); return at >= 0 } }, got: [], followup(m) { this.got.push(m.content[0].text); this.inbox.nextTurn.push(m) }, steer(m) { this.got.push(m.content[0].text) } }
agents.set('boss', boss)
const child = (id) => agents.set(id, { id, status: 'running', session: { header: { parentSession: 'boss' } } })
const tools = new Map()
const routes = new Map()
const beats = []
const nothing = () => () => {}
const ctx = {
    logger: { warn: (m) => process.env.OVERSIGHT_TEST_LOG && console.log(m), info() {}, error() {}, debug() {} },
    effect: (fn) => fn(),
    get: () => undefined,
    agents: { list: () => [...agents.values()], get: (id) => agents.get(id) ?? null, currentInitiator: () => null },
    tools: { register: (tool) => (tools.set(tool.name, tool), () => {}) },
    on: nothing,
    inject: nothing,
    systemPrompt: { context: nothing },
    timer: { interval: nothing, timeout: (fn) => (beats.push(fn), () => {}) },
    webServer: { register: ({ path: at, handler }) => (routes.set(at, handler), () => {}) },
}
const call = (at, method, body) =>
    new Promise((resolve) => {
        const on = (event, fn) => {
            if (event === 'data' && body) fn(Buffer.from(JSON.stringify(body)))
            if (event === 'end') fn()
        }
        void routes.get(at)({ method, url: at, headers: {}, on }, { writeHead(status) { this.status = status }, end(text) { resolve({ status: this.status, body: JSON.parse(text) }) } })
    })
const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms))
let beaten = 0
const listen = () => void routes.get('/oversee/events')({ method: 'GET', url: '/oversee/events', headers: {}, on() {} }, { writeHead() {}, on() {}, end() {}, write: (frame) => { if (frame.includes('"kind":"beat"')) beaten++ } })
// A beat is over when it says so on the event stream; a new one started before that would be skipped.
const beat = async () => {
    const before = beaten
    for (let i = 0; i < 400; i++) {
        if (i % 100 === 0) for (const fn of beats) fn()
        await pause(50)
        if (beaten > before) return (await call('/oversee/state', 'GET')).body
    }
    throw new Error('no beat finished')
}
const bind = async (args) => (await tools.get('oversight_bind').execute(args)).result
const say = (id, more) => call('/oversee/say', 'POST', { id, text: 'x', ...more })

try {
    fs.mkdirSync(root, { recursive: true })
    git('init', '-q')
    git('config', 'core.autocrlf', 'false')
    fs.writeFileSync(path.join(root, 'internal-tools'), '')
    const own = Object.fromEntries(['rules.js', 'measure.js', 'lines.js'].map((name) => [`internal/tools/camel-oversight/${name}`, fs.readFileSync(path.join(here, name), 'utf8').replace(/\r\n/g, '\n')]))
    push({ ...own }, 'before the lines')
    for (const id of ['a', 'b', 'c', 'd']) child(id)
    fs.writeFileSync(logFile, `${JSON.stringify({ kind: 'claim', session: 'boss', at: 1 })}\n`)
    const plugin = await import(pathToFileURL(path.join(here, 'index.js')).href)
    plugin.apply(ctx, { repo: root, logFile, fetch: false, buildHost: null, stateDir: path.join(top, 'state'), measureSeconds: 8 })
    listen()

    let state = await beat()
    check('without lines the state has none', state.lines === null, state.lines)
    check('without lines a dispatch cannot be filed', (await say('D-1', { about: 'lang' })).status === 409 && (await say('D-2', { text: '' })).status === 400)

    const files = {
        [`${L}/policy.toml`]: 'mode = "watch"\n',
        [`${L}/front/line.toml`]: line('standing', 1),
        [`${L}/front/cards.toml`]: card('C-1-1'),
        [`${L}/bugs/line.toml`]: line('defect', 1),
        [`${L}/bugs/cards.toml`]: `${card('C-1-2')}\n${card('C-1-3')}`,
        [`${L}/lang/line.toml`]: line('normal'),
        [`${L}/lang/cards.toml`]: card('C-1-4'),
    }
    push(files, 'the lines')
    for (const [name, branch] of [['wa', 'lane/C-1-1-x'], ['wd', 'lane/C-1-4-y']]) git('worktree', 'add', '-q', '-b', branch, path.join(top, name))
    state = await beat()
    check('the pushed lines are in force at the next beat', state.lines?.mode === 'watch' && state.lines.error === null, state.lines)
    check('a lane binds to a card', /^bound a/.test(await bind({ agent: 'a', slot: 'dev', lane: 'lane/C-1-1-x', worktree: path.join(top, 'wa'), card: 'C-1-1' })))
    check('a file given as the card is refused while watching too', /not a card/.test(await bind({ agent: 'a', slot: 'dev', lane: 'lane/C-1-1-x', card: `${L}/front/cards.toml` })))
    const watched = await bind({ agent: 'a', slot: 'dev', lane: 'lane/C-1-4-z', worktree: path.join(top, 'wa'), card: 'C-1-4' })
    state = await beat()
    check('while watching, taking a standing seat goes through and is told', /^bound a/.test(watched) && state.lines.gates.at(-1)?.verdict === 'would-refuse', [watched, state.lines.gates])
    check('the checkout says what the lane does, whatever its row says', state.lines.hands.find((row) => row.agent === 'a').card === 'C-1-1' && state.lines.strays.length > 0, state.lines.hands)

    push({ [`${L}/policy.toml`]: 'mode = "refuse"\n' }, 'refuse from here')
    state = await beat()
    check('one pushed word turns watching into refusing', state.lines.mode === 'refuse')
    const refused = await bind({ agent: 'a', slot: 'dev', lane: 'lane/x', card: 'C-1-2', blocks: '发布' })
    check('a standing seat is refused, for a defect that blocks too', /占着常驻线 front/.test(refused), refused)
    check('it is refused by way of another slot', /占着常驻线/.test(await bind({ agent: 'a', slot: 'buffer' })))
    check('and by way of releasing it', /占着常驻线/.test((await tools.get('oversight_unbind').execute({ agent: 'a' })).result))
    check('a binding without a card is refused', /卡号/.test(await bind({ agent: 'b', slot: 'dev', lane: 'lane/x' })))
    check('the branch named after a card names it, and the defect line fills', /^bound b/.test(await bind({ agent: 'b', slot: 'dev', lane: 'lane/C-1-2-words' })))
    check('and is full', /名额已满/.test(await bind({ agent: 'c', slot: 'dev', lane: 'lane/C-1-3', card: 'C-1-3' })))
    check('a defect that blocks passes', /^bound c/.test(await bind({ agent: 'c', slot: 'dev', lane: 'lane/C-1-3', card: 'C-1-3', blocks: '发布' })))
    check('a dispatch names a line or a card', (await say('D-3', {})).status === 409 && (await say('D-4', { about: 'lang' })).status === 202)
    check('what it is about reaches the coordinator', boss.got.at(-1).includes('D-4 · lang'), boss.got.at(-1))
    const lost = await say('D-5', { supersedes: ['D-4'] })
    check('a refused dispatch takes nothing out of the queue', lost.status === 409 && boss.inbox.nextTurn.length === 1, lost)
    const instead = await say('D-6', { about: 'lang', supersedes: ['D-4'] })
    check('one that passes replaces what it names', instead.status === 202 && instead.body.withdrawn.join() === 'D-4' && instead.body.queued === 1 && boss.inbox.nextTurn.length === 1, instead)
    const forced = await bind({ agent: 'a', slot: 'dev', lane: 'lane/x', worktree: path.join(top, 'wd'), card: 'C-1-4', force: 'the owner asked' })
    state = await beat()
    check('a reason passes, and the report counts it', /^bound a/.test(forced) && state.lines.gates.at(-1).verdict === 'forced' && state.lines.report.some((row) => /强行通过 1 次/.test(row)), state.lines)
    check('the forced one is told at once', fs.readFileSync(logFile, 'utf8').split('\n').filter(Boolean).map((row) => JSON.parse(row)).some((one) => one.kind === 'tell' && one.urgent && /强行通过/.test(one.text)))

    push({ [`${L}/lang/cards.toml`]: 'broken\n' }, 'a file that does not read')
    state = await beat()
    check('a broken file is said and the last rules stay', /cards\.toml:1/.test(state.lines.error) && state.lines.mode === 'refuse', state.lines)
    check('they still refuse', /名额已满/.test(await bind({ agent: 'd', slot: 'dev', lane: 'lane/C-1-3', card: 'C-1-3' })))
    push({ 'internal/tools/camel-oversight/measure.js': 'export const measure = () => new Promise(() => {})\n' }, 'a measurement that never ends')
    for (const fn of beats) fn()
    const logged = () => fs.readFileSync(logFile, 'utf8')
    for (let i = 0; i < 400 && !logged().includes('没测成'); i++) await pause(50)
    check('a measurement that never ends is given up and named', /没测成[^"]*the measurement gave no answer/.test(logged()))
    push({ 'internal/tools/camel-oversight/measure.js': own['internal/tools/camel-oversight/measure.js'] }, 'the measurement answers again')
    agents.delete('b')
    push({ [`${L}/lang/cards.toml`]: card('C-1-4') }, 'mended')
    state = await beat()
    check('a child that is gone holds no seat', state.lines.error === null && !state.lines.hands.some((row) => row.agent === 'b'), state.lines)
} finally {
    try {
        fs.rmSync(top, { recursive: true, force: true })
    } catch {
        // a worktree a git process still reads stays in the temporary directory
    }
}
console.log(`oversight-gates: ${ran} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
