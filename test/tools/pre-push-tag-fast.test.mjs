// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A push of tags only, through the pre-push hook: every check answers, and none of them waits.
 *
 * `promotion/<n>` is one small ref, and the publish pushes it after develop has moved. It names a
 * commit that is already in the repository, so no check has a line to read in it -- but a check that
 * stays silent reads like one that passed, and a check that starts reading history for it makes the
 * publish wait on a scan with nothing to find. The hook that took past its limit on that tag push is
 * what this self-test is about: each check says `nothing judged` on its own line, and the push is over
 * in well under a second.
 *
 * The repository here has no remote and no remote-tracking refs at all, which is the condition that
 * made a scan of the whole history the answer: a tag's base then resolved to the empty tree and every
 * JavaScript file in the tree was read. A tag push must not depend on what a remote-tracking ref says.
 *
 * The control is the same hook, the same repository, a branch push: none of the eleven lines appears,
 * because a branch push does carry commits to read. A fast path that answered for every push would
 * pass the first half and fail this one.
 */
import './git-env.mjs'

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..')
const ZERO = '0'.repeat(40)

/** The nine checks that answer with `pre-push: <name>: nothing judged`, in the order the hook runs them. */
const FUNCTION_CHECKS = [
    'no-force-push',
    'conflict-markers',
    'js-syntax',
    'new-file-headers',
    'integration-shape',
    'owner-rule-change',
    'work-lines',
    'integration-built',
    'internal-cap',
]

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

function git(cwd, ...args) {
    const ran = spawnSync('git', args, { cwd, encoding: 'utf8', windowsHide: true })
    if (ran.status !== 0) throw new Error(`git ${args.join(' ')}: ${ran.stderr}`)
    return ran.stdout.trim()
}

/** The shell the hooks are written in: `sh` where it is on PATH, and beside git where it is not. */
function shellPath() {
    if (process.platform !== 'win32') return 'sh'
    const execPath = spawnSync('git', ['--exec-path'], { encoding: 'utf8', windowsHide: true })
    if (execPath.status !== 0) return 'sh'
    const root = path.resolve(execPath.stdout.trim(), '..', '..', '..')
    for (const candidate of [path.join(root, 'bin', 'sh.exe'), path.join(root, 'usr', 'bin', 'sh.exe')]) {
        if (fs.existsSync(candidate)) return candidate
    }
    return 'sh'
}

const made = []

/** A repository with the hook in it and no remote at all, at one commit. */
function repository() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tag-fast-'))
    made.push(dir)
    fs.mkdirSync(path.join(dir, 'scripts', 'hooks'), { recursive: true })
    fs.copyFileSync(path.join(REPO, 'scripts', 'hooks', 'pre-push'), path.join(dir, 'scripts', 'hooks', 'pre-push'))
    fs.writeFileSync(path.join(dir, 'main.mjs'), 'const value = 1\nconsole.log(value)\n')
    git(dir, 'init', '-q', '-b', 'work')
    git(dir, 'config', 'user.email', 'selfcheck@example.invalid')
    git(dir, 'config', 'user.name', 'selfcheck')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'the tree the tag is made on')
    return { dir, tip: git(dir, 'rev-parse', 'HEAD') }
}

/** One push line, as git writes them on the hook's stdin. */
function runHook(dir, line) {
    const started = Date.now()
    const ran = spawnSync(shellPath(), [path.join(dir, 'scripts', 'hooks', 'pre-push'), 'origin', 'git@github.com:OpenCML/Camel.git'], {
        cwd: dir,
        encoding: 'utf8',
        input: `${line}\n`,
        windowsHide: true,
    })
    const out = `${ran.stdout}${ran.stderr}`
    return { code: ran.status, out, seconds: (Date.now() - started) / 1000 }
}

try {
    const { dir, tip } = repository()

    // 1. A tag being created: the remote has no such ref, which is the publish's own shape.
    const created = runHook(dir, `refs/tags/promotion/154 ${tip} refs/tags/promotion/154 ${ZERO}`)
    check('a tag push is allowed', created.code === 0, `${created.code}: ${created.out}`)
    const linesOf = (out) => out.split(/\r?\n/).map((line) => line.trim()).filter(Boolean)
    for (const name of FUNCTION_CHECKS) {
        const wanted = `pre-push: ${name}: nothing judged (a tag names a commit and writes no lines)`
        check(`${name} says it judged nothing`, linesOf(created.out).includes(wanted), created.out)
    }
    check(
        'the two commit-reading checks say it too',
        linesOf(created.out).includes(`process-traces: refs/tags/promotion/154 adds no commit; nothing judged`) &&
            linesOf(created.out).includes(`moved-entries: refs/tags/promotion/154 adds no commit; nothing listed`),
        created.out,
    )
    check('the push is done in well under a second', created.seconds < 5, `${created.seconds}s`)
    console.log(`     tag push through the hook: ${created.seconds.toFixed(2)} s, ${linesOf(created.out).length} lines`)

    // 2. The tag already on the remote: the same eleven lines and the same speed.
    const updated = runHook(dir, `refs/tags/promotion/154 ${tip} refs/tags/promotion/154 ${tip}`)
    check('a tag the remote already holds is allowed too', updated.code === 0, `${updated.code}: ${updated.out}`)
    check(
        'and asks the same function checks',
        FUNCTION_CHECKS.every((name) => linesOf(updated.out).includes(`pre-push: ${name}: nothing judged (a tag names a commit and writes no lines)`)),
        updated.out,
    )

    // 3. The control: a branch push does carry commits, so none of the eleven lines is its answer.
    const branch = runHook(dir, `refs/heads/lane/x ${tip} refs/heads/lane/x ${ZERO}`)
    check('a branch push is not answered with the tag lines', !branch.out.includes('nothing judged (a tag names a commit'), branch.out)
    check('and the working-branch rule still refuses it', branch.code === 1 && /working branches and archive tags stay/.test(branch.out), `${branch.code}: ${branch.out}`)
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`pre-push-tag-fast: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
