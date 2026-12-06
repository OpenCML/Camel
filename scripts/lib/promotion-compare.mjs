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
 * `firstReadPlan` names a plan whose rows the earlier record could not carry at all, and it is the one
 * exception to that rule. The gpu observation is such a plan: its reds are the cases of a second plan
 * run, and until the tooling wrote one row per case, the only row it wrote was named after the layer
 * itself -- so every case of it is absent from the earlier record, and comparing them as they stand
 * would call a whole layer new on the first promotion after they became nameable. A red of that plan is
 * therefore a first reading when the earlier record holds none of it: nothing was measured to make it
 * red, the record simply could not say its name. Once a record carries them, they compare by name like
 * everything else, and the first case that is not in it is new.
 */
export function judgeReading(rows, { known, added, tierOfCase, firstReadPlan = null }) {
    const red = new Set()
    for (const row of rows) if (row.red !== false) red.add(`${String(row.plan)}\t${String(row.test)}`)
    const addedLayers = layersOf([...added].join(','))
    const firstReadWhen = firstReadPlan ? String(firstReadPlan) : null
    const firstRead = []
    const newReds = []
    for (const key of [...red].sort()) {
        if (known.has(key)) continue
        if (firstReadWhen && key.split('\t')[0] === firstReadWhen) {
            firstRead.push(key)
            continue
        }
        const tier = addedLayers.size > 0 ? tierOfCase(key) : null
        if (tier && addedLayers.has(String(tier).toLowerCase())) firstRead.push(key)
        else newReds.push(key)
    }
    return { red, newReds, firstRead }
}

/**
 * The gpu observation's reds, read from a summary's own record as red rows: one per case, keyed by
 * case name, exactly as the writer put them in `reading_record.reds`. The gpu observation is a second
 * plan run and its reds are not in `test_timings`, so a reader that compares reds with a table has to
 * take them from the record; the row shape is `{ plan: 'gpu', test: <case>, plan_path: null }`, and a
 * record written by an older tooling has none of them.
 */
export function gpuRedsOf(readingRecord) {
    const reds = Array.isArray(readingRecord?.reds) ? readingRecord.reds : []
    return reds
        .filter((row) => row && String(row.plan) === 'gpu' && row.test)
        .map((row) => ({ plan: 'gpu', test: String(row.test), red: true }))
}

/**
 * Whether an earlier red table held any row of a plan. A table that holds none of them could not have
 * named them (the tooling wrote one row for the whole layer), which is what makes the first appearance
 * of a name a first reading rather than news.
 */
export function tableHasPlan(names, plan) {
    const prefix = `${String(plan)}\t`
    for (const key of names || []) if (String(key).startsWith(prefix)) return true
    return false
}
