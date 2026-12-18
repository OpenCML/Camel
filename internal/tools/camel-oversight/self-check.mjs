// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The plugin's own checks are run by hand when the plugin changes, not by the language's test plans.
// This one entry starts every `*.test.mjs` beside it, in its own process, and reports which failed:
// a check that exits cannot take the rest of the run with it.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from '../../../scripts/lib/child-process.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '../../..')
const checks = fs.readdirSync(here).filter((name) => name.endsWith('.test.mjs')).sort()

let failed = 0
for (const name of checks) {
    console.log(`\n== ${name} ==`)
    const result = spawnSync(process.execPath, [path.join(here, name)], { cwd: repo, stdio: 'inherit' })
    if (result.status !== 0) {
        failed += 1
        const how = result.error ? result.error.message : result.status === null ? `signal ${result.signal}` : `exit ${result.status}`
        console.log(`FAILED ${name}: ${how}`)
    }
}

console.log(`\nself-check: ${checks.length} file(s), ${failed} failed`)
process.exit(failed === 0 && checks.length > 0 ? 0 : 1)