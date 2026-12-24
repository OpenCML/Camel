// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The cleanup beat beside the watch: one short call into `camel-auto-cleanup.mjs --tick`, which
 * reads the policy, the last run and the free space and starts at most one background pass. The
 * scheduler is the oversight beat that already runs every five minutes; this module adds no timer
 * and keeps no second copy of the thresholds.
 */
import fs from 'node:fs'
import path from 'node:path'
import { execFile } from 'node:child_process'

const within = (seconds, what, promise) => {
    let timer
    const limit = new Promise((_, reject) => {
        timer = setTimeout(() => reject(new Error(`${what} gave no answer in ${seconds} s`)), seconds * 1000)
    })
    return Promise.race([promise, limit]).finally(() => clearTimeout(timer))
}

export async function tick({ repo, host, script, policy, state, log, localRoot, noHost = false, seconds = 45 }) {
    const file = script ?? (repo ? path.join(repo, 'internal', 'tools', 'camel-auto-cleanup.mjs') : '')
    if (!file || !fs.existsSync(file)) return null
    const argv = [file, '--tick']
    const policyFile = policy ?? path.join(path.dirname(file), 'camel-cleanup-policy.json')
    if (fs.existsSync(policyFile)) argv.push('--policy', policyFile)
    if (state) argv.push('--state', state)
    if (log) argv.push('--log', log)
    if (localRoot) argv.push('--local-root', localRoot)
    if (repo) argv.push('--repo', repo)
    if (noHost || !host) argv.push('--no-host')
    else argv.push('--host', host)
    const stdout = await within(
        seconds,
        'the cleanup tick',
        new Promise((resolve, reject) => {
            execFile(process.execPath, argv, { encoding: 'utf8', timeout: (seconds - 2) * 1000, maxBuffer: 1 << 20 }, (error, out) =>
                error ? reject(error) : resolve(out),
            )
        }),
    )
    const line = String(stdout ?? '').trim().split('\n').pop()
    const result = JSON.parse(line)
    return result.alert ? result.alert : null
}
