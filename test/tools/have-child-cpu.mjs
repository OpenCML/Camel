#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Precondition of the tests whose verdict is a figure of a child's CPU time
// (`skip_unless = ["node", "test/tools/have-child-cpu.mjs"]`).
//
// The question is not asked here: it is asked of the program that makes the reading,
// `camel-child-cpu --self-check` (test/tools/child-cpu/main.cpp), and this file repeats its one JSON
// line. The runner asks the same program the same question once per run
// (test/tools/run-tests.mjs#probeChildCpu), so a host that passes here cannot fail an entry for a
// reading the wrapper then refuses: one program, one answer, two readers.
//
// A host that cannot read a child tree's CPU time has no CPU figure for any test, and the runner
// says so once and skips the judgement. An entry whose subject *is* that judgement therefore has
// nothing to judge there: an assertion about a margin, or a self-test that asserts the margin's own
// fixtures go red, would read as a failure of the entry while the fact is the host's. It declares
// the precondition and is skipped there.
//
// Exit 0 where a child's CPU time can be read, 1 with the program's own reason elsewhere.

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const reader = path.join(
    process.env.CAMEL_HOME || path.join(path.dirname(HERE), 'out', 'latest'),
    'bin',
    process.platform === 'win32' ? 'camel-child-cpu.exe' : 'camel-child-cpu'
)

const answer = spawnSync(reader, ['--self-check'], { encoding: 'utf8', timeout: 60_000 })
const line = String(answer.stdout || '')
    .split('\n')
    .map((entry) => entry.trim())
    .filter(Boolean)
    .pop()
if (answer.error || !line) {
    console.log(
        `${reader} --self-check ${answer.error ? `could not run (${answer.error.message})` : 'printed nothing'}: ` +
            `this host cannot report a child's CPU time, so a margin judged on it is skipped`
    )
    process.exit(1)
}
let report
try {
    report = JSON.parse(line)
} catch (error) {
    console.log(`${line} is not JSON (${error.message}): the reading cannot be trusted, so it is skipped`)
    process.exit(1)
}
if (report.readable !== true) {
    console.log(
        `${report.reason || line}: this host cannot report a child's CPU time, so a margin judged on ` +
            `it is skipped (the wall clock measures the neighbours)`
    )
    process.exit(1)
}
console.log(
    `${line}: a child's CPU time can be judged on this host (${report.accounting || 'unknown'} accounting)`
)
process.exit(0)