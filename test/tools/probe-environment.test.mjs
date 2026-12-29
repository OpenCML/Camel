// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Three small promises of the runner: two about a `skip_unless` probe, one about the run's order.
//
//   * The probe is told which build the run measures (`CAMEL_HOME`), including when `--camel` names an
//     install outside the tree: a probe that answers for the tree's own `out/latest` is a probe about
//     another build.
//   * A case whose probe has come back takes a place at the front of the slot queue, like a case that
//     waits for another's result, so it does not wait behind the thousands of cases that were queued
//     when the run started.
//   * A case that runs alone comes after the cases that share the machine, and so does a case that
//     reads its result.
import path from 'node:path'
import { aloneLast, preconditionEnv, slotPriority } from './run-tests.mjs'

let checks = 0
let failed = 0
function check(name, ok, detail) {
    checks++
    if (ok) {
        console.log(`ok    ${name}`)
    } else {
        failed++
        console.log(`FAIL  ${name}${detail ? `: ${detail}` : ''}`)
    }
}

const install = path.resolve('some', 'other', 'install')
const named = preconditionEnv({ camel: path.join(install, 'bin', 'camel') }, 'scratch-dir', { PATH: 'x', CAMEL_HOME: 'stale' })
check('a probe is given the install named by --camel as CAMEL_HOME', named.CAMEL_HOME === install, named.CAMEL_HOME)
check('the probe keeps the scratch directory and the runner\'s environment', named.CAMEL_TEST_TMPDIR === 'scratch-dir' && named.PATH === 'x')
const plain = preconditionEnv({ build: 'release' }, 'scratch-dir', {})
check('with no --camel it is the install of the default build', typeof plain.CAMEL_HOME === 'string' && plain.CAMEL_HOME.length > 0 && plain.CAMEL_HOME !== 'stale', plain.CAMEL_HOME)

const probed = { test: { skip_unless: ['node', 'probe.mjs'] }, dependencies: [] }
const plainEntry = { test: {}, dependencies: [] }
const waiting = { test: {}, dependencies: ['reference'] }
check('a case with a probe takes the front of the queue', slotPriority(probed) === true)
check('a case that waits for another does too', slotPriority(waiting) === true)
check(
    'a case that holds the GPU case lock does not wait behind the run',
    slotPriority({ test: { cuda_free_device: true }, dependencies: [] }) === true
)
check('a case with neither queues in order', slotPriority(plainEntry) === false)
check('an empty probe list is no probe', slotPriority({ test: { skip_unless: [] }, dependencies: [] }) === false)

const entryOf = (name, test = {}, plan = {}) => ({ name, plan, test, dependencies: [] })
const alone = entryOf('alone', { parallel: false })
const reader = entryOf('reader')
reader.dependencies.push(alone)
const readerOfReader = entryOf('reader of reader')
readerOfReader.dependencies.push(reader)
const order = aloneLast([
    readerOfReader,
    alone,
    entryOf('first'),
    entryOf('opted in', { parallel: true }, { parallel: false }),
    reader,
    entryOf('second'),
]).map((entry) => entry.name)
check(
    'the cases that run alone, and the readers of their results, come after the others',
    order.join(', ') === 'first, opted in, second, reader of reader, alone, reader',
    order.join(', ')
)

console.log(`probe-environment: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
