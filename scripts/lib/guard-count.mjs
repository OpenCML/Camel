// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `guard-count:` line a guard script prints and the reader that takes the number back.
 *
 * A guard says how much debt its rule finds on one line -- `guard-count: <name> <n>` -- and
 * `scripts/guards.mjs` reads that line, compares the number with the recorded baseline and with a
 * cap, and refuses growth. The line is a wire format: the reader matches it exactly, so a guard that
 * wrote its own spacing or its own wording would read as a guard that says nothing, and a guard that
 * says nothing is a failure rather than a zero. Writers call `printGuardCount`; the reader calls
 * `parseGuardCount`; `guardCountLine` is the same line for a guard that has to build it inside a
 * larger report.
 *
 * `key` names the field: a reading that is not the whole tree's number carries its own field
 * (`guard-count-changed:` for the part a change reaches), and the format of the line does not change
 * with it.
 *
 * One line under this prefix is not a count: `guard-count: check-doc-pass-forms unread` says a reading
 * could not be taken, so that guard builds it itself and `parseGuardCount` takes no number from it.
 */

/** One `guard-count:` line, without its newline. */
export function guardCountLine(name, count, key = 'guard-count') {
    return `${key}: ${name} ${count}`
}

/** Print that line: the last line of a guard's output, and the one its reader takes the number from. */
export function printGuardCount(name, count, key = 'guard-count') {
    console.log(guardCountLine(name, count, key))
}

/** The number on a `guard-count: <name> <n>` line of `output`, or null. */
export function parseGuardCount(name, output, key = 'guard-count') {
    const match = new RegExp(`^${key}: ${name} (\\d+)\\s*$`, 'm').exec(output)
    return match ? Number(match[1]) : null
}
/**
 * Whether a rise of guard `name` from `from` to `to` is one a ruling decided: the baseline file's
 * `_raised` list names it with the same two numbers and the decision that allowed it. A baseline only
 * falls by a batch; a rise is a decision with a reason and a page, and this list is that page -- a
 * guard whose rules changed counts edges the old rules could not see, and the batch that brings the
 * new rules brings the entry. The numbers must match exactly, so an entry never lets a later rise
 * through.
 */
export function raisedByRuling(baseline, name, from, to) {
    const raised = Array.isArray(baseline?._raised) ? baseline._raised : []
    return raised.some(
        (one) => one && one.guard === name && one.from === from && one.to === to && typeof one.ruling === 'string' && one.ruling.length > 0,
    )
}
