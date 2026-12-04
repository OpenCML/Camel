// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A coordinator that restarts claims the channel from a new session; what was queued for the old one
// is gone with it. The dispatches the new session is owed again are the recent ones that went to
// another session, that nobody answered and that nothing replaced -- not the ones it answered, not
// the ones a reorganized message took back, not old ones, and not its own.

import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = path.resolve(here, '../../internal/tools/camel-oversight')
const { unansweredDispatches } = await import(pathToFileURL(path.join(plugin, 'index.js')).href)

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

console.log(`oversight-redeliver: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
