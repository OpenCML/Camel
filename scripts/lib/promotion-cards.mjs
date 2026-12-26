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
 * Where a card is written: one place, the card table the reports directory holds
 * (`<date>-promotion-reds-cards.tsv`), three columns -- `plan`, `entry` and `item` -- read from the tip
 * the reading measures. The promotion and the review plugin read that table and nothing else, so a card
 * is one statement about one case, and a promotion cannot be excused by something only one of them can
 * see: a claim that should outlive one reading is a row there.
 */

import { caseOf } from './case-name-parts.mjs'

/**
 * Why a red case is red, copied out of the two cells the run wrote for it and decided nowhere else.
 *
 * The runner decides this where the verdict is made: its margin rule knows when its own sentence is
 * the failure, and it knows when it ended the child itself rather than the signal the platform
 * reports for that kill. The row carries the answer (`red_reason`, one word out of a closed set) and
 * the first failure line verbatim (`first_failure`). This function adds no judgement to either: it
 * copies the run's word into the class cell and the run's sentence into the evidence cell.
 *
 * The rule is the runner's, and a reader of its record takes the answer: working the class out again
 * from the fields of the row would be a second copy of the runner's rules, and would name one red
 * differently in two readers.
 *
 * A record written before those cells existed has neither, and is said to have neither rather than
 * guessed at: `not-recorded`, with the reason in words. Recomputing would be that second copy again,
 * on a row whose run may have used a rule this file no longer knows.
 */
export function redClass(row) {
    if (row && typeof row.red_reason === 'string' && row.red_reason !== '') {
        const sentence = typeof row.first_failure === 'string' && row.first_failure !== '' ? row.first_failure : null
        return { cls: oneCell(row.red_reason), evidence: sentence === null ? `status=${row.status}` : oneCell(sentence) }
    }
    return { cls: 'not-recorded', evidence: 'the record predates the reason column' }
}

/**
 * A text as one cell of a tab-separated line: a backslash, a tab and a line break are written as
 * `\\`, `\t` and `\n`, so the run's sentence is kept whole and reversibly, and a failure line that
 * quotes output across lines cannot split the row it is the evidence of.
 */
export function oneCell(text) {
    return String(text).replace(/\\/g, '\\\\').replace(/\t/g, '\\t').replace(/\r?\n/g, '\\n')
}

/** The name of the table that maps a case to the card that owns it. */
export const CARD_TABLE_NAME = /^\d{4}-\d{2}-\d{2}-promotion-reds-cards\.tsv$/

/**
 * The rows of a card table: `plan`, `entry`, `item`, tab separated, `#` lines skipped. A row that
 * cannot be read is refused by name rather than dropped: a card nobody can read is a card the
 * promotion would silently not apply.
 *
 * A red that is on integration and must be fixed before the next promotion is a row of its own kind,
 *
 *   # blocks<TAB>plan<TAB>entry<TAB>item
 *
 * given back as `blocks`. It is a `#` line, so it answers for nothing in a promotion, which still
 * refuses the red; it tells a branch read on that integration which of its reds the branch did not
 * bring, by name, so that no reader sorts them by resemblance.
 */
