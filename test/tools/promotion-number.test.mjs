// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The number a promotion takes is read from `develop`'s history -- the `promotion/<n>` tag every publish
 * writes -- and not from the reports directory of the measured tip.
 *
 * The defect this pins: a promotion's records are committed above the tip they name, so they reach
 * `integration` after the promotion and not with it. The number used to be "the highest promotion table
 * in the reports directory of the measured tip, plus one", so two promotions of the same tip read the
 * same table and both took 120 -- `record/promotion-120-<one tip>` and `record/promotion-120-<another>`
 * are both in that repository's history.
 *
 * The positive case is the ordinary history; the counter-example is the defect itself -- the previous
 * promotion's record has not landed on `integration`, so the reports directory alone answers with the
 * number already taken, and the answer must still be the next one. Two checks pin the third parties: the
 * `record/promotion-<n>-<tip>` branches are not a source, and the reports directory is only the last
 * resort for a checkout that carries no tag.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from 'node:child_process'
import { nextPromotionNumber, tagNumber } from '../../scripts/lib/promotion-number.mjs'

const checks = []
function check(group, name, holds, detail) {
    checks.push({ group, name, holds: Boolean(holds), detail: detail ?? '' })
}
// One group is one case of the plan: `positive` is the ordinary history, `not-landed` is the defect --
// the previous promotion's record has not reached `integration`. No argument runs every group.
const only = process.argv[2] ?? ''

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'promotion-number-'))

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

function write(file, text) {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, text)
}

function commitAll(dir, message) {
    git(dir, ['add', '-A'])
    git(dir, [
        '-c',
        'user.name=t',
        '-c',
        'user.email=t@example.invalid',
        '-c',
        'commit.gpgsign=false',
        'commit',
        '--quiet',
        '-m',
        message,
    ])
    return git(dir, ['rev-parse', 'HEAD'])
}

/// What one git command printed in `dir`, or an empty string when it could not answer.
function readIn(dir) {
    return (args) => {
        const run = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' })
        return run.status === 0 ? run.stdout : ''
    }
}

/// A promotion's own files, as the reports directory of the tip that promotion measured holds them.
function measure(dir, number) {
    write(path.join(dir, 'internal', 'reports', `2026-12-02-promotion-${number}-reds.tsv`), '# plan\ttest\tclass\tevidence\n')
    write(path.join(dir, 'internal', 'reports', `2026-12-02-promotion-${number}.record.json`), `{ "promotion": ${number} }\n`)
    return commitAll(dir, `measure promotion ${number}`)
}

try {
    const repo = path.join(root, 'repo')
    fs.mkdirSync(repo)
    git(repo, ['-c', 'init.defaultBranch=integration', 'init', '--quiet'])
    write(path.join(repo, 'README.md'), 'the tree\n')
    commitAll(repo, 'the tree')
    // Promotion 119 has landed on integration -- the last record the measured tip carries.
    const tip = measure(repo, 119)
    git(repo, ['update-ref', 'refs/remotes/origin/develop', tip])
    // Promotion 120 was published on that same tip: develop carries its tag, and its record has not been
    // merged onto integration yet, which is why the reports directory of the tip still stops at 119.
    git(repo, ['tag', 'promotion/120', tip])
    // Its record branch is on the remote too. It is not a source any more: the tag above is.
    git(repo, ['update-ref', `refs/remotes/origin/record/promotion-130-${tip.slice(0, 12)}`, tip])
    // A tag on a commit develop does not carry is not a number develop took.
    git(repo, ['checkout', '--quiet', '-b', 'elsewhere'])
    write(path.join(repo, 'elsewhere.txt'), 'not develop\n')
    const elsewhere = commitAll(repo, 'a commit on another line')
    git(repo, ['tag', 'promotion/130', elsewhere])
    git(repo, ['checkout', '--quiet', 'integration'])

    const read = readIn(repo)
    const tables = 119
    const answer = nextPromotionNumber({ read, remote: 'origin', develop: 'develop', tables })

    // ---- the ordinary history
    check('positive', 'the number is the tag on develop plus one', answer.number === 121, `nextPromotionNumber = ${answer.number}`)
    check('positive', 'it is read from develop history', answer.source === 'tags', `source = ${answer.source}`)
    check(
        'positive',
        'the two readings are reported',
        answer.from.tags === 120 && answer.from.tables === 119,
        JSON.stringify(answer.from),
    )
    check('positive', 'a tag develop does not carry is not counted', answer.from.tags === 120, `tags = ${answer.from.tags}`)
    check('positive', 'tagNumber reads the tag ref', tagNumber('refs/tags/promotion/121') === 121 && tagNumber('refs/tags/v0.2.9') === null)

    // ---- the defect: the previous promotion's record has not reached integration
    check('not-landed', 'the reports directory alone would take 120 again', tables + 1 === 120, `reports + 1 = ${tables + 1}`)
    check(
        'not-landed',
        'the previous record not being on integration does not reuse the number',
        answer.number === 121 && answer.source === 'tags',
        `number = ${answer.number}, source = ${answer.source}`,
    )
    check(
        'not-landed',
        'a record branch of the tip is not a source',
        answer.from.tags === 120 && answer.number === 121,
        `tags = ${answer.from.tags}, record branch promotion-130 is on the remote, number = ${answer.number}`,
    )
    // The tag is what answers. Without it -- a checkout that never fetched the tags -- the reports
    // directory is the named last resort, and it is the only thing left.
    git(repo, ['tag', '-d', 'promotion/120'])
    const withoutTags = nextPromotionNumber({ read: readIn(repo), remote: 'origin', develop: 'develop', tables })
    check(
        'not-landed',
        'without the tag the reports directory is the last resort',
        withoutTags.number === tables + 1 && withoutTags.source === 'tables',
        `number = ${withoutTags.number}, source = ${withoutTags.source}`,
    )
} finally {
    fs.rmSync(root, { recursive: true, force: true })
}

const selected = only ? checks.filter((one) => one.group === only) : checks
if (!selected.length) {
    console.log(`promotion-number: no check in the group ${only}`)
    process.exit(1)
}
let failed = 0
for (const one of selected) {
    if (!one.holds) failed += 1
    const detail = one.detail ? ` (${one.detail})` : ''
    console.log(`${one.holds ? 'ok  ' : 'FAIL'} ${one.name}${detail}`)
}
console.log(`promotion-number: ${selected.length} checks, ${failed} failed`)
process.exit(failed ? 1 : 0)