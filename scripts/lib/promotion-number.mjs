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
 * Two more answers are read, and the largest wins, because a number must never be taken twice:
 *
 *   * the `record/promotion-<n>-<tip>` branches the remote carries for the tip develop is at. Those
 *     were written in the same step as their promotion, so they are the numbers published before this
 *     rule existed, and the tag continues that history rather than restarting it;
 *   * the reports directory of the measured tip, which is what a checkout carrying neither of the two
 *     counts from, rather than counting from zero.
 *
 * Nothing here decides whether a promotion may publish; it answers one question -- which number -- and
 * says where the answer came from, so the log names the three sources it weighed.
 */

/// `refs/tags/promotion/<n>` -> n; null for any other ref.
export function tagNumber(ref) {
    const match = /^refs\/tags\/promotion\/(\d+)$/.exec(String(ref).trim())
    return match ? Number(match[1]) : null
}

/// `refs/remotes/<remote>/record/promotion-<n>-<tip>` -> { n, tip }; null for any other ref.
export function recordBranchNumber(ref) {
    const match = /^refs\/remotes\/[^/]+\/record\/promotion-(\d+)-([0-9a-f]{7,40})$/.exec(String(ref).trim())
    return match ? { n: Number(match[1]), tip: match[2] } : null
}

function highest(numbers) {
    return numbers.length ? Math.max(...numbers) : 0
}

/**
 * The number the next promotion takes, and the three readings it was taken from.
 *
 * `read(args)` returns what one git command printed, or an empty string when it could not answer: an
 * unreadable list is not an empty one, but a promotion that cannot read a tag must still be able to
 * count from the reports directory, and the answer says which sources were empty.
 */
export function nextPromotionNumber({ read, remote, develop, tables = 0 }) {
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
    // The tip develop is at is the last commit a promotion published, and a record branch names the tip
    // it measured: only the branches naming that tip are the numbers this develop has already taken.
    // Another tip's record is a number taken elsewhere and is counted by its own tag (or by the reports
    // directory of that line), not here.
    const developTip = listed(['rev-parse', '--verify', '--quiet', `${remote}/${develop}^{commit}`]).trim()
    const recordNumbers = listed(['for-each-ref', '--format=%(refname)', `refs/remotes/${remote}/record/`])
        .split('\n')
        .map(recordBranchNumber)
        .filter((one) => one !== null && developTip !== '' && one.tip === developTip.slice(0, one.tip.length))
        .map((one) => one.n)
    const from = { tags: highest(tagNumbers), records: highest(recordNumbers), tables: Number(tables) || 0 }
    const number = highest([from.tags, from.records, from.tables]) + 1
    const source = from.tags >= from.records && from.tags >= from.tables ? 'tags' : from.records >= from.tables ? 'records' : 'tables'
    return { number, source, from }
}