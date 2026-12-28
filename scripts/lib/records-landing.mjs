// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Landing the records of a promotion on `integration`.
 *
 * A promotion's records are committed above the tip they name, so they reach `integration` as a
 * records-only merge: first parent the tip integration is at, second parent the record commit, message
 * changing nothing the build reads -- exactly the arrival the pre-push hook asks of a push to
 * `integration`.
 *
 * `integration` moves without asking. The merge seats land batches while a promotion publishes, so a
 * merge built on the tip read a moment earlier is refused as a non-fast-forward, and the records would
 * then wait for a hand landing behind the promotion they belong to. So before every attempt the tip is
 * read from the remote again and the merge is made on it: a lost race costs one merge commit and one
 * retry, not the arrival.
 *
 * The merge is only made on a tip that already carries the measured commit. A record commit is a child
 * of the measured tip, so merging it onto a tip that does not carry it would bring the promotion itself
 * into `integration` -- a change that needs a build record and
 * belongs to the merge seat. When the tip does not carry the measured commit the landing is refused with
 * that reason, and the record branch stands for the seat to land with the promotion.
 *
 * Five attempts, then the landing is the merge seat's: the record branch is left standing, the count is
 * in the log, and the caller records `recordOnIntegration: false`.
 *
 * Everything it needs from the world is handed in -- `readIntegration`, `mergeOnto`, `push`, `log` -- so
 * the attempts are rehearsed without a remote (`test/tools/promotion-number.test.mjs`), and nothing here
 * decides whether a promotion may publish.
 */

import { spawnSync } from './child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { dropOldPromotionRecords } from './promotion-retention.mjs'

/** How many times the records are merged and pushed before the landing is left to the merge seat. */
export const RECORD_LANDING_ATTEMPTS = 5

/** `5 attempts`, `1 attempt`: the count as a sentence, so the log line reads as words. */
function tried(count) {
    return count === 1 ? '1 attempt' : `${count} attempts`
}

/** The last few lines a git command printed, as the one line the log keeps. */
function lastLines(said) {
    const lines = String(said ?? '')
        .trim()
        .split(/\r?\n/)
        .filter(Boolean)
    return lines.length ? lines.slice(-3).join(' / ') : ''
}

/** The per-case times of a reading: a file whose name says it is durations, wherever it sits. */
const DURATIONS_FILE = /-durations\.tsv$/

