// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The card that owns a red, and the case it owns it for.
 *
 * A case measured over several back ends is one case per back end: the runner names the copies
 * `<plan id>/<entry>.<back end>` (`expandBackends` in test/tools/run-tests.mjs). A defect makes every
 * copy red, and the card that owns it owns it once, for the case -- so a promotion that judged the
 * copies one by one would count one card as several new reds, and every copy the previous reading did
 * not hold would refuse the promotion. The card says which case it answers for; the copies of that
 * case are answered by it (`caseOf` splits the name with the runner's own vocabulary, never at the
 * last dot).
 *
 * Where a card is written: a `--reds` registration names the red it registers with the item that owns
 * it (`item`), and the promotion record keeps those registrations (`accepted_tip_reds`), so a card can
 * be read back from the previous promotion. The card table the reports directory holds
 * (`<date>-promotion-reds-cards.tsv`) names a card for a case no registration covers: three columns,
 * `plan`, `entry` and `item`. A registration is the nearer statement -- it was checked when the job
 * started -- so it wins over the table.
 */

import { caseOf } from './case-name-parts.mjs'

/** The name of the table that maps a case to the card that owns it. */
export const CARD_TABLE_NAME = /^\d{4}-\d{2}-\d{2}-promotion-reds-cards\.tsv$/

/**
 * The rows of a card table: `plan`, `entry`, `item`, tab separated, `#` lines skipped. A row that
 * cannot be read is refused by name rather than dropped: a card nobody can read is a card the
 * promotion would silently not apply.
 */
export function parseCardTable(text) {
    const rows = []
    const refused = []
    for (const [index, raw] of String(text ?? '').split('\n').entries()) {
        const line = raw.replace(/\s+$/, '')
        if (!line.trim() || line.trimStart().startsWith('#')) continue
        const cells = line.split('\t').map((cell) => cell.trim())
        if (cells.length < 3) {
            refused.push(`line ${index + 1}: needs 3 columns (plan, entry, item), got ${cells.length}`)
            continue
        }
        const [plan, entry, item] = cells
        const blank = [plan, entry, item].filter((cell) => !cell)
        if (blank.length) {
            refused.push(`line ${index + 1}: ${blank.length === 1 ? 'a column is' : 'columns are'} empty (plan, entry, item)`)
            continue
        }
        rows.push({ plan, entry, item })
    }
    return { rows, refused }
}

/**
 * `rows` of card statements (`plan`, `entry`, `item`) as the map the comparison asks: the case the
 * card owns (`plan/entry`, the entry itself -- a statement that names a copy is read as its case)
 * to the item. The first statement for a case wins, so a caller that puts the nearer statement first
 * (the job's own registration, then the previous record, then the table) is read that way.
 */
export function cardsByCase(rows, isBackEnd) {
    const map = new Map()
    for (const row of rows ?? []) {
        const plan = String(row?.plan ?? '').trim()
        const entry = String(row?.entry ?? row?.test ?? '').trim()
        const item = String(row?.item ?? '').trim()
        if (!plan || !entry || !item) continue
        const key = caseOf(plan, entry, isBackEnd)
        if (!map.has(key)) map.set(key, item)
    }
    return map
}

/**
 * `keys` (`<plan>\t<test>` as the comparison spells a red) split by the cards that own them: the ones
 * a card answers for come back as `knownByCard` with that card, the rest as `newReds`. A key whose case
 * carries no card stays new -- the widening is to the case a card names, never to a whole plan.
 */
export function knownByCardOf(keys, cardOfCase, isBackEnd) {
    const newReds = []
    const knownByCard = []
    for (const key of keys) {
        const cut = key.indexOf('\t')
        const card = cut < 0 ? undefined : cardOfCase.get(caseOf(key.slice(0, cut), key.slice(cut + 1), isBackEnd))
        if (card === undefined) newReds.push(key)
        else knownByCard.push({ case: key.replace('\t', ' '), card })
    }
    return { newReds, knownByCard }
}