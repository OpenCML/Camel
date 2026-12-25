// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A fixture process that keeps a GPU case busy long enough for a second runner to meet the lock.
// The event file is supplied by `check.mjs`; the case's own stdout says nothing about the lock.

import fs from 'node:fs'

const events = process.env.CAMEL_SELFTEST_LOCK_EVENTS
const name = process.env.CAMEL_SELFTEST_LOCK_NAME || 'case'
const holdMs = Number(process.env.CAMEL_SELFTEST_LOCK_HOLD_MS || 800)

function say(kind) {
    if (events) fs.appendFileSync(events, `${kind} ${name} ${Date.now()} ${process.pid}\n`)
}

say('start')
await new Promise((resolve) => setTimeout(resolve, holdMs))
say('end')
console.log(`held ${name}`)
