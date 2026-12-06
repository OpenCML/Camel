// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The rule that reads the build host's token pool: `token-pool-idle` relays the pool's own judgement
// (the `alarm:` line of `host-tokens.sh show`, internal/tools/token-pool/SPEC.cn.md section 10) and makes
// none of its own. A capacity held at its floor by outside load, with tickets waiting and the pool's
// size showing free tokens, is the pool's `status:` and not an alarm.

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

const idle = RULES.find((r) => r.id === 'token-pool-idle')
const pool = (extra) => ({
    m: {
        tokenPool: {
            alarm: 'none',
            status: 'capacity 30 of 30; 4 held; nobody waits',
            capacity: 30,
            size: 30,
            free: 26,
            held: 4,
            oldestWaitSeconds: 0,
            tickets: [],
            ...extra,
        },
    },
})
const ticket = (cls, effective, waited) => ({ cls, effective, waited })

check('the rule is there, and no rule about a serve is', Boolean(idle) && !RULES.some((r) => r.id === 'token-serve-down'))
check('a pool that says no alarm is quiet', idle.check(pool({})) === null)
check('an unreadable pool says nothing', idle.check({ m: { tokenPool: { unreadable: 'x' } } }) === null)
check('a pool that prints no judgement of its own says nothing', idle.check(pool({ alarm: null })) === null)
check(
    'the false alarm of 2026-12-06 is gone: 22 of 30 free by size, capacity 8 all held, a ticket waiting a minute',
    idle.check(
        pool({
            capacity: 8,
            free: 22,
            held: 8,
            oldestWaitSeconds: 60,
            tickets: [ticket('test', 'test', 60)],
            status: 'capacity 8 of 30 (1m load 50.10: about 43 core(s) of work outside the pool, so the capacity is at its floor of 8), and all of it is held (8); 1 ticket(s) wait',
        }),
    ) === null,
)
const alarm = 'ALARM ticket t-17 (class test, want 2, waited 45 s) could be issued 2 token(s) within capacity 30, and no waiting process has looked at the pool for 40 s: the waiter of pid 4242 is stopped or wedged'
const raised = idle.check(pool({ alarm, tickets: [ticket('test', 'test', 45)], oldestWaitSeconds: 45 }))
check('the pool\'s own alarm is relayed, keyed by its ticket', raised?.key === 't-17' && raised.text.includes(alarm), JSON.stringify(raised))
check('a state the pool cannot read is relayed too', idle.check(pool({ alarm: 'ALARM state s-000000000012.json does not read as JSON' }))?.key === 'alarm')
const long = 'ALARM pid 5150 (lane wt-seat, class test) has held 8 token(s) for 3h12m, past the 3h00m a holder of its class is expected to take; it is alive, and the pool does not end it'
const held = idle.check(pool({ alarm: long }))
check('a holder past its time is relayed, keyed by its pid, with its lane and how long', held?.key === 'held-5150' && held.text.includes('lane wt-seat') && held.text.includes('3h12m'), JSON.stringify(held))
check('with a stuck ticket and a long holder on one line, the key is the ticket', idle.check(pool({ alarm: `${alarm} | ${long}` }))?.key === 't-17')

console.log(`oversight-token-serve: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
