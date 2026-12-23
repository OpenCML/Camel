// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The watch speaks up when the fast lane stops or a branch does not get through, once per branch tip.
// Run: node internal/tools/camel-oversight/oversight-fast-lane.test.mjs
import assert from 'node:assert/strict'
import { RULES } from './rules.js'

const rule = RULES.find((one) => one.id === 'fast-lane')
const now = 1_000_000_000
const ask = (fastLane) => rule.check({ m: { fastLane }, now })
const row = (outcome) => ({ sha: 'abcdef0123456789', outcome, why: 'the self-test fails' })

assert.equal(ask(null), null, 'never run: nothing to say')
assert.equal(ask({ unreadable: 'x' }), null)
assert.equal(ask({ at: now - 9 * 60_000, branches: { 'fsh-dev': row('landed') } }), null)
assert.match(ask({ at: now, branches: { 'dm/x': row('needs-build') } }).text, /dm\/x@abcdef0123 改了构建要用的文件/, 'a branch the lane hands to a build is named')
assert.match(ask({ at: now - 10 * 60_000, seat: 'S', branches: {} }).text, /10 分钟没有跑过/)
assert.equal(ask({ at: now - 59 * 60_000, landing: 'fsh-dev@abcdef0123', branches: {} }), null, 'a long landing is not a stopped watcher')
assert.match(ask({ at: now - 60 * 60_000, landing: 'fsh-dev@abcdef0123', branches: {} }).text, /fsh-dev@abcdef0123 已 60 分钟没有结果/)
assert.match(ask({ at: now, error: 'dirty seat', branches: {} }).text, /dirty seat/)
const failed = ask({ at: now, branches: { 'fsh-dev': row('failed') } })
assert.match(failed.text, /fsh-dev@abcdef0123：the self-test fails/)
assert.deepEqual(failed.tells.map((one) => one.key), ['fsh-dev@abcdef0123456789'])
console.log('oversight-fast-lane: all checks passed')
