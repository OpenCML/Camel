// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A failed connection is tried again and a remote's refusal is not (`scripts/lib/git-network.mjs`).
 *
 * Usage: node test/tools/git-network.test.mjs
 */

import assert from 'node:assert/strict'
import { gitOverNetwork, isTransportFailure, networkEnv, pushWaits, retryWaits } from '../../scripts/lib/git-network.mjs'

const HANDSHAKE = "fatal: unable to access 'https://example.test/r.git/': schannel: failed to receive handshake, SSL/TLS connection failed"
const REFUSED = ' ! [rejected]  HEAD -> integration (fetch first)\nerror: failed to push some refs to \'https://example.test/r.git\''

assert.ok(isTransportFailure(HANDSHAKE))
assert.ok(isTransportFailure('ssh: connect to host example.test port 22: Connection timed out'))
assert.ok(isTransportFailure('error: fetching ref refs/remotes/origin/integration failed: incorrect old value provided'))
assert.ok(!isTransportFailure(' ! [remote rejected] HEAD -> integration (cannot lock ref)'))
assert.ok(!isTransportFailure(REFUSED))
assert.ok(!isTransportFailure(`${REFUSED}\nfatal: the remote end hung up unexpectedly`))
assert.ok(!isTransportFailure("fatal: couldn't find remote ref integration"))
assert.deepEqual(retryWaits({ CAMEL_GIT_RETRY_WAITS: '0,5' }), [0, 5])
assert.deepEqual(retryWaits({ CAMEL_GIT_RETRY_WAITS: '' }), [])
// A push waits about half an hour in all, and a test's own waits still replace that.
assert.ok(pushWaits({}).reduce((sum, one) => sum + one, 0) >= 25 * 60)
assert.deepEqual(pushWaits({ CAMEL_GIT_RETRY_WAITS: '0' }), [0])

/** Runs over the given answers in turn; gives the result, the number of attempts and the lines said. */
function over(answers, waits = [0, 0]) {
    let attempts = 0
    const said = []
    const start = () => answers[Math.min(attempts++, answers.length - 1)]
    const run = gitOverNetwork(['fetch'], {}, { waits, say: (line) => said.push(line), start })
    return { run, attempts, said }
}
const bad = { status: 128, stderr: HANDSHAKE, stdout: '' }
const good = { status: 0, stderr: '', stdout: 'ok' }

const recovered = over([bad, good])
assert.equal(recovered.run.status, 0)
assert.equal(recovered.attempts, 2)
assert.equal(recovered.said.length, 1)

const gone = over([bad])
assert.equal(gone.run.status, 128)
assert.equal(gone.attempts, 3)

const refused = over([{ status: 1, stderr: REFUSED, stdout: '' }, good])
assert.equal(refused.run.status, 1)
assert.equal(refused.attempts, 1)

// A connection that dies without closing is given up by ssh, whichever ssh the tree names.
assert.ok(isTransportFailure('Timeout, server example.test not responding.'))
const named = (command) => () => ({ stdout: command })
const sshOf = (env, command = '') => networkEnv(['-C', 'tree', 'push'], env, named(command)).GIT_SSH_COMMAND
assert.match(sshOf({}), /^ssh .*ServerAliveInterval=15 .*ServerAliveCountMax=8$/)
assert.match(sshOf({}, 'plink -batch\n'), /^plink -batch -o /)
assert.match(sshOf({ GIT_SSH_COMMAND: 'ssh -i key' }, 'plink'), /^ssh -i key -o /)
assert.equal(sshOf({ GIT_SSH: 'wrapper' }), undefined)

console.log('git-network: checks passed')
