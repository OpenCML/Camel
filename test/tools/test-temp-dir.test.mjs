// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A test that leaves files in the system temporary directory leaves none behind.
//
// The runner gives every test a temporary directory of its own (`TMPDIR`) and removes it with the
// test's scratch directory, whether the test passed or failed. A run that was killed removes nothing,
// so the next run removes the roots whose process is gone and leaves those of a live one.
//
// Windows keeps its own temporary directory (see `TEST_TEMP_RUN` in run-tests.mjs), so there is nothing
// to read there.
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const WORK = path.join(ROOT, 'test', 'results', `test-temp-dir-selftest-${process.pid}`)
const TEMP = path.join(WORK, 'temp')
let checks = 0
let failed = 0

function check(name, ok, detail) {
    checks++
    if (!ok) failed++
    console.log(ok ? `ok    ${name}` : `FAIL  ${name}${detail ? `: ${detail}` : ''}`)
}

if (process.platform !== 'win32') {
    const gone = spawnSync(process.execPath, ['-e', ''], { encoding: 'utf8' }).pid
    const deadRoot = path.join(TEMP, `camel-test-${gone}`)
    const liveRoot = path.join(TEMP, `camel-test-${process.pid}`)
    fs.mkdirSync(path.join(deadRoot, '1'), { recursive: true })
    fs.mkdirSync(path.join(liveRoot, '1'), { recursive: true })

    const leaves = path.join(WORK, 'leaves.mjs')
    const record = path.join(WORK, 'record.txt')
    fs.writeFileSync(
        leaves,
        [
            "import fs from 'node:fs'",
            "import os from 'node:os'",
            "import path from 'node:path'",
            "const made = fs.mkdtempSync(path.join(os.tmpdir(), 'left-behind-'))",
            'fs.appendFileSync(process.argv[2], `${made}\\n`)',
            'process.exit(Number(process.argv[3]))',
            '',
        ].join('\n'),
    )
    const planPath = path.join(WORK, 'inner.plan.toml')
    const row = (name, exit) => [
        '[[tests]]',
        `name = "${name}"`,
        'kind = "behavior"',
        'tool = "node"',
        `args = ${JSON.stringify([leaves, record, String(exit)])}`,
        'expect_exit = 0',
        'timeout_ms = 30000',
        '',
    ]
    fs.writeFileSync(planPath, ['id = "self.test_temp_dir"', '', ...row('leaves_and_passes', 0), ...row('leaves_and_fails', 1)].join('\n'))

    const result = spawnSync(process.execPath, [path.join('test', 'tools', 'run-tests.mjs'), planPath, '--jobs', '1'], {
        cwd: ROOT,
        encoding: 'utf8',
        timeout: 180000,
        env: { ...process.env, TMPDIR: TEMP },
    })
    const out = `${result.stdout || ''}${result.stderr || ''}`.slice(-900)
    const made = fs.existsSync(record) ? fs.readFileSync(record, 'utf8').trim().split('\n') : []
    check('both tests made a directory under the root of their run', made.length === 2 && made.every((dir) => /camel-test-\d+/.test(dir)), `${made} ${out}`)
    check('what the passing and the failing test left is gone', made.every((dir) => !fs.existsSync(dir)), String(made))
    check('the root of a run whose process is gone is removed', !fs.existsSync(deadRoot))
    check('the root of a live run stays, and it is the only thing left', fs.readdirSync(TEMP).join() === path.basename(liveRoot), fs.readdirSync(TEMP).join())
    fs.rmSync(WORK, { recursive: true, force: true })
}

console.log(`test-temp-dir: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
