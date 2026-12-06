// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The two names a case has, for the readings that compare one against another.
 *
 * A case the plan runner measures is named `<plan id>/<entry name>`, and an entry that runs over
 * several back ends is one case per back end, named `<plan id>/<entry name>.<back end>`
 * (`expandBackends` in test/tools/run-tests.mjs: `${test.name}.${backend}`). The tables that record
 * where an entry went hold the entry alone -- `test/selection/moved-entries.json` keeps
 * `<plan id>/<entry name>` -- so a reading that asks the table for a measured case's whole name asks
 * with the back end still attached and the answer is always "not there".
 *
 * Splitting that name must not guess at the last dot: an entry name has dots of its own
 * (`editview.block_type_not_a_function`), and the plan id has one too (`probe.editview`). The name is
 * split where the runner put the back end, and whether a suffix is a back end is asked of the runner's
 * own vocabulary -- the `run_<name>` keys of test/vars.toml (`isBackEndName`) -- so a suffix that
 * happens to be a word after a dot is not read as a back end.
 */

/**
 * `name` as the table spells it: the two-part name without the back end, and the back end that was
 * taken off (`null` when the name carries none). `isBackEnd` is the tree's vocabulary predicate.
 */
export function splitCaseName(name, isBackEnd) {
    const slash = name.indexOf('/')
    if (slash < 0) return { entry: name, backEnd: null }
    const dot = name.lastIndexOf('.')
    if (dot <= slash) return { entry: name, backEnd: null }
    const backEnd = name.slice(dot + 1)
    if (!backEnd || !isBackEnd(backEnd)) return { entry: name, backEnd: null }
    return { entry: name.slice(0, dot), backEnd }
}

/**
 * The case a measured `plan`/`test` pair is a copy of, as the tables spell it: `<plan>/<entry>` with the
 * back end taken off. A copy carries its case's card: one defect recorded per back end would be the
 * same defect counted once per back end, and a promotion that judged it so would refuse a red it has
 * already answered for.
 */
export function caseOf(plan, test, isBackEnd) {
    return splitCaseName(`${String(plan)}/${String(test)}`, isBackEnd).entry
}

/**
 * Where the moved-entries table says `name` went, or `undefined`. The table is asked for the whole
 * name first (an entry with no back ends is recorded with the name it runs under), then for the
 * two-part name, and a hit there gets its back end put back: the entry moved, the copies of it did
 * not change their back ends.
 */
export function movedTarget(moved, name, isBackEnd) {
    const exact = moved.get(name)
    if (exact) return exact
    const { entry, backEnd } = splitCaseName(name, isBackEnd)
    if (!backEnd) return undefined
    const to = moved.get(entry)
    return to ? `${to}.${backEnd}` : undefined
}