export function parseCardTable(text) {
    const rows = []
    const blocks = []
    const refused = []
    for (const [index, raw] of String(text ?? '').split('\n').entries()) {
        const line = raw.replace(/\s+$/, '')
        const cells = line.split('\t').map((cell) => cell.trim())
        if (cells[0] === '# blocks') {
            const [, plan, entry, item] = cells
            if (cells.length === 4 && plan && entry && item) blocks.push({ plan, entry, item })
            else refused.push(`line ${index + 1}: a blocking red is four filled columns (# blocks, plan, entry, item)`)
            continue
        }
        if (!line.trim() || line.trimStart().startsWith('#')) continue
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
    return { rows, blocks, refused }
}

/**
 * `rows` of card statements (`plan`, `entry`, `item`) as the map the comparison asks: the case the
 * card owns (`plan/entry`, the entry itself -- a statement that names a copy is read as its case)
 * to the item. The first statement for a case wins, so the rows are read in the order the table
 * lists them.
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
/**
 * `rows` split into the statements that still answer for a red (`standing`) and the ones that are
 * used up (`spent`).
 *
 * A statement answers for the red it was written about. Once a published promotion read every copy of
 * that case and found none red, the defect it named is gone from the baseline, and a case that turns
 * red again is a new red with a new cause: letting the old row answer for it would hide every later
 * regression of the case. A row is therefore spent when the baseline's red table (`baselineReds`,
 * `<plan>\t<test>` keys) holds no copy of its case and the same statement was already in the card
 * table at the baseline's tip (`rowsAtBaseline`). A row written since then speaks of a later red and
 * stands. With no table at the baseline to read, every row stands.
 */
export function standingCards(rows, { baselineReds, rowsAtBaseline, isBackEnd }) {
    if (!rowsAtBaseline) return { standing: [...rows], spent: [] }
    const redCases = new Set()
    for (const key of baselineReds ?? []) {
        const cut = key.indexOf('\t')
        if (cut > 0) redCases.add(caseOf(key.slice(0, cut), key.slice(cut + 1), isBackEnd))
    }
    const statement = (row) => `${caseOf(row.plan, row.entry, isBackEnd)}\t${row.item}`
    const written = new Set(rowsAtBaseline.map(statement))
    const standing = []
    const spent = []
    for (const row of rows) {
        const used = !redCases.has(caseOf(row.plan, row.entry, isBackEnd)) && written.has(statement(row))
        ;(used ? spent : standing).push(row)
    }
    return { standing, spent }
}

/**
 * The newest card table among the files of `reports` at `rev`, read and parsed. `runGit(args)` runs
 * git in the repository and returns its stdout, or null when the command failed. The answer says how
 * far the read got, so each caller can word its own refusal: `no-reports` (the directory is not in
 * that tree), `no-table` (it holds no card table), `no-text` (the newest one did not come back) or
 * `ok`, with `file`, `rows`, `blocks` and the `refused` lines of the parse.
 */
export function cardTableOn(runGit, rev, reports) {
    const listing = runGit(['ls-tree', '--name-only', `${rev}:${reports}`])
    if (!listing) return { status: 'no-reports' }
    const files = listing
        .split('\n')
        .map((line) => line.trim())
        .filter((line) => CARD_TABLE_NAME.test(line))
        .sort()
    if (files.length === 0) return { status: 'no-table' }
    const file = files[files.length - 1]
    const text = runGit(['show', `${rev}:${reports}/${file}`])
    if (!text) return { status: 'no-text', file }
    return { status: 'ok', file, ...parseCardTable(text) }
}

/**
 * The rows of a card table that name a plan which does not write their entry, while another plan does:
 * such a row answers for no red, and nothing says so until a whole layer has been read. `found` is what
 * `git grep` answers for the `id` and `name` lines of the plans of one commit, one
 * `<rev>:<path>:<line>` each. Entries a plan generates are written in no file, so a row whose entry no
 * plan writes is left to the reading; only a row another plan contradicts is named, with that plan.
 */
export function misplacedCards(rows, found, isBackEnd) {
    const idOf = new Map()
    const plansOf = new Map()
    for (const line of String(found ?? '').split('\n')) {
        const at = line.match(/([^/:]+)\.plan\.toml:(id|name)\s*=\s*["'](.*)["']/)
        if (!at) continue
        const file = line.slice(0, at.index + at[1].length)
        if (!idOf.has(file)) idOf.set(file, at[1])
        if (at[2] === 'id') idOf.set(file, at[3])
        else plansOf.set(at[3], [...(plansOf.get(at[3]) ?? []), file])
    }
    const wrong = []
    for (const { plan, entry, item } of rows) {
        const bare = caseOf(plan, entry, isBackEnd).slice(plan.length + 1)
        const plans = [...new Set((plansOf.get(entry) ?? plansOf.get(bare) ?? []).map((file) => idOf.get(file)))]
        if (plans.length > 0 && !plans.includes(plan)) wrong.push({ plan, entry, item, plans })
    }
    return wrong
}
