// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The base the pre-push hook reads a batch of test entries from, over throwaway repositories.
 *
 * A batch is read between the tree it starts from and the tree it sends. The tree it starts from is
 * what the pushed tip and the remote have in common, not the remote's tip: a branch made against an
 * older integration does not hold what integration gained since it was made, and a base at that tip
 * reads every entry gained in the meantime as an entry the batch removed. Both directions are here:
 * a fast-forward batch that drops an entry lists it as removed, and a branch that forked before the
 * remote gained an entry does not list that entry as removed.
 *
 * `scripts/hooks/pre-push --judge-base <local> <remote>` answers the base; the checker is then run
 * over it exactly as the hook runs it, `--before <base> --after <local>`; it reports and exits 0.
 */
import './git-env.mjs'

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..')
const COPIES = [
    'scripts/check-moved-entries.mjs',
    'scripts/lib/plan-entry-text.mjs',
    'scripts/lib/child-process.mjs',
    'scripts/hooks/pre-push',
]
const MAP = 'test/selection/moved-entries.json'
const ZERO = '0'.repeat(40)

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

const entry = (name, rel) =>
    `[[tests]]\nname = "${name}"\nkind = "behavior"\ncase = "${rel}"\nargs = ["\${case}"]\nexpect_exit = 0\n`
const planText = (id, ...entries) => `id = "${id}"\ntier = "fast"\n\n${entries.join('\n')}`
const KEEP = planText('keep', entry('kept', '../../../../cases/keep.cml'))
const ALSO = planText('also', entry('also_kept', '../../../../cases/also.cml'))
const CASES = { 'test/cases/keep.cml': 'let kept = 1\n', 'test/cases/also.cml': 'let also = 2\n' }

const made = []

/** A repository with the checker and the hook's base answer copied in, at one commit. */
function repository() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'judge-base-'))
    made.push(dir)
    for (const rel of COPIES) {
        fs.mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true })
        fs.copyFileSync(path.join(REPO, rel), path.join(dir, rel))
    }
    const write = (rel, text) => {
        fs.mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true })
        fs.writeFileSync(path.join(dir, rel), text)
    }
    write('test/plans/feat/x/keep.plan.toml', KEEP)
    for (const [rel, text] of Object.entries(CASES)) write(rel, text)
    write(MAP, `${JSON.stringify({ comment: 'fixture', entries: [] }, null, 2)}\n`)
    git(dir, 'init', '-q', '-b', 'work')
    git(dir, 'config', 'user.email', 'selfcheck@example.invalid')
    git(dir, 'config', 'user.name', 'selfcheck')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'the tree a batch starts from')
    const start = git(dir, 'rev-parse', 'HEAD')
    return { dir, start, write }
}

function commit(dir, message) {
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', message)
    return git(dir, 'rev-parse', 'HEAD')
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

/** What the hook asks for: the base it reads a push from. */
function judgeBase(dir, local, remote) {
    const ran = spawnSync(shellPath(), [path.join(dir, 'scripts/hooks/pre-push'), '--judge-base', local, remote], {
        cwd: dir,
        encoding: 'utf8',
        windowsHide: true,
    })
    if (ran.error) throw ran.error
    return { code: ran.status, base: ran.stdout.trim() }
}

/** The checker, run over that base the way the hook runs it. */
function judge(dir, base, after) {
    const ran = spawnSync(
        process.execPath,
        [path.join(dir, 'scripts/check-moved-entries.mjs'), '--before', base, '--after', after],
        { cwd: dir, encoding: 'utf8', windowsHide: true },
    )
    return { code: ran.status, out: `${ran.stdout}${ran.stderr}` }
}

try {
    // 1. A fast-forward batch that drops an entry without a row is still refused. The base is the
    //    remote's tip here because the pushed tip descends from it, so nothing is lost by asking for
    //    the merge base: it is that tip.
    {
        const { dir, start } = repository()
        git(dir, 'branch', 'remote', start)
        const dropped = commit(
            (() => {
                fs.rmSync(path.join(dir, 'test/plans/feat/x/keep.plan.toml'))
                return dir
            })(),
            'the entry leaves with no row',
        )
        const answer = judgeBase(dir, dropped, start)
        check('a ref that descends from the remote tip reads from that tip', answer.base === start, `${answer.base} vs ${start}`)
        const judged = judge(dir, answer.base, dropped)
        check(
            'a fast-forward that drops an entry lists it as removed, exit 0',
            judged.code === 0 && judged.out.includes('removed (1)'),
            `${judged.code} ${judged.out}`,
        )
        check(
            'the report names the entry, which is what the push message prints one to a line',
            judged.out.includes('[moved-entries]   keep/kept'),
            judged.out,
        )
    }

    // 2. A branch that forked before the remote gained an entry is not refused for that entry. This
    //    is the push the hook was refusing: the local tree is behind integration, not removing from
    //    it, and the same two refs read from the remote's tip refuse (the control below).
    {
        const { dir, start, write } = repository()
        git(dir, 'branch', 'local', start)
        write('test/plans/feat/x/also.plan.toml', ALSO)
        write('test/cases/also.cml', CASES['test/cases/also.cml'])
        const remote = commit(dir, 'an entry arrives on the published line')
        git(dir, 'checkout', '-q', 'local')
        write('notes.txt', 'a change that touches no entry\n')
        const local = commit(dir, 'a branch made before that entry arrived')

        const answer = judgeBase(dir, local, remote)
        check('a branch made before the remote moved reads from the fork point', answer.base === start, `${answer.base} vs ${start}`)

        const judged = judge(dir, answer.base, local)
        check(
            'the branch does not list an entry the remote gained as removed, exit 0',
            judged.code === 0 && judged.out.includes('removed (0)'),
            `${judged.code} ${judged.out}`,
        )

        // The control: the remote's tip as the base, and the same two refs list the entry as removed.
        // Without this line the test would pass on a checker that lists nothing.
        const control = judge(dir, remote, local)
        check(
            'the same push read from the remote tip lists the entry as removed, which is why the fork point is the base',
            control.code === 0 && control.out.includes('removed (1)'),
            `${control.code} ${control.out}`,
        )
    }

    // 3. A ref no remote holds yet has no tip to meet: the base is the fork point with the published
    //    line this repository knows, not the empty tree.
    {
        const { dir, start } = repository()
        git(dir, 'update-ref', 'refs/remotes/origin/integration', start)
        fs.rmSync(path.join(dir, 'test/cases/keep.cml'))
        const local = commit(dir, 'the first push of a branch')
        const answer = judgeBase(dir, local, ZERO)
        check('a ref no remote holds is read from the fork point, not the empty tree', answer.base === start, `${answer.base} vs ${start}`)
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`pre-push-judge-base: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)