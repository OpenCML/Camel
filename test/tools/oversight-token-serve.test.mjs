// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The two rules that read the build host's token pool: `token-serve-down` (the pool line says
// `serve=none`, so no process hands tokens out) and `token-pool-idle` (free tokens while tickets
// wait, with a serve running). The first names the cause the second would otherwise guess at.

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

const down = RULES.find((r) => r.id === 'token-serve-down')
const idle = RULES.find((r) => r.id === 'token-pool-idle')
const pool = (extra) => ({ m: { tokenPool: { serve: 'a5828dc2c502', open: 3, free: 4, oldestWaitSeconds: 90, ...extra } } })

check('both rules are there', Boolean(down) && Boolean(idle))
check('no serve running is reported', down.check(pool({ serve: 'none' }))?.key === 'none')
check('a running serve is not', down.check(pool({})) === null)
check('a pool read without a pool line says nothing about the serve', down.check(pool({ serve: null })) === null)
check('an unreadable pool says nothing', down.check({ m: { tokenPool: { unreadable: 'x' } } }) === null)
check('waiting with no serve is left to the serve rule', idle.check(pool({ serve: 'none' })) === null)
check('waiting with a serve running is still reported', idle.check(pool({}))?.key === 'idle')
check('a pool with nothing waiting is quiet', idle.check(pool({ oldestWaitSeconds: 0 })) === null)
const ticket = (cls, effective, waited) => ({ cls, effective, waited })
check(
    'build tickets held back while a funnel run holds tokens are the pool\'s own rule',
    idle.check(pool({ tickets: [ticket('build', 'build', 35)], funnelHeld: 1, funnelShare: 15 })) === null,
)
check(
    'a funnel ticket ordered as build at the share is the pool\'s own rule',
    idle.check(pool({ tickets: [ticket('funnel', 'build', 60)], funnelHeld: 15, funnelShare: 15 })) === null,
)
check(
    'a funnel ticket still ordered as funnel that waits is reported',
    idle.check(pool({ tickets: [ticket('funnel', 'funnel', 45)], funnelHeld: 2, funnelShare: 15 }))?.key === 'idle',
)
check(
    'a ticket that waits with no funnel run about is reported',
    idle.check(pool({ tickets: [ticket('test', 'test', 90)], funnelHeld: 0, funnelShare: 15 }))?.key === 'idle',
)

console.log(`oversight-token-serve: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
