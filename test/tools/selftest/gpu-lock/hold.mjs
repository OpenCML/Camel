// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A fixture process that keeps a GPU case busy long enough for a second runner to meet the lock.
// The event file is supplied by `check.mjs`; the case's own stdout says nothing about the lock.

import fs from 'node:fs'

const events = process.env.CAMEL_SELFTEST_LOCK_EVENTS
const name = process.env.CAMEL_SELFTEST_LOCK_NAME || 'case'
const holdMs = Number(process.env.CAMEL_SELFTEST_LOCK_HOLD_MS || 800)
// The first case holds until the checker has seen the second runner waiting, so the overlap check
// never rests on a fixed sleep winning a race with the second runner's startup. The second case
// does not get this variable and sleeps for its hold time after it gets the lock.
const releaseFile = process.env.CAMEL_SELFTEST_LOCK_RELEASE_FILE

function say(kind) {
    if (events) fs.appendFileSync(events, `${kind} ${name} ${Date.now()} ${process.pid}\n`)
}

say('start')
if (releaseFile) {
    const until = Date.now() + 60000
    while (!fs.existsSync(releaseFile) && Date.now() < until) {
        await new Promise((resolve) => setTimeout(resolve, 25))
    }
} else {
    await new Promise((resolve) => setTimeout(resolve, holdMs))
}
say('end')
console.log(`held ${name}`)
