// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `promote.mjs tag`: a promotion's tag pushed again, over throwaway repositories.
 *
 * The publish pushes one small ref for the tag, and that push can fail on its own -- a remote that
 * closes the connection leaves it hanging until its limit, and the run says so and moves on. The
 * record then stops at the last tag that arrived, and the way back is this entry point rather than a
 * hand push: a tag written by hand is a record no check saw.
 *
 * The point of the subcommand is that it can be run twice. The second run reads the tag off the
 * remote and changes no ref -- in this repository and in the remote -- because the answer it acts on
 * is the remote's, not an assumption that the first run must have worked. A tag already on the remote
 * at another commit is a refusal: which tip a promotion published is not this subcommand's to move.
 *
 * The tip comes from the record the publish wrote, in the order the records outlive their jobs: the
 * local tag, else a job's record, else the record in the reports directory of the ref the settings
 * name. All three are read here, over a bare repository as the remote.
 */
import './git-env.mjs'

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..', '..')
const PROMOTE = path.join(REPO, 'scripts', 'promote.mjs')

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

const made = []

/** A remote and a checkout of it, with one commit and a record naming a number. */
function repositories() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'promote-tag-'))
    made.push(dir)
    const remote = path.join(dir, 'remote.git')
    const tree = path.join(dir, 'tree')
    fs.mkdirSync(tree)
    git(dir, 'init', '--bare', '-q', remote)
    git(tree, 'init', '-q', '-b', 'work')
    git(tree, 'config', 'user.email', 'selfcheck@example.invalid')
    git(tree, 'config', 'user.name', 'selfcheck')
    fs.mkdirSync(path.join(tree, 'internal', 'reports'), { recursive: true })
    fs.writeFileSync(path.join(tree, 'internal', 'reports', 'README.md'), 'reports\n')
    git(tree, 'add', '-A')
    git(tree, 'commit', '-q', '-m', 'the first commit')
    const first = git(tree, 'rev-parse', 'HEAD')
    git(tree, 'remote', 'add', 'origin', remote)
    git(tree, 'push', '-q', 'origin', 'HEAD:refs/heads/integration')
    git(tree, 'fetch', '-q', 'origin')
    return { dir, remote, tree, first }
}

/** The remote's tags, as `<sha> <ref>` lines. */
function remoteTags(remote) {
    return git(remote, 'for-each-ref', '--format=%(objectname) %(refname)', 'refs/tags').split('\n').filter(Boolean)
}

/** The checkout's tags, as `<sha> <ref>` lines. */
function localTags(tree) {
    return git(tree, 'for-each-ref', '--format=%(objectname) %(refname)', 'refs/tags').split('\n').filter(Boolean)
}

function tagCommand(tree, ...rest) {
    const ran = spawnSync(process.execPath, [PROMOTE, 'tag', ...rest, '--repo', tree], {
        cwd: REPO,
        encoding: 'utf8',
        windowsHide: true,
    })
    return { code: ran.status, out: `${ran.stdout}${ran.stderr}` }
}

try {
    // 1. A tag that is not on the remote is pushed, and the line says which commit arrived.
    {
        const { remote, tree, first } = repositories()
        git(tree, 'tag', 'promotion/7', first)
        const answer = tagCommand(tree, '--promotion', '7')
        check('a missing tag is pushed and said so', answer.code === 0 && /tag promotion\/7: /.test(answer.out) && / is on origin/.test(answer.out), answer.out)
        const listed = remoteTags(remote)
        check(
            'the remote names it at the tip this tree published',
            listed.length === 1 && listed[0] === `${first} refs/tags/promotion/7`,
            JSON.stringify(listed),
        )

        // 2. The same command again: the answer is the remote's, and no ref moves.
        const before = { remote: remoteTags(remote), local: localTags(tree) }
        const again = tagCommand(tree, '--promotion', '7')
        check(
            'the second run says the tag is already there and pushes nothing',
            again.code === 0 && /already there/.test(again.out) && /nothing pushed/.test(again.out),
            again.out,
        )
        check(
            'the second run changes no ref, here or on the remote',
            JSON.stringify(remoteTags(remote)) === JSON.stringify(before.remote) &&
                JSON.stringify(localTags(tree)) === JSON.stringify(before.local),
            `${JSON.stringify(before)} -> ${JSON.stringify({ remote: remoteTags(remote), local: localTags(tree) })}`,
        )
    }

    // 3. A promotion whose local tag is gone still has its record, and the record says which tip.
    {
        const { remote, tree, first } = repositories()
        const record = { kind: 'promotion', promotion: 9, tip: first }
        fs.writeFileSync(path.join(tree, 'internal', 'reports', '2026-01-01-promotion-9.record.json'), `${JSON.stringify(record, null, 2)}\n`)
        git(tree, 'add', '-A')
        git(tree, 'commit', '-q', '-m', 'the record of promotion 9')
        git(tree, 'push', '-q', 'origin', 'HEAD:refs/heads/integration')
        git(tree, 'fetch', '-q', 'origin')
        const answer = tagCommand(tree, '--promotion', '9')
        check('the tip is read from the record of the ref the settings name', answer.code === 0 && /created here at/.test(answer.out), answer.out)
        check(
            'the tag the record produced names the recorded tip',
            remoteTags(remote).join('\n') === `${first} refs/tags/promotion/9`,
            JSON.stringify(remoteTags(remote)),
        )
    }

    // 4. A tag on the remote at another commit is refused, and the remote keeps its own.
    {
        const { remote, tree, first } = repositories()
        fs.writeFileSync(path.join(tree, 'second.txt'), 'a second commit\n')
        git(tree, 'add', '-A')
        git(tree, 'commit', '-q', '-m', 'the second commit')
        const second = git(tree, 'rev-parse', 'HEAD')
        git(tree, 'push', '-q', 'origin', 'HEAD:refs/heads/integration')
        git(tree, 'tag', 'promotion/8', second)
        git(tree, 'push', '-q', 'origin', 'refs/tags/promotion/8')
        // The tree's own tag now says the first commit, which disagrees with the remote.
        git(tree, 'tag', '-f', 'promotion/8', first)
        const before = remoteTags(remote)
        const answer = tagCommand(tree, '--promotion', '8')
        check(
            'a tag the remote holds at another commit is refused, naming both commits',
            answer.code === 2 && answer.out.includes(first.slice(0, 12)) && answer.out.includes(second.slice(0, 12)),
            `${answer.code}: ${answer.out}`,
        )
        check('the refusal leaves the remote tag where it was', JSON.stringify(remoteTags(remote)) === JSON.stringify(before), JSON.stringify(remoteTags(remote)))
    }

    // 5. A number with neither a tag nor a record is refused, and the refusal says where it looked.
    {
        const { tree } = repositories()
        const answer = tagCommand(tree, '--promotion', '11')
        check(
            'no tag and no record is a refusal that names what was looked for',
            answer.code === 2 && /promotion-11\.record\.json/.test(answer.out),
            `${answer.code}: ${answer.out}`,
        )
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`promote-tag: ${checks} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)
