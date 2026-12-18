// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A dispatch queued behind the watched session's turn is news once it has waited the limit, or once
// the turn holding it has run that long: a reorganize gives the queue a fresh message, so the
// message's own age alone can stay under the limit for as long as the turn runs.

import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = path.resolve(here, '../../internal/tools/camel-oversight')
const { RULES } = await import(pathToFileURL(path.join(plugin, 'rules.js')).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const rule = RULES.find((one) => one.id === 'dispatch-stuck')
const limits = { stuckMinutes: 15 }
const minute = 60_000
const now = 1000 * minute
const running = (minutes) => ({ status: 'running', since: now - minutes * minute })

check('the rule is there', Boolean(rule))

const old = rule.check({ stuck: [{ id: 'D-1', minutes: 20 }], limits, target: running(20), now })
check('a dispatch queued 20 minutes is news', old !== null)

const young = rule.check({ stuck: [{ id: 'D-2', minutes: 3 }], limits, target: running(70), now })
check('a young dispatch behind a 70-minute turn is news', young !== null)
check('the text names the turn age', young !== null && young.text.includes('70 分钟'), young && young.text)

const fresh = rule.check({ stuck: [{ id: 'D-3', minutes: 3 }], limits, target: running(5), now })
check('a young dispatch behind a short turn is not news', fresh === null)

const idle = rule.check({ stuck: [{ id: 'D-4', minutes: 3 }], limits, target: { status: 'idle', since: now - 90 * minute }, now })
check('an idle session does not count its idle time as a turn', idle === null)

const empty = rule.check({ stuck: [], limits, target: running(90), now })
check('nothing queued is not news, however long the turn', empty === null)

console.log(`oversight-stuck: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