/** Run git in `cwd` and answer what it printed; a failure is a value when `allowFailure`. */
function git(cwd, args, allowFailure = false) {
    const run = spawnSync('git', ['-C', cwd, ...args], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
    if (run.status !== 0 && !allowFailure) {
        throw new Error(`git ${args.join(' ')} exited ${run.status}: ${(run.stderr || run.error?.message || '').trim()}`)
    }
    return run.status === 0 ? String(run.stdout ?? '').trim() : ''
}

/**
 * The records-only merge for `integration`: a merge whose first parent is `on` and whose second
 * parent is `recordCommit`, carrying the record and the red list and nothing else.
 *
 * `--no-ff` is not decoration: merging the record commit onto `on` would otherwise be a
 * fast-forward, and a fast-forward is not an arrival the push hook takes.
 *
 * The merge takes the record and the red list and no per-case times: a `-durations.tsv` the merge
 * would add is taken out of the merged tree before the commit is made, so the table stays where
 * `durationsOn`/`durationsTextOf` read it (`git show <branch>:<path>`) and never enters the tree.
 * Anything else the merge would add is refused, and the refusal is a value: a records landing that
 * brings a change the build reads is not the arrival the hook asks for -- that arrival needs a
 * build record and belongs to the merge seat.
 *
 * Renames are not looked for. A record branch drops the oldest records and adds its own, and so does
 * the tip it lands on: two records are alike enough that git would read each side as renaming the
 * same old file to a different name, and refuse a merge in which no file is changed twice.
 *
 * The retention rule is applied to the merged tree as well: each side kept its own newest records, so
 * together they hold more than the rule keeps, and the cap on internal files would refuse the push.
 *
 * Answers `{ sha }` or `{ said }` -- the git lines that refused the merge -- so a refused merge and
 * a made one are told apart by the caller.
 */
export function mergeRecordsOntoTip({ tree, on, recordCommit, recordBranch, reports = 'internal/reports' }) {
    git(tree, ['checkout', '--quiet', '--detach', on])
    const merge = spawnSync(
        'git',
        ['-C', tree, '-c', 'commit.gpgsign=false', 'merge', '--no-ff', '--no-commit', '-X', 'no-renames', recordCommit],
        { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 },
    )
    if (merge.status !== 0) {
        git(tree, ['merge', '--abort'], true)
        // A conflict is named on stdout; stderr is empty for it.
        return { said: [merge.stderr, merge.stdout, merge.error?.message].map((one) => (one || '').trim()).filter(Boolean).join('\n') }
    }
    if (!git(tree, ['rev-parse', '--verify', '--quiet', 'MERGE_HEAD'], true)) {
        // Nothing to join: the tip already holds the record commit, so there is no merge to make and
        // the commit that answered would not be one (its first parent would be the tip itself).
        git(tree, ['merge', '--abort'], true)
        return { said: `${on.slice(0, 12)} already carries ${recordCommit.slice(0, 12)}: there is no records-only merge to make` }
    }
    const added = git(tree, ['diff', '--cached', '--name-only', '--diff-filter=A']).split('\n').filter(Boolean)
    const outside = added.filter((file) => !file.startsWith(`${reports}/`))
    if (outside.length > 0) {
        git(tree, ['merge', '--abort'], true)
        const named = outside.slice(0, 3).join(', ') + (outside.length > 3 ? ', ...' : '')
        return { said: `the merge would add ${outside.length} path(s) outside ${reports}/: ${named} -- a records landing carries the record and the red list only` }
    }
    const durations = added.filter((file) => DURATIONS_FILE.test(file))
    if (durations.length > 0) {
        // Out of the index and out of the checkout: a file git keeps in the tree but leaves on disk is
        // a file the next `git status` calls untracked, and the tree a publish pushes is read clean.
        git(tree, ['rm', '--quiet', '--cached', '--', ...durations])
        for (const file of durations) fs.rmSync(path.join(tree, file), { force: true })
    }
    dropOldPromotionRecords(path.join(tree, reports))
    git(tree, ['add', '-u', '--', reports])
    git(tree, ['-c', 'commit.gpgsign=false', 'commit', '--quiet', '-m', `Merge ${recordBranch} into integration`])
    return { sha: git(tree, ['rev-parse', 'HEAD']) }
}

/**
 * Lands the records, retrying while `integration` moves under the push.
 *
 * `readIntegration()` fetches and answers `{ tip, carries }` -- the remote tip to merge on and whether it
 * already carries the measured commit -- or null when it cannot be read. `mergeOnto(tip)` makes the
 * records-only merge on that tip and answers `{ sha }`, or `{ said }` when the merge itself failed.
 * `push(sha)` answers `{ code, error, said }` as the push left it. `log(line)` takes the lines, so the
 * worker log says what the attempts did.
 *
 * Answers `{ landed, merged, attempts }`: `merged` is the commit that reached `integration`, and on a
 * first-attempt success `attempts` is 1 and the success line is the one the docs quote, unchanged.
 */
export async function landRecords({
    recordBranch,
    promotion,
    remote,
    measuredTip,
    readIntegration,
    mergeOnto,
    push,
    log,
    attempts = RECORD_LANDING_ATTEMPTS,
}) {
    let said = ''
    for (let attempt = 1; attempt <= attempts; attempt += 1) {
        const remoteTip = await readIntegration()
        if (!remoteTip) {
            said = `${remote}/integration could not be read after the fetch`
            log(`[publish] attempt ${attempt} of ${attempts}: the records of promotion ${promotion} were not merged: ${said}`)
            continue
        }
        const on = remoteTip.tip
        if (remoteTip.carries === false) {
            said =
                `${on.slice(0, 12)} does not carry ${measuredTip.slice(0, 12)}: the promotion itself has not landed, ` +
                `so a merge on this tip would bring it in`
            log(`[publish] attempt ${attempt} of ${attempts}: the records of promotion ${promotion} were not merged onto ${on.slice(0, 12)}: ${said}`)
            continue
        }
        const merged = await mergeOnto(on)
        if (!merged || !merged.sha) {
            said = lastLines(merged?.said) || `the records could not be merged onto ${on.slice(0, 12)}`
            log(`[publish] attempt ${attempt} of ${attempts}: the records of promotion ${promotion} were not merged onto ${on.slice(0, 12)}: ${said}`)
            continue
        }
        const result = await push(merged.sha)
        if (!result.error && result.code === 0) {
            if (attempt > 1) {
                log(
                    `[publish] landing the records of promotion ${promotion} took ${tried(attempt)}: ` +
                        `${remote}/integration moved between the merge and the push`,
                )
            }
            log(`[publish] the records of promotion ${promotion} landed on integration as ${merged.sha.slice(0, 12)}`)
            return { landed: true, merged: merged.sha, attempts: attempt }
        }
        said =
            lastLines(result.said) ||
            (result.error ? `the push could not run: ${result.error.message}` : `the push exited ${result.code}`)
        log(
            `[publish] attempt ${attempt} of ${attempts}: the records of promotion ${promotion} ` +
                `did not land on ${on.slice(0, 12)}: ${said}`,
        )
    }
    log(
        `[publish] the records of promotion ${promotion} were not landed after ${tried(attempts)}: ${said || 'no reason was printed'}; ` +
            `the record branch ${recordBranch} is standing -- land it on integration as a records-only merge by hand ` +
            `(recordOnIntegration is false)`,
    )
    return { landed: false, attempts }
}