// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/fast-lane.mjs` and `scripts/merge-batch.mjs --no-build` over a throwaway remote: what a build
 * does not read lands by itself, what a build reads is left alone whatever its author says, a tool whose
 * self-test fails does not land, and a change to the host tools lands only after a host run that passed.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
delete process.env.CAMEL_TEST_BASE
let failed = 0
let ran = 0
const check = (name, holds, detail = '') => {
    ran++
    if (holds) return
    failed++
    console.log(`FAIL  ${name}\n      ${String(detail).split('\n').filter(Boolean).slice(-14).join('\n      ')}`)
}
const git = (dir, ...args) => execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim()
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'fast-lane-'))
const [remote, maker, seat] = ['remote.git', 'maker', 'seat'].map((name) => path.join(root, name))
const write = (rel, text) => {
    fs.mkdirSync(path.dirname(path.join(maker, rel)), { recursive: true })
    fs.writeFileSync(path.join(maker, rel), text)
}
const identity = (dir) => {
    for (const [key, value] of [['user.name', 't'], ['user.email', 't@example.invalid'], ['core.autocrlf', 'false'], ['commit.gpgsign', 'false']]) git(dir, 'config', key, value)
}
const branch = (name, files, note) => {
    git(maker, 'checkout', '--quiet', '-B', name, 'origin/integration')
    for (const [rel, text] of Object.entries(files)) write(rel, text)
    git(maker, 'add', '-A')
    git(maker, 'commit', '--quiet', '-m', note)
    git(maker, 'push', '--quiet', '--force', 'origin', name)
    return git(maker, 'rev-parse', 'HEAD')
}
const hostRan = path.join(root, 'host-ran')
const hostCheck = path.join(root, 'host.mjs')
const pass = (hostSays = 'RUN_EXIT=0', meanwhile = '') => {
    fs.writeFileSync(hostCheck, `import fs from 'node:fs'\nfs.writeFileSync(${JSON.stringify(hostRan)}, '1')\n${meanwhile}\nconsole.log(${JSON.stringify(hostSays)})\n`)
    fs.rmSync(hostRan, { force: true })
    const out = spawnSync(process.execPath, [path.join(repo, 'scripts/fast-lane.mjs'), '--seat', seat, '--merge-tool', path.join(repo, 'scripts/merge-batch.mjs'), '--host-check', `node "${hostCheck}" {work}`], { encoding: 'utf8' })
    git(maker, 'fetch', '--quiet', 'origin')
    const state = JSON.parse(fs.readFileSync(path.join(seat, '.git/camel-fast-lane.json'), 'utf8'))
    return { text: `${out.stdout}${out.stderr}`, state, row: (name) => state.branches[name] ?? {} }
}
const holds = (sha) => spawnSync('git', ['-C', remote, 'merge-base', '--is-ancestor', sha, 'integration']).status === 0

