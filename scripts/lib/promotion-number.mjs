// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The number the next promotion takes.
 *
 * A promotion's number used to be "the highest promotion table in the reports directory of the measured
 * tip, plus one". A promotion's records are committed *above* the tip they name -- a commit cannot
 * contain a file that names its own sha -- so they reach `integration` after the promotion and not with
 * it: two promotions of the same tip read the same table and both took 120.
 *
 * The number is a fact about `develop`, which moves only when a promotion publishes. So it is read from
 * develop's own history: every publish writes `refs/tags/promotion/<n>` on the commit it publishes, and
 * the next promotion takes that number plus one. `--merged <remote>/<develop>` is the point of the read:
 * a tag on a commit develop does not carry is not a number develop took.
 *
 * The reports directory of the measured tip is read too, and the larger of the two wins, but it is the
 * last resort: it answers when the checkout carries no tag -- a shallow clone, or a history from before
 * the tags existed -- and counting from zero there would take a number the first promotion already used.
 *
 * A promotion that has been judged and not published holds its number too. Its tag is written only when
 * it publishes, so a promotion judged between the two would read the same last tag, take the same
 * number, and write its records over the other's. The caller passes the highest number its other jobs
 * hold; a job that never publishes leaves a gap, and a gap names nothing twice.
 *
 * Nothing here decides whether a promotion may publish; it answers one question -- which number -- and
 * says which reading answered, so the job log names it.
 */

/// `refs/tags/promotion/<n>` -> n; null for any other ref.
export function tagNumber(ref) {
    const match = /^refs\/tags\/promotion\/(\d+)$/.exec(String(ref).trim())
    return match ? Number(match[1]) : null
}

function highest(numbers) {
    return numbers.length ? Math.max(...numbers) : 0
}

/**
 * The number the next promotion takes, and the readings it was taken from.
 *
 * `read(args)` returns what one git command printed, or an empty string when it could not answer: an
 * unreadable list is not an empty one, but a promotion that cannot read a tag must still be able to
 * count from the reports directory, and the answer says which reading answered.
 */
export function nextPromotionNumber({ read, remote, develop, tables = 0, jobs = 0 }) {
    const listed = (args) => {
        try {
            return String(read(args) ?? '')
        } catch {
            return ''
        }
    }
    const tagNumbers = listed(['for-each-ref', '--merged', `${remote}/${develop}`, '--format=%(refname)', 'refs/tags/promotion/'])
        .split('\n')
        .map(tagNumber)
        .filter((one) => one !== null)
    const from = { tags: highest(tagNumbers), tables: Number(tables) || 0, jobs: Number(jobs) || 0 }
    const number = highest([from.tags, from.tables, from.jobs]) + 1
    const source = from.jobs > Math.max(from.tags, from.tables) ? 'jobs' : from.tags >= from.tables ? 'tags' : 'tables'
    return { number, source, from }
}