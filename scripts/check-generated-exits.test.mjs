// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-check of `scripts/check-generated.mjs`: a `CAMEL_GATES_EXITS` that is set but does not parse
 * stops the run with exit 2 and names the value, instead of reading as "no gate ran".
 */
import { spawnSync } from './lib/child-process.mjs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const TOOL = path.join(HERE, 'check-generated.mjs')

let failed = 0
function check(name, ok, detail = '') {
    if (!ok) failed++
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

function run(value) {
    return spawnSync(process.execPath, [TOOL], {
        encoding: 'utf8',
        timeout: 60000,
        env: { ...process.env, CAMEL_GATES_EXITS: value },
    })
}

const broken = run('{not json')
check('unparsable value exits 2', broken.status === 2, `status ${broken.status}`)
check('unparsable value is named', `${broken.stderr}`.includes('{not json'), broken.stderr)

const notArray = run('{"a":1}')
check('non-array value exits 2', notArray.status === 2, `status ${notArray.status}`)
check('non-array value is named', `${notArray.stderr}`.includes('not a JSON array'), notArray.stderr)

process.exit(failed === 0 ? 0 : 1)