try {
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
    identity(maker)
    git(maker, 'remote', 'add', 'origin', remote)
    write('scripts/test.js', "const argv = process.argv.slice(2)\nif (argv.includes('--list-backends')) console.log('(the selection file sets no limit)')\n")
    write('scripts/build.js', "import { stamp } from './common.js'\nconsole.log(stamp)\n")
    write('scripts/common.js', "export const stamp = 'a build'\n")
    write('scripts/collect-out.js', 'export const collected = 1\n')
    write('scripts/diagnostics-catalog.mjs', 'export const catalog = 1\n')
    write('scripts/generated-files.json', '{ "generated": [] }\n')
    write('docs/page.md', 'one\n')
    write('src/a.cpp', 'int a;\n')
    git(maker, 'add', '-A')
    git(maker, 'commit', '--quiet', '-m', 'tip')
    git(maker, 'push', '--quiet', 'origin', 'integration')
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
    identity(seat)

    const page = branch('fsh-dev', { 'docs/page.md': 'two\n' }, 'a page')
    const quiet = branch('dm/quiet', { 'docs/other.md': 'x\n' }, 'a page nobody declared ready')
    const source = branch('dm/source', { 'docs/more.md': 'x\n', 'src/a.cpp': 'int b;\n' }, 'a source\n\nFast-Lane: yes')
    const tip = git(remote, 'rev-parse', 'integration')
    let now = pass()
    check('a page on fsh-dev lands by itself', holds(page) && now.row('fsh-dev').outcome === 'landed', now.text)
    check('it lands as a merge', git(remote, 'rev-list', '--first-parent', '--count', `${tip}..integration`) === '1', now.text)
    check('a branch that does not declare itself ready is left alone', !holds(quiet) && !now.state.branches['dm/quiet'], now.text)
    check('a source file does not land, whatever the trailer says', !holds(source) && now.row('dm/source').outcome === 'needs-build', now.text)
    check('no host run for pages', !fs.existsSync(hostRan))
    now = pass()
    check('a branch that needs a build is not tried again until it moves', !/dm\/source/.test(now.text), now.text)

    const broken = branch('fsh-dev', { 'scripts/thing.mjs': 'export {}\n', 'scripts/thing.test.mjs': "console.log('thing is broken')\nprocess.exit(1)\n" }, 'a tool')
    now = pass()
    check('a tool whose self-test fails does not land, and the reason is kept', !holds(broken) && now.row('fsh-dev').outcome === 'failed' && /thing is broken/.test(now.row('fsh-dev').why), now.text)
    now = pass()
    check('a failure is kept, not tried on every pass', now.row('fsh-dev').outcome === 'failed' && !/failed/.test(now.text), now.text)
    const mended = branch('fsh-dev', { 'scripts/thing.mjs': 'export {}\n', 'scripts/thing.test.mjs': 'process.exit(0)\n' }, 'a tool that works')
    now = pass()
    check('the mended tool lands at the next pass', holds(mended), now.text)

    const host = branch('fsh-dev', { 'internal/tools/camel-remote.ps1': '# a host tool\n' }, 'a host tool')
    now = pass('RUN_EXIT=1')
    check('a host tool whose host run fails does not land', !holds(host) && fs.existsSync(hostRan) && now.row('fsh-dev').outcome === 'failed', now.text)
    const again = branch('fsh-dev', { 'internal/tools/camel-remote.ps1': '# a host tool, mended\n' }, 'a host tool')
    now = pass()
    check('it lands after a host run that passed', holds(again) && fs.existsSync(hostRan), now.text)
    const slots = branch('fsh-dev', { 'internal/tools/host-slots.sh': '# the slot script\n' }, 'the slot script')
    now = pass('RUN_EXIT=0', `if (process.argv.includes('host-slots')) { console.log('FAIL a lock'); process.exit(1) }`)
    check('the slot script does not land when its own checks fail on the host', !holds(slots) && now.row('fsh-dev').outcome === 'failed' && /FAIL a lock/.test(now.row('fsh-dev').why), now.text)
    const locked = branch('fsh-dev', { 'internal/tools/host-slots.sh': '# the slot script, mended\n' }, 'the slot script')
    now = pass()
    check('it lands once they pass', holds(locked), now.text)
    const moved = branch('other', { 'src/a.cpp': 'int b;\n' }, 'a source file')
    const beside = branch('fsh-dev', { 'internal/tools/camel-remote.ps1': '# a host tool, again\n' }, 'a host tool')
    now = pass('RUN_EXIT=0', `import { execFileSync } from 'node:child_process'\nexecFileSync('git', ['-C', ${JSON.stringify(maker)}, 'push', '--quiet', 'origin', 'other:integration'])`)
    check('a branch lands over a batch that built and landed meanwhile', holds(moved) && holds(beside) && now.row('fsh-dev').outcome === 'landed', now.text)
    const plugin = branch('fsh-dev', { 'internal/tools/camel-oversight/note.js': '// the watch, not a host tool\n' }, 'the watch')
    now = pass()
    check('a change to the watch lands without a host run', holds(plugin) && !fs.existsSync(hostRan), now.text)

    const last = branch('aa/tool', { 'internal/tools/camel-remote.ps1': '# replaced while it is checked\n' }, 'a host tool\n\nFast-Lane: yes')
    const first = branch('zz/page', { 'docs/late.md': 'x\n' }, 'a page\n\nFast-Lane: yes')
    now = pass('RUN_EXIT=1', `import { execFileSync } from 'node:child_process'\nexecFileSync('git', ['-C', ${JSON.stringify(maker)}, 'push', '--quiet', 'origin', ':aa/tool'])`)
    check('a page lands before a tool is checked', holds(first) && now.text.indexOf('zz/page') < now.text.indexOf('aa/tool'), now.text)
    check('a branch taken away meanwhile is not called failed', !holds(last) && now.row('aa/tool').outcome === 'overtaken', now.text)

    git(maker, 'checkout', '--quiet', 'fsh-dev')
    git(maker, 'merge', '--quiet', '--no-ff', '-m', 'the tip comes in', 'origin/integration')
    git(maker, 'commit', '--quiet', '--allow-empty', '-m', 'nothing new')
    git(maker, 'push', '--quiet', 'origin', 'fsh-dev')
    const before = git(remote, 'rev-parse', 'integration')
    now = pass()
    check('a branch with nothing new is no failure and makes no merge', now.row('fsh-dev').outcome === 'landed' && git(remote, 'rev-parse', 'integration') === before, now.text)

    fs.writeFileSync(path.join(seat, '.git/camel-fast-lane.lock'), '999999999')
    const late = branch('fsh-dev', { 'docs/page.md': 'three\n' }, 'a page')
    now = pass()
    check('the lock of a pass that died is taken over', holds(late), now.text)
    fs.writeFileSync(path.join(seat, '.git/camel-fast-lane.lock'), String(process.pid))
    const held = branch('fsh-dev', { 'docs/page.md': 'four\n' }, 'a page')
    now = pass()
    check('two passes do not run at once', !holds(held) && /another pass/.test(now.text), now.text)
} finally {
    fs.rmSync(root, { recursive: true, force: true })
}
console.log(`fast-lane: ${ran} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
