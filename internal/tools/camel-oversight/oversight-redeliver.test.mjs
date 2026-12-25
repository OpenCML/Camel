// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A session that restarts claims the channel from a new one; what was queued for the old one
// is gone with it. The dispatches the new session is owed again are the recent ones that went to
// another session, that nobody answered and that nothing replaced -- not the ones it answered, not
// the ones a reorganized message took back, not old ones, and not its own.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = here
// Set before the plugin is loaded: it finds its machine-local config, and the live log that config
// names, under the home directory it sees at load.
const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-redeliver-'))
process.env.USERPROFILE = path.join(sandbox, 'home')
process.env.HOME = process.env.USERPROFILE
const { apply, unansweredDispatches, lostInRestart } = await import(pathToFileURL(path.join(plugin, 'index.js')).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const hour = 3_600_000
const now = 100 * hour
const say = (id, session, hoursAgo) => [id, { kind: 'say', id, session, at: now - hoursAgo * hour, text: `text of ${id}` }]
const delivered = new Map([
    say('D-1', 'old', 1),
    say('D-2', 'old', 2),
    say('D-3', 'old', 3),
    say('D-4', 'old', 9),
    say('D-5', 'new', 1),
    say('D-6', 'old', 0.5),
])
const acks = new Map([['D-2', { id: 'D-2' }]])
const superseded = new Map([['D-3', 'D-9']])

const owed = unansweredDispatches(delivered, acks, superseded, 'new', now, 6).map((entry) => entry.id)
check('owed: the unanswered, unreplaced, recent dispatches of the previous session, oldest first', owed.join(',') === 'D-1,D-6', owed.join(','))
check('an answered dispatch is not delivered again', !owed.includes('D-2'))
check('a dispatch a reorganized message replaced is not delivered again', !owed.includes('D-3'))
check('one older than the window is not delivered again', !owed.includes('D-4'))
check('one already delivered to this session is not delivered again', !owed.includes('D-5'))
// Which session the dispatches went to is what decides: the old session, were it to claim back, is owed
// only what went to the other one.
const back = unansweredDispatches(delivered, acks, superseded, 'old', now, 6).map((entry) => entry.id)
check('a session is never owed what it was already sent', back.join(',') === 'D-5', back.join(','))

// The host restarts and the same session goes on: its queue was in memory. Owed again is what was
// filed to it before the start and never seen to leave the queue.
const filed = (id, hoursAgo) => [id, { ...say(id, 'boss', hoursAgo)[1], messageId: `m-${id}` }]
const ledger = new Map([filed('R-1', 1), filed('R-2', 2), filed('R-3', 3), filed('R-4', 4), filed('R-5', 5), filed('R-6', 9), filed('R-7', -1), say('R-8', 'old', 1)])
const lost = lostInRestart(ledger, new Map([['R-2', {}]]), new Map([['R-3', 'R-9']]), 'boss', new Set(['m-R-4']), (id) => id === 'm-R-5', now, 6)
check('a restart owes only what was unanswered, unreplaced, unread and is not queued', lost.map((entry) => entry.id).join(',') === 'R-1', lost.map((entry) => entry.id).join(','))

// The same through the plugin itself: two starts over one log.
const logFile = path.join(sandbox, 'log.jsonl')
const at = Date.now() - 60_000
fs.writeFileSync(logFile, [{ kind: 'claim', session: 'boss', at }, { kind: 'say', id: 'L-1', session: 'boss', at, text: 'first', messageId: 'm1' }, { kind: 'say', id: 'L-2', session: 'boss', at, text: 'second', messageId: 'm2' }].map((entry) => JSON.stringify(entry)).join('\n') + '\n')
const start = (queue) => {
    const sent = []
    const passes = []
    const boss = { id: 'boss', status: 'idle', session: { header: {} }, inject() {}, steer() {}, followup: (message) => (sent.push(message), queue.push(message)), inbox: { nextTurn: queue, nextStep: [], remove: () => false } }
    const nothing = () => () => {}
    apply({
        logger: { warn: (text) => console.log(text), info() {}, error() {}, debug() {} },
        effect: (fn) => (fn(), () => {}),
        get: () => undefined,
        agents: { list: () => [boss], get: (id) => (id === 'boss' ? boss : null), currentInitiator: () => null },
        tools: { register: nothing }, on: nothing, inject: nothing, systemPrompt: { context: nothing },
        timer: { interval: (fn, ms) => (ms === 60_000 && passes.push(fn), () => {}), timeout: nothing },
        webServer: { register: nothing },
    }, { repo: '', logFile })
    return { sent, pass: () => passes.forEach((fn) => fn()) }
}
const text = (message) => message.content[0].text
const queue = [{ id: 'm2' }]
const first = start(queue)
first.pass()
check('the lost dispatch is sent again once, the queued one is left alone', first.sent.length === 1 && text(first.sent[0]).includes('first') && !text(first.sent[0]).includes('second'))
first.pass()
check('a second pass sends nothing more', first.sent.length === 1)
queue.length = 0
first.pass()
const second = start([])
second.pass()
check('what was read before the restart is not sent again', second.sent.length === 0, second.sent.map(text).join(' | '))
fs.rmSync(sandbox, { recursive: true, force: true })

console.log(`oversight-redeliver: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
