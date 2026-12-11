// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a promotion's reading is compared with, and by which layers.
 *
 * A promotion compares its reading with the promotion immediately before it: a case red in both is a
 * known red, a case green in the earlier one and red in this one is new, and a case red there and green
 * here is fixed. That holds while both readings hold the same layer.
 *
 * They do not always. A layer run is a selection (`--tier fast` or `--tier fast,slow`), and one run
 * may hold more layers than the one before it -- the reading of a merge holds both, the layer run
 * before it may have held the fast layer alone. Comparing the two as they stand calls every case of
 * the extra layer new: nothing was measured to make it red, the earlier table simply never had a row
 * for it. So the comparison is made over the layers both readings hold (`kept`), and a red in a layer
 * this reading adds is a first reading of that layer (`added`): it is counted and named apart, neither
 * known nor new.
 *
 * A reading that drops a layer is still refused. The cases of the dropped layer are absent from this
 * reading while their names are in the earlier table, so every one of them would read as fixed without
 * anything having been measured -- a promotion is not where "fixed" is invented.
 */

/**
 * The layer labels a tier string names: `fast,slow` names the fast layer and the slow one. The order
 * and the case of the words say nothing, so they are folded into one key.
 */
export function layersOf(tier) {
    return new Set(
        String(tier || '')
            .split(',')
            .map((one) => one.trim().toLowerCase())
            .filter(Boolean),
    )
}

/**
 * Whether a reading of `readTier` can be compared with promotion `previous`, and with which layers.
 *
 * `refusal` is a sentence naming what cannot be compared, or null when the reading may go on. `added`
 * holds the layers this reading holds and the earlier one did not; `kept` the layers both hold and the
 * comparison is made over.
 */
export function layerChange(previous, readTier) {
    const was = layersOf(previous?.tier)
    const now = layersOf(readTier)
    const kept = [...now].filter((one) => was.has(one))
    const added = [...now].filter((one) => !was.has(one))
    const dropped = [...was].filter((one) => !now.has(one))
    const refusal =
        dropped.length === 0
            ? null
            : `this reading measured the ${readTier} tier and promotion ${previous.n} the ${previous.tier} tier; ` +
              `the ${dropped.join(', ')} layer it held is not measured by this one, and every case of it would read as fixed ` +
              'without anything having been measured'
    return { refusal, kept, added }
}

/**
 * The reds of a reading, split against the earlier promotion and the layers this reading adds.
 *
 * `known` is the earlier promotion's red table; a red in it is known. A red outside it whose case
 * belongs to a layer this reading adds (`added`, as `tierOfCase` places the case) was never read
 * before: it is a first reading of that layer. Every other red outside the table is new -- the case was
 * in a layer the earlier reading held and it did not find it red.
 *
 * `tierOfCase` answers which layer a case belongs to now (null when the plan tree no longer has it). A
 * case it cannot place is not called a first reading: a red this cannot be placed in a layer the
 * earlier reading held is judged as new, because a defect must be named rather than excused.
 *
 * The gpu observation is not read here. Its reds are the cases of a second plan run, judged by the run's
 * own gate (`camel-remote.ps1`) against `internal/tools/gpu-plans.exceptions.txt`, which is where a gpu
 * red is known or news. Judging them here as well would be a second place where one red is decided.
 */
export function judgeReading(rows, { known, added, tierOfCase }) {
    const red = new Set()
    for (const row of rows) if (row.red !== false) red.add(`${String(row.plan)}\t${String(row.test)}`)
    const addedLayers = layersOf([...added].join(','))
    const firstRead = []
    const newReds = []
    for (const key of [...red].sort()) {
        if (known.has(key)) continue
        const tier = addedLayers.size > 0 ? tierOfCase(key) : null
        if (tier && addedLayers.has(String(tier).toLowerCase())) firstRead.push(key)
        else newReds.push(key)
    }
    return { red, newReds, firstRead }
}

/**
 * The reds of the earlier promotion, split by what this reading did with their copy.
 *
 * A red of the earlier table is `vanished` when this reading read the same copy (the same plan and
 * the same case name, which carries its back end) and it is not red. A copy this reading did not read
 * -- another back end than the one it was asked for, a case it skipped, a case it does not hold -- says
 * nothing about the red, so it is `unread`: named, counted, and kept out of `vanished`.
 *
 * A copy the reading read and found `notcomparable` is neither: the case was read (so it did not go
 * unread) and the reading said nothing about it either way (so it did not vanish). That is
 * `unjudgeable`, named so a red of the baseline cannot leave the table by becoming a third state --
 * a reading that looks like a fixed red and is not one. It is not a new red either: nothing this
 * promotion did made the case anything.
 *
 * `rows` are the reading's rows and `red` the set of keys it judged red.
 */
export function splitBaselineReds(baseline, red, rows) {
    const read = new Set()
    const third = new Set()
    for (const row of rows) {
        if (row.status === 'skip') continue
        const key = `${String(row.plan)}\t${String(row.test)}`
        read.add(key)
        if (row.status === 'notcomparable') third.add(key)
    }
    const vanished = []
    const unread = []
    const unjudgeable = []
    for (const key of [...baseline].sort()) {
        if (red.has(key)) continue
        if (third.has(key)) unjudgeable.push(key)
        else if (read.has(key)) vanished.push(key)
        else unread.push(key)
    }
    return { vanished, unread, unjudgeable }
}
