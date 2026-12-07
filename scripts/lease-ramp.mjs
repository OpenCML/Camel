#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The counter-example for the run's lease: a pool that is full, let go of one holder at a time. How long
// does a lease that starts with one or two tokens take to reach its target (eight)?
//
//   node scripts/lease-ramp.mjs [POOL_DIR]
//
// Four processes hold five tokens each (20 of 24), so the lease starts with its first token and the three
// that are free. Every four seconds one holder is killed; the lease reads the pool once a second and
// grows when tokens are free and nobody is queued. The script prints the time of every change of what
// the lease holds, the time each holder went, and when the target was first held. It uses a pool
// directory of its own (a temporary one unless given) and the real helper; nothing is measured against a
// clock but the lease's, so run it on a quiet host.
import { spawn, execFileSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { Helper, Lease, Slots } from '../test/tools/lease.mjs'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const script = path.join(root, 'internal', 'tools', 'host-tokens.sh')
const dir = process.argv[2] ?? fs.mkdtempSync(path.join(os.tmpdir(), 'lease-ramp-'))
const env = { ...process.env, CAMEL_TOKEN_DIR: dir, CAMEL_TOKENS: '24', CAMEL_TOKEN_QUIET: '1' }
delete env.CAMEL_TOKENS_COVERED
const holders = []
for (let i = 0; i < 4; i++) {
    holders.push(spawn('bash', [script, 'run', '5', '--', 'sleep', '300'], { env, stdio: 'ignore' }))
}
await new Promise((resolve) => setTimeout(resolve, 2500))
const slots = new Slots(0)
const lease = new Lease({ helper: new Helper(script, env), slots, jobs: 8, demand: () => 1000 })
const t0 = performance.now()
const seconds = () => ((performance.now() - t0) / 1000).toFixed(1)
const log = []
let last = -1
let reached = null
const watch = setInterval(() => {
    if (lease.held !== last) {
        last = lease.held
        log.push(`${seconds()} s  holds ${last}`)
    }
    if (reached === null && lease.held >= 8) reached = seconds()
}, 50)
await lease.start()
const letGo = (holder) => {
    try {
        execFileSync('pkill', ['-P', String(holder.pid)])
    } catch {}
    holder.kill('SIGKILL')
}
for (let i = 0; i < 4; i++) {
    await new Promise((resolve) => setTimeout(resolve, 4000))
    letGo(holders[i])
    log.push(`${seconds()} s  holder ${i + 1} gone`)
}
await new Promise((resolve) => setTimeout(resolve, 3000))
clearInterval(watch)
console.log(log.join('\n'))
console.log(`target 8 first held at ${reached === null ? 'never' : `${reached} s`}`)
lease.close()
for (const holder of holders) letGo(holder)
process.exit(0)
