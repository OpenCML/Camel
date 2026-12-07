// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The refresh of the two references the watch reads (`refreshPushedRefs` in camel-oversight/index.js).
 *
 * Four properties, each on a real repository pair built in a scratch directory:
 *
 *   1. a push to the remote reaches its references in the watched checkout, and nothing else in it
 *      moves: no tag, no file in the working tree;
 *   2. a remote that cannot be reached leaves the references as they were and reports `stale` with a
 *      reason, and the next good fetch clears it;
 *   3. a fetch that is still running makes the next call skip instead of starting a second one;
 *   4. a fetch that outlives its limit is killed and reported as stale;
 *   5. the measurement skips its own fetch when the beat already made one, and makes it when not.
 *
 * Usage: node internal/tools/camel-oversight-refs.test.mjs
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from '../../scripts/lib/child-process.mjs'

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-refs-'))
process.env.USERPROFILE = path.join(sandbox, 'home')
process.env.HOME = process.env.USERPROFILE

const here = path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'))
const plugin = await import(new URL('./camel-oversight/index.js', import.meta.url).href)

let checks = 0
let failures = 0
const check = (name, condition, detail = '') => {
    checks += 1
    if (condition) process.stdout.write(`PASS ${name}\n`)
    else {
        failures += 1
        process.stdout.write(`FAIL ${name}${detail ? `: ${detail}` : ''}\n`)
    }
}

const git = (cwd, ...args) =>
    execFileSync('git', ['-C', cwd, '-c', 'user.name=t', '-c', 'user.email=t@example.com', ...args], {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
    }).trim()

const bare = path.join(sandbox, 'remote.git')
const seed = path.join(sandbox, 'seed')
const watched = path.join(sandbox, 'watched')
fs.mkdirSync(bare)
git(bare, 'init', '--bare', '-b', 'develop')
git(sandbox, 'clone', '-q', bare, seed)
git(seed, 'checkout', '-q', '-b', 'develop')
const commit = (message) => {
    fs.writeFileSync(path.join(seed, 'file.txt'), `${message}\n`)
    git(seed, 'add', '-A')
    git(seed, 'commit', '-q', '-m', message)
    return git(seed, 'rev-parse', 'HEAD')
}
const first = commit('first')
git(seed, 'push', '-q', 'origin', 'develop')
git(seed, 'push', '-q', 'origin', 'develop:integration')
git(seed, 'push', '-q', 'origin', 'develop:other')
git(sandbox, 'clone', '-q', bare, watched)
const tip = (ref) => git(watched, 'rev-parse', ref)
check('the watched checkout starts on the first commit', tip('origin/integration') === first && tip('origin/develop') === first)

const second = commit('second')
git(seed, 'tag', 'v1')
git(seed, 'push', '-q', 'origin', 'develop', 'develop:integration', 'develop:other', 'v1')
check('before the refresh the watched references are old', tip('origin/integration') === first)

const done = await plugin.refreshPushedRefs(watched)
check('a good fetch is not stale', done.stale === false && done.error === null, JSON.stringify(done))
check('origin/integration moved to the pushed tip', tip('origin/integration') === second)
check('origin/develop moved to the pushed tip', tip('origin/develop') === second)
check('every branch was fetched, as the measurement used to', tip('origin/other') === second)
check('no tag was fetched', git(watched, 'tag', '--list').trim() === '')
check('the working tree is untouched', fs.readFileSync(path.join(watched, 'file.txt'), 'utf8').trim() === 'first')
check('the working tree has no change to report', git(watched, 'status', '--porcelain') === '')

const third = commit('third')
git(seed, 'push', '-q', 'origin', 'develop', 'develop:integration')
const stack = [plugin.refreshPushedRefs(watched), plugin.refreshPushedRefs(watched)]
const [running, skipped] = await Promise.all(stack)
check('a call made while one is running is skipped', skipped.skipped === true && !running.skipped, JSON.stringify([running, skipped]))
check('the running one still refreshed the references', tip('origin/integration') === third)

const gone = path.join(sandbox, 'gone.git')
git(watched, 'remote', 'add', 'gone', gone)
const failed = await plugin.refreshPushedRefs(watched, 'gone')
check('an unreachable remote is reported as stale with a reason', failed.stale === true && typeof failed.error === 'string' && failed.error.length > 0, JSON.stringify(failed))
check('a failed fetch leaves the references as they were', tip('origin/integration') === third)
const healed = await plugin.refreshPushedRefs(watched)
check('the next good fetch clears the stale mark', healed.stale === false && healed.error === null, JSON.stringify(healed))

// A remote that does not answer: a hook-less ssh command that sleeps stands in for a hung network.
const hung = path.join(sandbox, 'hang.mjs')
fs.writeFileSync(hung, 'setTimeout(() => {}, 5000)\n')
git(watched, 'remote', 'add', 'hung', 'ext::' + JSON.stringify(process.execPath).replace(/^"|"$/g, '') + ' ' + hung)
const before = Date.now()
const timedOut = await (async () => {
    // protocol.ext.allow must be on for the stand-in transport.
    process.env.GIT_CONFIG_COUNT = '1'
    process.env.GIT_CONFIG_KEY_0 = 'protocol.ext.allow'
    process.env.GIT_CONFIG_VALUE_0 = 'always'
    return plugin.refreshPushedRefs(watched, 'hung', 2)
})()
check('a fetch past its limit is killed and reported', timedOut.stale === true && /timed out/.test(timedOut.error || ''), JSON.stringify(timedOut))
check('and the kill came at the limit, not at the end of the hang', Date.now() - before < 20000, `${Date.now() - before} ms`)

// The measurement does not fetch again when the beat already did, and still does when it did not.
const measureModule = await import(new URL('./camel-oversight/measure.js', import.meta.url).href)
const fourth = commit('fourth')
git(seed, 'push', '-q', 'origin', 'develop:other')
const told = await measureModule.measure({ repo: watched, refsRefreshed: { at: Date.now(), error: null } })
check('a marked beat takes its fetch outcome from the marker', told.fetched === 'ok', JSON.stringify(told.fetched))
check('a marked beat does not fetch again', tip('origin/other') !== fourth)
const failedBeat = await measureModule.measure({ repo: watched, refsRefreshed: { at: Date.now(), error: 'boom' } })
check('a marked failure is reported as unreadable, not retried', failedBeat.fetched && failedBeat.fetched.unreadable === 'boom' && tip('origin/other') !== fourth, JSON.stringify(failedBeat.fetched))
const unmarked = await measureModule.measure({ repo: watched })
check('an unmarked beat fetches as before', unmarked.fetched === 'ok' && tip('origin/other') === fourth, JSON.stringify(unmarked.fetched))

try {
    fs.rmSync(sandbox, { recursive: true, force: true })
} catch {
    /* the stand-in transport may still hold the directory for a moment */
}
process.stdout.write(`${checks - failures} of ${checks} checks passed\n`)
process.exit(failures ? 1 : 0)
