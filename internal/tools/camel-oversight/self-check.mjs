// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The plugin's own checks are run by hand when the plugin changes, not by the language's test
// plans. This one entry starts the nine checks in its list, each in its own process, so a check
// that exits cannot take the rest of the run with it, and reports which failed.

import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from '../../../scripts/lib/child-process.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '../../..')
const checks = [
    'test/tools/oversight-binding.test.mjs',
    'test/tools/oversight-items-enforce.test.mjs',
    'test/tools/oversight-items.test.mjs',
    'test/tools/oversight-new-reds.test.mjs',
    'test/tools/oversight-redeliver.test.mjs',
    'test/tools/oversight-test-time.test.mjs',
    'internal/tools/camel-oversight-refs.test.mjs',
    'internal/tools/camel-oversight-reload.test.mjs',
    'internal/tools/camel-oversight/stuck.test.mjs',
]

let failed = 0
for (const file of checks) {
    console.log(`\n== ${file} ==`)
    const result = spawnSync(process.execPath, [path.join(repo, file)], { cwd: repo, stdio: 'inherit' })
    if (result.status !== 0) {
        failed += 1
        const how = result.error
            ? result.error.message
            : result.status === null
              ? `signal ${result.signal}`
              : `exit ${result.status}`
        console.log(`FAILED ${file}: ${how}`)
    }
}

console.log(`\nself-check: ${checks.length} check(s), ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)