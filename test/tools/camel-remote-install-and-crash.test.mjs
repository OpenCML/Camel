// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two readings of `internal/tools/camel-remote.ps1` that no run on a build host announces.
 *
 * 1. Which install `-NoBuild` reads. The build host keeps several build seats
 *    (`.slots/build-0`, `.slots/build-1`, ...), and the install a run wants is the one whose stamp
 *    matches this checkout. The search section of the generated run script is taken out of the
 *    here-string, its PowerShell escaping undone, and run with bash against a small tree whose
 *    `scripts/build-info.js` is a stand-in that compares a stamp with a fingerprint file. It must
 *    take the matching seat wherever it stands in directory order, read an install kept for another
 *    tree or a promotion before a slot's own out/<tag>, refuse only when none matches
 *    (naming every candidate and why it did not), and let `-AllowStale` vouch for this tree's own
 *    out/<tag> only.
 * 2. The stack of a crashed case. The runner's classification of a crash and the helper's one-line
 *    answers (no gdb, unreadable core pattern) are read without a host.
 *
 * Usage: node test/tools/camel-remote-install-and-crash.test.mjs
 */

import assert from 'node:assert/strict'
import fs from 'node:fs'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { gitBash } from '../../scripts/lib/git-bash.mjs'
import { tempDir } from '../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../scripts/lib/temp-dir-probe.mjs'
import { crashBacktraceFromStderr, crashSignalOf, withCoresEnabled } from './crash-backtrace.mjs'

