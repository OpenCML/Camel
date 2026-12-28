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
 * The `landing` group covers `scripts/lib/records-landing.mjs` on a repository without a remote: the
 * merges are real and the pushes are stubs, so the three cases -- the tip moving under the push (one
 * retry, the records still land, the tag still names the measured tip), the ordinary path (one attempt),
 * and five refusals (the landing is the merge seat's, `recordOnIntegration` false, the count in the
 * log) -- are rehearsed rather than raced.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { nextPromotionNumber, tagNumber } from '../../scripts/lib/promotion-number.mjs'
import { landRecords, mergeRecordsOntoTip } from '../../scripts/lib/records-landing.mjs'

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
    // A promotion judged and not published yet: no tag shows its number, and its job does.
    const unpublished = nextPromotionNumber({ read, remote: 'origin', develop: 'develop', tables, jobs: 121 })
    check(
        'not-landed',
        'the number of a promotion judged and not published is not taken again',
        unpublished.number === 122 && unpublished.source === 'jobs',
        `number = ${unpublished.number}, source = ${unpublished.source}`,
    )
    const published = nextPromotionNumber({ read, remote: 'origin', develop: 'develop', tables, jobs: 120 })
    check('not-landed', 'a job that published adds nothing to its tag', published.number === 121 && published.source === 'tags')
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

    // ---- the record branch and the tip each drop the same old record and add their own
    const renameRepo = path.join(root, 'renames')
    fs.mkdirSync(renameRepo)
    git(renameRepo, ['-c', 'init.defaultBranch=integration', 'init', '--quiet'])
    git(renameRepo, ['config', 'user.name', 't'])
    git(renameRepo, ['config', 'user.email', 't@example.invalid'])
    const recordOf = (n) => path.join(renameRepo, 'internal', 'reports', `2026-12-02-promotion-${n}.record.json`)
    const recordText = (n) => `{ "promotion": ${n},\n${'  "case": "green",\n'.repeat(40)}}\n`
    write(recordOf(1), recordText(1))
    const shared = commitAll(renameRepo, 'record 1')
    const replacedBy = (n) => {
        git(renameRepo, ['checkout', '--quiet', '--detach', shared])
        fs.rmSync(recordOf(1))
        write(recordOf(n), recordText(n))
        return commitAll(renameRepo, `record ${n}`)
    }
    replacedBy(2)
    write(recordOf(3), recordText(3))
    const landedOn = commitAll(renameRepo, 'record 3')
    const landed = mergeRecordsOntoTip({ tree: renameRepo, on: landedOn, recordCommit: replacedBy(4), recordBranch: 'record/4' })
    const kept = landed.sha ? git(renameRepo, ['ls-tree', '-r', '--name-only', landed.sha]).split('\n') : []
    check(
        'landing',
        'two sides that each replace the oldest record merge, and the two newest records stand',
        kept.length === 2 && kept[0].endsWith('promotion-3.record.json') && kept[1].endsWith('promotion-4.record.json'),
        JSON.stringify({ kept, said: landed.said ?? null }),
    )

    // ---- landing the records on integration, rehearsed on a repository without a remote
    //
    // `integration` moves while a promotion publishes: the merge is built on the tip read a moment
    // earlier and the push is refused as a non-fast-forward. `scripts/lib/records-landing.mjs` reads
    // the tip again, merges on it, and pushes that; the branches below are that, with the pushes as
    // stubs and the merges real.
    const landingRepo = path.join(root, 'landing')
    fs.mkdirSync(landingRepo)
    git(landingRepo, ['-c', 'init.defaultBranch=integration', 'init', '--quiet'])
    write(path.join(landingRepo, 'README.md'), 'the tree\n')
    commitAll(landingRepo, 'the tree')
    write(path.join(landingRepo, 'measured.txt'), 'the measured tip\n')
    const measuredTip = commitAll(landingRepo, 'the measured tip')
    git(landingRepo, ['tag', 'promotion/121', measuredTip])
    write(path.join(landingRepo, 'internal', 'reports', '2026-12-02-promotion-121.record.json'), '{ "promotion": 121 }\n')
    const recordCommit = commitAll(landingRepo, 'promotion 121: records')
    git(landingRepo, ['update-ref', 'refs/remotes/origin/integration', measuredTip])
    const recordBranch = `record/promotion-121-${measuredTip.slice(0, 12)}`
    const integrationTip = () => git(landingRepo, ['rev-parse', 'refs/remotes/origin/integration'])
    const realMerge = (on) => {
        git(landingRepo, ['checkout', '--quiet', '--detach', on])
        const run = spawnSync(
            'git',
            [
                '-C',
                landingRepo,
                '-c',
                'commit.gpgsign=false',
                'merge',
                '--no-ff',
                '--no-edit',
                '-m',
                `Merge ${recordBranch} into integration`,
                recordCommit,
            ],
            { encoding: 'utf8' },
        )
        if (run.status !== 0) {
            spawnSync('git', ['-C', landingRepo, 'merge', '--abort'], { encoding: 'utf8' })
            return { said: run.stderr }
        }
        return { sha: git(landingRepo, ['rev-parse', 'HEAD']) }
    }
    // A merge seat lands a batch on the tip the merge was built on, in the moment between the merge and
    // the push.
    git(landingRepo, ['checkout', '--quiet', '-b', 'seat', measuredTip])
    write(path.join(landingRepo, 'batch.txt'), 'a batch landed\n')
    const stolenTip = commitAll(landingRepo, 'a batch landed on integration')

    // ---- 1. the tip moves under the push: one retry, and the records land
    const raceLog = []
    let racePushes = 0
    const raced = await landRecords({
        recordBranch,
        promotion: 121,
        remote: 'origin',
        measuredTip,
        readIntegration: async () => ({ tip: integrationTip(), carries: true }),
        mergeOnto: realMerge,
        push: async (sha) => {
            racePushes += 1
            if (racePushes === 1) {
                git(landingRepo, ['update-ref', 'refs/remotes/origin/integration', stolenTip])
                return { code: 1, said: '! [rejected]        0000..0000 -> integration (non-fast-forward)' }
            }
            git(landingRepo, ['update-ref', 'refs/remotes/origin/integration', sha])
            return { code: 0 }
        },
        log: (line) => raceLog.push(line),
    })
    check('landing', 'a tip that moved under the push is retried once', raced.landed === true && raced.attempts === 2, `landed = ${raced.landed}, attempts = ${raced.attempts}`)
    check('landing', 'the second merge is built on the new tip', git(landingRepo, ['rev-parse', `${raced.merged}^1`]) === stolenTip, `first parent = ${git(landingRepo, ['rev-parse', `${raced.merged}^1`]).slice(0, 12)}`)
    check('landing', 'the second parent is the record commit', git(landingRepo, ['rev-parse', `${raced.merged}^2`]) === recordCommit)
    check(
        'landing',
        'the success line is the one the docs quote, unchanged',
        raceLog.filter((line) => new RegExp(`^\\[publish\\] the records of promotion 121 landed on integration as ${raced.merged.slice(0, 12)}$`).test(line)).length === 1,
        raceLog.find((line) => line.includes('landed on integration')) ?? 'no success line',
    )
    check(
        'landing',
        'the retry is said as a retry',
        raceLog.some((line) => /took 2 attempts: origin\/integration moved between the merge and the push$/.test(line)),
        raceLog.find((line) => line.includes('took 2 attempts')) ?? 'no retry line',
    )
    check(
        'landing',
        'the tag still names the measured tip, not the record commit',
        git(landingRepo, ['rev-parse', 'refs/tags/promotion/121']) === measuredTip,
        `tag = ${git(landingRepo, ['rev-parse', 'refs/tags/promotion/121']).slice(0, 12)}`,
    )

    // ---- 2. the ordinary path: one merge, one push, no retry
    const plainLog = []
    const plain = await landRecords({
        recordBranch,
        promotion: 121,
        remote: 'origin',
        measuredTip,
        readIntegration: async () => ({ tip: integrationTip(), carries: true }),
        mergeOnto: realMerge,
        push: async (sha) => {
            git(landingRepo, ['update-ref', 'refs/remotes/origin/integration', sha])
            return { code: 0 }
        },
        log: (line) => plainLog.push(line),
    })
    check('landing', 'without a race it lands on the first attempt', plain.landed === true && plain.attempts === 1, `landed = ${plain.landed}, attempts = ${plain.attempts}`)
    check('landing', 'and says nothing about a retry', !plainLog.some((line) => line.includes('attempt')), plainLog.join(' / ') || 'no lines')

    // ---- 3. five refusals: the landing is left to the merge seat, and it says how many attempts it made
    const giveUpLog = []
    let giveUpPushes = 0
    const gaveUp = await landRecords({
        recordBranch,
        promotion: 121,
        remote: 'origin',
        measuredTip,
        readIntegration: async () => ({ tip: integrationTip(), carries: true }),
        mergeOnto: realMerge,
        push: async () => {
            giveUpPushes += 1
            return { code: 1, said: '! [rejected] 0000..0000 -> integration (non-fast-forward)' }
        },
        log: (line) => giveUpLog.push(line),
    })
    check('landing', 'five refusals leave the landing to the merge seat', gaveUp.landed === false, `landed = ${gaveUp.landed}`)
    check('landing', 'and the pushes are five', giveUpPushes === 5, `pushes = ${giveUpPushes}`)
    check(
        'landing',
        'the log says how many attempts were made and what is left',
        giveUpLog.some((line) => /were not landed after 5 attempts/.test(line) && /recordOnIntegration is false/.test(line) && line.includes(recordBranch)),
        giveUpLog[giveUpLog.length - 1] ?? 'no line',
    )

    // ---- 4. a tip that does not carry the measured commit: no merge is made at all, because it would
    // bring the promotion itself into integration under a `docs-only` reading. The seat lands both.
    write(path.join(landingRepo, 'other-line.txt'), 'integration without the promotion\n')
    const withoutPromotion = commitAll(landingRepo, 'a tip that does not carry the promotion')
    const notCarriedLog = []
    let notCarriedPushes = 0
    const notCarried = await landRecords({
        recordBranch,
        promotion: 121,
        remote: 'origin',
        measuredTip,
        readIntegration: async () => ({ tip: withoutPromotion, carries: false }),
        mergeOnto: realMerge,
        push: async () => {
            notCarriedPushes += 1
            return { code: 0 }
        },
        log: (line) => notCarriedLog.push(line),
    })
    check('landing', 'a tip without the measured commit is not merged on', notCarried.landed === false && notCarriedPushes === 0, `landed = ${notCarried.landed}, pushes = ${notCarriedPushes}`)
    check(
        'landing',
        'and the reason says so',
        notCarriedLog.some((line) => /does not carry .*the promotion itself has not landed/.test(line)),
        notCarriedLog[0] ?? 'no line',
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
