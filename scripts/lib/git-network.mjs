// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A git command that talks to a remote, run again when the connection failed.
 *
 * A merge batch builds for minutes and then needs one fetch and one push. A handshake that fails in
 * that second says nothing about the batch, and stopping on it throws the build away. A failure of
 * the transport is therefore tried again after a pause; an answer from the remote (a refused push, a
 * hook's no, a ref it does not have) is an answer and is returned as it came. Two fetches of one
 * repository that write the same ref at once say nothing either, and are tried again the same way.
 */

import { spawnSync } from './child-process.mjs'

/** Seconds to wait before each further attempt; `CAMEL_GIT_RETRY_WAITS` replaces it ("0,0" in a test). */
export function retryWaits(env = process.env, waits = [10, 30, 60, 120]) {
    const text = env.CAMEL_GIT_RETRY_WAITS
    if (text === undefined) return waits
    return text.split(',').filter((one) => one.trim() !== '').map(Number).filter((one) => one >= 0)
}

/**
 * The waits of a batch's push: about half an hour in all. The batch is built and checked by then, so
 * waiting out a broken connection costs less than building it again.
 */
export const pushWaits = (env = process.env) => retryWaits(env, [10, 30, 60, 120, 300, 300, 300, 300, 300])

const TRANSPORT = [
    /schannel/i,
    /SSL\/TLS|SSL_|TLS (connect|handshake)|gnutls/i,
    /failed to receive handshake/i,
    /could not resolve host/i,
    /failed to connect to|couldn't connect to server|connection (was )?(reset|refused|timed out|closed)/i,
    /operation timed out|network is unreachable|no route to host/i,
    /the remote end hung up unexpectedly|early EOF|RPC failed/i,
    /requested URL returned error: 5\d\d/i,
]

/** Another git of this repository moved the ref, or held its lock, while this one was writing it. */
const OVERLAP = [/incorrect old value provided/i, /cannot lock ref/i, /unable to create '.*\.lock'/i]

/** Whether git's message says to try again: the connection failed or two fetches met, and the remote did not answer no. */
export function isTransportFailure(text) {
    // A refusal can be followed by a hung-up line; the refusal is the answer.
    if (/\[(remote )?rejected\]|pre-receive hook declined/i.test(text)) return false
    return [...TRANSPORT, ...OVERLAP].some((one) => one.test(text))
}

const pause = (seconds) => {
    if (seconds > 0) Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0, seconds * 1000)
}

/** `spawnSync('git', args, options)` of the last attempt; `say` gets one line for each further one. */
export function gitOverNetwork(args, options = {}, { waits = retryWaits(), say = () => {}, start = spawnSync } = {}) {
    for (let attempt = 0; ; attempt += 1) {
        const run = start('git', args, { encoding: 'utf8', ...options })
        const text = `${run.stderr || ''}${run.stdout || ''}`
        if (run.status === 0 || attempt >= waits.length || !isTransportFailure(text)) return run
        const line = text.split('\n').find((one) => isTransportFailure(one)) || text.split('\n')[0]
        say(`git did not get through (${line.trim()}); trying again in ${waits[attempt]} s, attempt ${attempt + 2} of ${waits.length + 1}`)
        pause(waits[attempt])
    }
}