const here = path.dirname(url.fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const source = fs.readFileSync(path.join(root, 'internal', 'tools', 'camel-remote.ps1'), 'utf8').replace(/\r\n/g, '\n')

const posix = (p) => p.replace(/\\/g, '/')

/** The install search of the run script: its escaping undone, the PowerShell values filled in. */
function searchSection({ allowStale, tag = 'debug' }) {
    const open = source.indexOf('# >>> install_search')
    const close = source.indexOf('# <<< install_search')
    assert.ok(open !== -1 && close > open, 'the install search markers are not in camel-remote.ps1')
    return source
        .slice(source.indexOf('\n', open) + 1, close)
        // A backtick in the here-string escapes the character after it, whichever it is.
        .replace(/`([\s\S])/g, '$1')
        .replaceAll('$verifyTag', tag)
        .replaceAll('$guardConfig', '')
        .replaceAll('$guardArgs', allowStale ? '--allow-stale' : '')
        .replaceAll('$AllowStale', allowStale ? 'True' : 'False')
}

const STAND_IN = `
const fs = require('fs'), path = require('path')
const arg = (name) => { const i = process.argv.indexOf(name); return i < 0 ? null : process.argv[i + 1] }
const install = arg('--install'), rootDir = arg('--root')
const stamp = JSON.parse(fs.readFileSync(path.join(install, 'build-info.json'), 'utf8')).fp
const want = fs.readFileSync(path.join(rootDir, 'fingerprint'), 'utf8').trim()
if (stamp === want || process.argv.includes('--allow-stale')) process.exit(0)
console.log('[camel-remote] changed since the build: src/a.cpp (' + stamp + ' -> ' + want + ')')
process.exit(4)
`

function makeWorld({ own, seats, tag = 'debug' }) {
    const dir = tempDir('camel-install-')
    const tree = path.join(dir, 'tree')
    const home = path.join(dir, 'home')
    fs.mkdirSync(path.join(tree, 'scripts'), { recursive: true })
    fs.writeFileSync(path.join(tree, 'scripts', 'build-info.js'), STAND_IN)
    fs.writeFileSync(path.join(tree, 'fingerprint'), 'NOW\n')
    const stamped = (where, fp) => {
        fs.mkdirSync(where, { recursive: true })
        if (fp !== null) fs.writeFileSync(path.join(where, 'build-info.json'), JSON.stringify({ fp }))
    }
    if (own !== undefined) stamped(path.join(tree, 'out', tag), own)
    seats.forEach((fp, index) => {
        if (fp !== undefined) stamped(path.join(home, 'camel-work', '.slots', `build-${index}`, 'out', tag), fp)
    })
    fs.mkdirSync(path.join(home, 'camel-work'), { recursive: true })
    return { dir, tree, home }
}

function runSearch(world, options) {
    const script = [
        'set -u',
        'wait_notice_begin() { :; }',
        'wait_notice_end() { :; }',
        'R=' + JSON.stringify(posix(world.tree)),
        'HOME=' + JSON.stringify(posix(world.home)),
        'cd "$R"',
        ...(options.keptTool ? ['install_lock_tool=' + JSON.stringify(posix(options.keptTool)), 'retain_key=me'] : []),
        searchSection(options),
        'echo "FOUND=$install_found"',
        'echo "VERIFY=$verify_dir"',
        'printf "SEARCHED<<\\n%s>>\\n" "$install_searched"',
    ].join('\n')
    const done = spawnSync(gitBash(), ['-s'], { input: script, encoding: 'utf8', timeout: 60000 })
    assert.equal(done.status, 0, `the search section failed:\n${done.stderr}`)
    const out = done.stdout
    return {
        found: /^FOUND=(.*)$/m.exec(out)[1],
        searched: /SEARCHED<<\n([\s\S]*)>>/.exec(out)[1],
    }
}

// 1a. build-0 is old, build-1 is built from this tree: the second seat is the install.
{
    const world = makeWorld({ own: undefined, seats: ['OLD', 'NOW'] })
    const got = runSearch(world, { allowStale: false })
    assert.equal(posix(got.found), posix(path.join(world.home, 'camel-work', '.slots', 'build-1', 'out', 'debug')))
    assert.match(got.searched, /build-0\/out\/debug: built from other sources -- changed since the build/)
}

// 1b. the tree's own out/debug is old too: still the matching seat, and the older ones are listed.
{
    const world = makeWorld({ own: 'OLD', seats: ['OLD', 'NOW'] })
    const got = runSearch(world, { allowStale: false })
    assert.match(posix(got.found), /\.slots\/build-1\/out\/debug$/)
    assert.match(got.searched, /^out\/debug: built from other sources/m)
}

// 1c. none matches: nothing is found, and every candidate is named with its reason.
{
    const world = makeWorld({ own: 'OLD', seats: ['OLD', null, undefined] })
    const got = runSearch(world, { allowStale: false })
    assert.equal(got.found, '')
    assert.match(got.searched, /^out\/debug: built from other sources -- changed since the build/m)
    assert.match(got.searched, /build-0\/out\/debug: built from other sources -- changed since the build/)
    assert.match(got.searched, /build-1\/out\/debug: no build-info\.json/)
}

// 1d. -AllowStale does not turn an old seat into the install: the matching seat still wins ...
{
    const world = makeWorld({ own: undefined, seats: ['OLD', 'NOW'] })
    const got = runSearch(world, { allowStale: true })
    assert.match(posix(got.found), /\.slots\/build-1\/out\/debug$/)
}

// 1e. ... and with nothing matching it vouches for this tree's own out/debug and for nothing else.
{
    const own = makeWorld({ own: 'OLD', seats: ['OLD'] })
    assert.equal(runSearch(own, { allowStale: true }).found, 'out/debug')
    const outside = makeWorld({ own: undefined, seats: ['OLD'] })
    assert.equal(runSearch(outside, { allowStale: true }).found, '')
}

// 1f. a promotion's kept install of these sources is read, by a run for the plain build only; the
//     copies beside it that are not installs are not candidates.
{
    const world = makeWorld({ own: 'OLD', seats: ['OLD'] })
    const kept = path.join(world.home, 'camel-work', '.slots', 'retained')
    for (const [name, fp] of [['promotion/aaaa', 'OLD'], ['promotion/bbbb', 'NOW'], ['promotion/bbbb.new.12', 'NOW'], ['other/latest', 'OLD'], ['other/latest.buildtree', 'NOW']]) {
        fs.mkdirSync(path.join(kept, name), { recursive: true })
        fs.writeFileSync(path.join(kept, name, 'build-info.json'), JSON.stringify({ fp }))
    }
    const keptTool = path.join(world.dir, 'kept.sh')
    fs.writeFileSync(keptTool, `[ "$1" = retained-path ] && echo "${posix(kept)}/$2/$3"\nexit 0\n`)
    const plain = runSearch(world, { allowStale: false, tag: 'latest', keptTool })
    assert.match(posix(plain.found), /\/retained\/promotion\/bbbb$/)
    assert.match(plain.searched, /retained\/other\/latest: built from other sources/)
    assert.equal(runSearch(world, { allowStale: false, keptTool }).found, '')
}

// 1h. a slot's own out/<tag> is the last place looked: an install kept for another tree (here a
//     promotion's) is preferred to it even when both are of these sources, because the slot's is
//     what the next build there replaces.
{
    const world = makeWorld({ own: 'OLD', seats: ['OLD', 'NOW'], tag: 'latest' })
    const kept = path.join(world.home, 'camel-work', '.slots', 'retained')
    fs.mkdirSync(path.join(kept, 'other', 'latest'), { recursive: true })
    fs.writeFileSync(path.join(kept, 'other', 'latest', 'build-info.json'), JSON.stringify({ fp: 'NOW' }))
    const keptTool = path.join(world.dir, 'kept.sh')
    fs.writeFileSync(keptTool, `[ "$1" = retained-path ] && echo "${posix(kept)}/$2/$3"\nexit 0\n`)
    const got = runSearch(world, { allowStale: false, tag: 'latest', keptTool })
    assert.equal(posix(got.found), posix(path.join(kept, 'other', 'latest')))
    assert.doesNotMatch(got.searched, /build-1\/out\/latest/)
}

// 1g. `build-info.js find` names the install of the same sources in the same configuration, else none.
{
    const tree = tempDir('camel-find-')
    const tool = (...args) => spawnSync(process.execPath, [path.join(root, 'scripts', 'build-info.js'), ...args, '--root', tree], { encoding: 'utf8' })
    fs.mkdirSync(path.join(tree, 'src'))
    fs.writeFileSync(path.join(tree, 'src', 'a.cpp'), 'int a;\n')
    for (const [tag, config] of [['one', 'Release'], ['two', 'RelWithDebInfo']]) assert.equal(tool('stamp', '--tag', tag, '--config', config).status, 0)
    const installs = ['none', 'two', 'one'].map((tag) => path.join(tree, 'out', tag))
    assert.equal(tool('find', '--config', 'Release', ...installs).stdout.trim(), installs[2])
    assert.equal(tool('find', '--config', 'RelWithDebInfo', ...installs).stdout.trim(), installs[1])
    assert.equal(tool('find', '--config', 'Debug', ...installs).status, 4)
    fs.writeFileSync(path.join(tree, 'src', 'a.cpp'), 'int b;\n')
    const moved = tool('find', '--config', 'Release', ...installs)
    assert.equal(moved.status, 4)
    assert.equal(moved.stdout, '')
}

// 2. what the runner takes for a crash, and how it starts a case that may crash
assert.equal(crashSignalOf(null, 'SIGSEGV'), 'SIGSEGV')
assert.equal(crashSignalOf(139, null), 'SIGSEGV')
assert.equal(crashSignalOf(134, null), 'SIGABRT')
assert.equal(crashSignalOf(null, 'SIGKILL'), null)
assert.equal(crashSignalOf(137, null), null)
assert.equal(crashSignalOf(1, null), null)
const launch = withCoresEnabled('/x/camel', ['a', 'b c'])
assert.equal(launch.command, 'bash')
assert.deepEqual(launch.args.slice(3), ['/x/camel', 'a', 'b c'])
assert.match(launch.args[1], /ulimit -S -c unlimited/)

// 2b. the case's own handler block is read from stderr verbatim; anything else is no block
{
    const stack = '[crash backtrace] signal=SIGSEGV\n./camel(+0x1)[0x1]\n/lib/libc.so.6(+0x2)[0x2]\n'
    assert.equal(crashBacktraceFromStderr(''), '')
    assert.equal(crashBacktraceFromStderr('a diagnostic before the crash\n'), '')
    assert.equal(crashBacktraceFromStderr(`RuntimeDiag::DivisionByZero\n${stack}`), stack)
    assert.equal(crashBacktraceFromStderr(`no newline before the handler${stack}`), stack)
    assert.equal(
        crashBacktraceFromStderr('[crash backtrace] gdb is not installed on this host: no backtrace for x\n'),
        ''
    )
}

// 2c. the helper never fails the run and says why there is no stack: here, no gdb on the path
{
    const empty = tempDir('camel-nogdb-')
    const helper = posix(path.join(root, 'scripts', 'host-core-backtrace.sh'))
    const done = spawnSync(gitBash(), ['-c', 'B=$(command -v bash); PATH="$1" "$B" "$2" /x/camel 0', '_', posix(empty), helper], {
        encoding: 'utf8',
        timeout: 30000,
    })
    assert.equal(done.status, 0)
    assert.match(done.stdout, /^\[crash backtrace\] gdb is not installed on this host/)
}

// 3. the temporary-directory contract's failure path: an uncaught error still removes its directory
{
    const probe = tempDirExitProbe({ fail: 'throw' })
    assert.equal(probe.status, 1)
    assert.equal(probe.removed, true)
}

console.log('camel-remote install choice and crash backtrace: 8 install cases, runner crash rules, handler stderr stack, helper without gdb')
