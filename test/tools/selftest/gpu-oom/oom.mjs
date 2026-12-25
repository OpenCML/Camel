// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A fixture GPU case for the runner's driver-out-of-memory retry. The state file is deliberately
// outside `${test_tmp}`: the runner gives a retry a fresh scratch directory, and this file has to
// remember that the first attempt happened. Each line records the case, the attempt number and the
// card ordinal the runner put in `CUDA_VISIBLE_DEVICES`.

import fs from 'node:fs'

const stateFile = process.env.CAMEL_SELFTEST_OOM_STATE
const name = process.env.CAMEL_SELFTEST_OOM_CASE || process.argv[2] || 'case'
const mode = process.env.CAMEL_SELFTEST_OOM_MODE || 'once'
const card = process.env.CUDA_VISIBLE_DEVICES || ''

let attempts = 0
if (stateFile) {
    try {
        attempts = fs
            .readFileSync(stateFile, 'utf8')
            .split(/\r?\n/)
            .filter((line) => line.startsWith(`${name} `)).length
    } catch {
        // The first attempt has no file yet.
    }
    fs.appendFileSync(stateFile, `${name} ${attempts + 1} ${card}\n`)
}
const attempt = attempts + 1

if (mode === 'always' || ((mode === 'once' || mode === 'once_then_plain') && attempt === 1)) {
    console.error('CUDA_ERROR_OUT_OF_MEMORY: card refused the context')
    process.exit(1)
}
if (mode === 'plain' || (mode === 'once_then_plain' && attempt > 1)) {
    console.error('plain case failure: output did not match')
    process.exit(1)
}
if (mode === 'host_oom') {
    console.error('FastVM compile ran out of memory')
    process.exit(1)
}
console.log(`passed on card ${card}`)
