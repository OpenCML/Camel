// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A case that declares `cores = 4` starts with a four-core affinity mask: the launch line is
// `taskset -c <four cores> <command> <args>`, and the cores are held until the process has ended.
import assert from 'node:assert/strict'
import fs from 'node:fs'
import test from 'node:test'
import { fileURLToPath } from 'node:url'

import { CorePool, formatCpuList, parseCpuList, pinnedLaunch, readAllowedCores } from './core-mask.mjs'

test('a CPU list reads as the cores it names and writes back as the same list', () => {
    assert.deepEqual(parseCpuList('0-3,6'), [0, 1, 2, 3, 6])
    assert.deepEqual(parseCpuList('5'), [5])
    assert.equal(parseCpuList('a-b'), null)
    assert.equal(formatCpuList([0, 1, 2, 3, 6]), '0,1,2,3,6')
})

test('the pinned launch of cores=4 carries a four-core mask and the original command', () => {
    const pool = new CorePool([0, 1, 2, 3, 4, 5, 6, 7])
    return pool.acquire(4).then((cores) => {
        assert.equal(cores.length, 4)
        const launch = pinnedLaunch('/opt/camel/bin/camel', ['-t', '4', 'case.cml'], cores)
        assert.equal(launch.command, 'taskset')
        assert.deepEqual(launch.args.slice(0, 2), ['-c', '0,1,2,3'])
        assert.deepEqual(launch.args.slice(2), ['/opt/camel/bin/camel', '-t', '4', 'case.cml'])
        assert.equal(parseCpuList(launch.args[1]).length, 4)
    })
})

test('a case waits for cores another case holds and never gets fewer than the pool has', async () => {
    const pool = new CorePool([0, 1, 2, 3])
    const first = await pool.acquire(3)
    let second = null
    const waiting = pool.acquire(2).then((cores) => { second = cores })
    await new Promise((resolve) => setImmediate(resolve))
    assert.equal(second, null)
    pool.release(first)
    await waiting
    assert.equal(second.length, 2)
    pool.release(second)
    const wide = await pool.acquire(8)
    assert.equal(wide.length, 4)
})

test('the allowed cores are read from the process status text', () => {
    const file = fileURLToPath(new URL('./core-mask.test.status', import.meta.url))
    fs.writeFileSync(file, 'Name:\tx\nCpus_allowed:\tff\nCpus_allowed_list:\t0-7\n')
    try {
        assert.equal(readAllowedCores(file).length, 8)
    } finally {
        fs.rmSync(file)
    }
    assert.equal(readAllowedCores('/nonexistent/status'), null)
})

test('the runner pins a case that declares cores and records the declaration and the mask', () => {
    const source = fs.readFileSync(fileURLToPath(new URL('./run-tests.mjs', import.meta.url)), 'utf8')
    assert.match(source, /pinnedLaunch\(launch\.command, launch\.args, pinnedCores\)/)
    assert.match(source, /cores_declared: result\.coresDeclared/)
    // The recorded mask has exactly one source -- the case's own line -- so the runner cannot
    // read it back to itself and call that a reading.
    assert.match(source, /function caseMaskCores/)
    assert.match(source, /maskCores: caseMaskCores\(/)
    assert.match(source, /mask_cores: result\.maskCores/)
    // The request beside the reading: the JSON record carries the width the runner pinned, so a
    // record without a reported mask still says what was asked for -- and the log keeps one `mask=`.
    assert.match(source, /pinned_cores: result\.pinnedCores/)
    assert.match(source, /cores=\$\{declared\} mask=/)
})

test('a case whose mask is narrower than its declaration is not passed; one without a declaration is unaffected', async () => {
    const { narrowMaskReason, pinnableCores } = await import('./core-mask.mjs')
    assert.equal(narrowMaskReason(8, 1), 'mask has 1 core(s), fewer than the 8 declared')
    assert.equal(narrowMaskReason(8, 8), null)
    assert.equal(narrowMaskReason(null, 1), null)
    assert.equal(narrowMaskReason(4, null), null)
    const source = fs.readFileSync(fileURLToPath(new URL('./run-tests.mjs', import.meta.url)), 'utf8')
    assert.match(source, /narrowMaskReason\(result\.coresDeclared, result\.maskCores\)/)
    assert.match(source, /if \(!notComparable && narrowMask\) notComparable =/)
    // A run at -Jobs 1 (mask of one core) is widened to the cores the host lets it be pinned to.
    assert.deepEqual(pinnableCores([0], [0, 1, 2, 3], (cores) => cores), [0, 1, 2, 3])
    assert.deepEqual(pinnableCores([0], [0, 1, 2, 3], () => null), [0])
})
