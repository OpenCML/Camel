// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The evidence a merge reading is judged by, from the tables and the readings it is given.
 *
 * `splitReds` is the three-way judgement: a red the evidence lists is known, a red whose plan the
 * evidence's range covers and does not name is new, and a red in a plan no reading read is set apart
 * as a gap rather than called new -- a merge is not where a case no reading covered is judged. The
 * records this used to be exercised through -- a `.lane` file per commit, holding `plans=` and one
 * `red=` line per case -- are gone: the record of a reading has one producer now
 * (`scripts/lib/read-record.mjs`), it keeps the summary beside it, and the merge no longer judges a
 * batch by a lane's own reading.
 *
 * Two things here are easy to get wrong and are what these checks pin: the paths a record keeps are
 * the build host's (`/home/<user>/<root>/<seat>/test/plans/...`), so they have to be cut back to the
 * tree's own shape before a plan can be found by them; and a reading taken on a dirty checkout is not
 * a reading of that commit, so it may not excuse a red or claim a plan.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import {
    cardsTable,
    environmentWindows,
    environmentWindowsAt,
    newestPromotionTable,
    parseCardsTable,
    parseEnvironmentWindows,
    parseRedTable,
    planPathOf,
    splitReds,
    unmeasuredSection,
    verdictOf,
} from '../../scripts/lib/known-reds.mjs'
import { formatReadRecord, measuredAtOf } from '../../scripts/lib/read-record.mjs'
import { parseCardTable } from '../../scripts/lib/promotion-cards.mjs'
import { mergeReadingKnownCounts, newRedLines } from './run-tests.mjs'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
/** The rows of a red table as plan and case, skipping its `#` lines. */
const rowsOfTable = (text) =>
    String(text)
        .split(/\r?\n/)
        .filter((line) => line && !line.startsWith('#'))
        .map((line) => {
            const cells = line.split('\t')
            return { plan: cells[0], test: cells[1] }
        })
const thrownBy = (run) => {
    try {
        run()
        return ''
    } catch (error) {
        return String(error.message ?? error)
    }
}

const checks = []
function check(name, holds, detail) {
    const one = { name, holds: Boolean(holds), detail: detail ?? '' }
    checks.push(one)
    if (one.holds) console.log(`ok    ${name}`)
}

check(
    'a plan path a record keeps is cut back to the tree its run was taken on',
    planPathOf('/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml') === 'test/plans/feat/opt/inline.plan.toml',
    planPathOf('/home/someone/camel-work/seat-1/test/plans/feat/opt/inline.plan.toml'),
)
check(
    'a name that carries no plan path is taken as it stands',
    planPathOf('test/plans/feat/exemplars.plan.toml') === 'test/plans/feat/exemplars.plan.toml',
    planPathOf('test/plans/feat/exemplars.plan.toml'),
)

// The evidence a merge's known set is built by: the base tip's own reading says what was already red
// and which plans it read. The middle case below is the one that rule was made for: a case green on
// the base and red on the lane's tree is the lane's, and calling it known would land exactly the red
// the batch brought in.
const baseReds = new Set(['linear.var_reference\tvar_param_jit'])
const coveredPlans = new Set(['linear.var_reference'])
const byRule = splitReds(
    [
        { plan: 'linear.var_reference', test: 'var_param_jit' },
        { plan: 'linear.var_reference', test: 'a_case_only_the_lane_found' },
    ],
    { known: new Set([...baseReds]), covered: coveredPlans },
)
check(
    "a red the base tip's own reading found red is known",
    !byRule.newReds.some((one) => one.case === 'var_param_jit'),
    JSON.stringify(byRule.newReds),
)
check(
    "a red only a lane's own reading found is new, not known: the lane's change may be what makes it red",
    byRule.newReds.length === 1 && byRule.newReds[0].case === 'a_case_only_the_lane_found' && byRule.intermittent.length === 0,
    JSON.stringify(byRule),
)
check(
    "the reading still says the plan was read, so its red is new rather than a gap",
    byRule.gap.length === 0,
    JSON.stringify(byRule.gap),
)

const rows = [
    { plan: 'opt.inline', test: 'loop_wait_after_inline.non_contiguous_loop.refused' },
    { plan: 'opt.inline', test: 'a_case_the_reading_read_and_did_not_find_red' },
    { plan: 'linear.var_reference', test: 'var_pipelines' },
    { plan: 'exemplars', test: '01_scalar_boundary' },
]
const covered = new Set(['opt.inline', 'linear.var_reference'])
const known = new Set(['opt.inline\tloop_wait_after_inline.non_contiguous_loop.refused', 'linear.var_reference\tvar_pipelines'])
const split = splitReds(rows, { known, covered })
check(
    'a red the evidence lists is known',
    split.newReds.every((one) => one.case !== 'loop_wait_after_inline.non_contiguous_loop.refused'),
    JSON.stringify(split.newReds),
)
check(
    'a red whose plan a reading read and did not find is new',
    split.newReds.length === 1 && split.newReds[0].case === 'a_case_the_reading_read_and_did_not_find_red',
    JSON.stringify(split.newReds),
)
check(
    'a red in a plan no reading read is set apart, not called new',
    split.gap.length === 1 && split.gap[0].plan === 'exemplars',
    JSON.stringify(split.gap),
)
const withoutRange = splitReds(rows, { known })
check(
    'with no reading to state a range, every red outside the evidence is new, as before',
    withoutRange.newReds.length === 2 && withoutRange.gap.length === 0,
    JSON.stringify({ newReds: withoutRange.newReds, gap: withoutRange.gap }),
)
check(
    'a row an old reading marked intermittent is neither new nor a gap: it keeps its own row',
    splitReds([{ plan: 'exemplars', test: 'an_unsteady_case', flaky: 'its own defect' }], { known: new Set(), covered: new Set() }).intermittent
        .length === 1,
    'a row an old reading marked intermittent was judged as new',
)

// An environment entry is not a card: it holds its cases only for the window it names, and a reading
// measured after that window has met the reds with the load gone, so the claim comes off and the red
// is new. The three cases below are the rule; the readings after them are the two promotions that met
// the load and the one that met the same reds without it. Window and claim are rows of one file: a
// cards table row says which item answers for a case, and a `window` row says for how long.
const cardsText = [
    'exemplars\t01_scalar_boundary\tenv-a',
    '# window\tenv-a\t2026-12-07T00:00:00Z\t2026-12-08T00:00:00Z\tthe night of 12-07/08',
].join('\n')
const cards = parseCardsTable(`${cardsText}\n`)
check(
    'a window row is read as its item, its two ends and what it is',
    cards.problems.length === 0 &&
        cards.windows.get('env-a').toMs === Date.parse('2026-12-08T00:00:00Z') &&
        cards.windows.get('env-a').what === 'the night of 12-07/08',
    JSON.stringify({ problems: cards.problems, windows: [...cards.windows] }),
)
check(
    'and the same table carries the case the entry answers for, so the two rows are read as one statement',
    cards.claims.get('exemplars\t01_scalar_boundary') === 'env-a' && cards.windows.size === 1,
    JSON.stringify({ claims: [...cards.claims] }),
)
const noEnd = parseCardsTable('# window\tenv-a\t2026-12-07T00:00:00Z\t\tthe night\n')
check(
    'an entry with no end is a problem, and is not read as a window that never ends',
    noEnd.problems.length === 1 && /has no end/.test(noEnd.problems[0]) && noEnd.windows.size === 0,
    JSON.stringify({ problems: noEnd.problems, windows: [...noEnd.windows] }),
)
const shortRow = parseCardsTable('# window\tenv-a\t2026-12-07T00:00:00Z\n')
check(
    'a window line with three cells is a problem too, not a claim with a stray item',
    shortRow.problems.length === 1 && /five tab-separated cells/.test(shortRow.problems[0]) && shortRow.claims.size === 0,
    JSON.stringify({ problems: shortRow.problems, claims: [...shortRow.claims] }),
)
// The window itself is a row of its own file, not a row of the cards table: the cards table says which
// item answers for a case and is written once per reading, while a window outlives the reading that
// named it. `environmentWindowsAt` is the one reader: the file's rows, and a `window` row of the cards
// table only for an entry the file does not name.
const windowFile = environmentWindows(root)
check(
    'the tree keeps its windows in one file, one row per entry, and the rows read as windows',
    windowFile.present &&
        windowFile.problems.length === 0 &&
        windowFile.windows.has('env-load-1207') &&
        windowFile.windows.has('env-load-1208') &&
        Date.parse(windowFile.windows.get('env-load-1207').from) < Date.parse(windowFile.windows.get('env-load-1207').to),
    JSON.stringify({ present: windowFile.present, problems: windowFile.problems, items: [...windowFile.windows.keys()] }),
)
check(
    'and each row says where its two ends came from, set apart from what the reading measured',
    /inferred from the cards table's comment/.test(windowFile.windows.get('env-load-1207').what) &&
        /inferred from the cards table's comment/.test(windowFile.windows.get('env-load-1208').what) &&
        /measured/.test(windowFile.windows.get('env-load-1207').what),
    JSON.stringify({
        '1207': windowFile.windows.get('env-load-1207').what,
        '1208': windowFile.windows.get('env-load-1208').what,
    }),
)
const fileNoEnd = parseEnvironmentWindows('env-a\t2026-12-07T00:00:00Z\t\tthe night\n')
check(
    'a window row in the file with no end is a problem, and is not read as a window that never ends',
    fileNoEnd.problems.length === 1 && /has no end/.test(fileNoEnd.problems[0]) && fileNoEnd.windows.size === 0,
    JSON.stringify({ problems: fileNoEnd.problems, windows: [...fileNoEnd.windows] }),
)
const fileBackwards = parseEnvironmentWindows('env-a\t2026-12-08T00:00:00Z\t2026-12-07T00:00:00Z\tthe night\n')
check(
    'and an end before its start is a problem, not a window of no length',
    fileBackwards.problems.length === 1 && /ends before it starts/.test(fileBackwards.problems[0]) && fileBackwards.windows.size === 0,
    JSON.stringify({ problems: fileBackwards.problems, windows: [...fileBackwards.windows] }),
)
const fileShort = parseEnvironmentWindows('env-a\t2026-12-07T00:00:00Z\t2026-12-08T00:00:00Z\n')
check(
    'and a row with three cells is a problem, not a window with an empty description',
    fileShort.problems.length === 1 && /four tab-separated cells/.test(fileShort.problems[0]) && fileShort.windows.size === 0,
    JSON.stringify({ problems: fileShort.problems, windows: [...fileShort.windows] }),
)
const fileTwice = parseEnvironmentWindows(
    'env-a\t2026-12-07T00:00:00Z\t2026-12-08T00:00:00Z\tone\nenv-a\t2026-12-08T00:00:00Z\t2026-12-09T00:00:00Z\ttwo\n',
)
check(
    'and one entry has one window, so a second row for it is a problem',
    fileTwice.problems.length === 1 && /already has a window/.test(fileTwice.problems[0]) && fileTwice.windows.size === 1,
    JSON.stringify({ problems: fileTwice.problems, windows: [...fileTwice.windows.keys()] }),
)
const mergedFromBoth = environmentWindowsAt(root, {
    windows: new Map([['env-a', { item: 'env-a', from: '2026-12-07T00:00:00Z', to: '2026-12-08T00:00:00Z' }]]),
    problems: [],
})
check(
    'the file answers for an entry it names and the cards row for an entry it does not, so neither shape loses a window',
    mergedFromBoth.windows.get('env-load-1207') !== undefined &&
        mergedFromBoth.windows.get('env-a') !== undefined &&
        mergedFromBoth.problems.length === 0,
    JSON.stringify({ items: [...mergedFromBoth.windows.keys()], problems: mergedFromBoth.problems }),
)
const heldByEntry = cards.claims
const heldRow = [{ plan: 'exemplars', test: '01_scalar_boundary' }]
const heldListed = new Set(['exemplars\t01_scalar_boundary'])
const insideWindow = splitReds(heldRow, { known: heldListed, environment: { windows: cards.windows, claims: heldByEntry, measuredAt: '2026-12-07T12:00:00Z' } })
check(
    'a red an entry holds is known when the reading is inside its window',
    insideWindow.detached.length === 0 && insideWindow.newReds.length === 0,
    JSON.stringify(insideWindow),
)
const afterWindow = splitReds(heldRow, { known: heldListed, environment: { windows: cards.windows, claims: heldByEntry, measuredAt: '2026-12-09T01:02:03Z' } })
check(
    'a red an entry holds is new when the reading is outside its window',
    afterWindow.detached.length === 1 && afterWindow.newReds.length === 1,
    JSON.stringify(afterWindow),
)
check(
    'and the new-red row names the entry, the instant and the window, so "absent" and "denied" read apart',
    afterWindow.newReds[0].claimed_by === 'env-a' &&
        /held by env-a/.test(afterWindow.newReds[0].detached) &&
        /2026-12-09T01:02:03Z/.test(afterWindow.newReds[0].detached) &&
        /outside the entry's window/.test(afterWindow.newReds[0].detached),
    JSON.stringify(afterWindow.newReds[0]),
)
const noWindow = thrownBy(() =>
    splitReds(heldRow, { known: heldListed, environment: { windows: new Map(), claims: heldByEntry, measuredAt: '2026-12-07T12:00:00Z' } }),
)
check('a claim whose entry has no window is refused, not read as known', /has no window/.test(noWindow), noWindow)
const noInstant = thrownBy(() =>
    splitReds(heldRow, { known: heldListed, environment: { windows: cards.windows, claims: heldByEntry, measuredAt: null } }),
)
check('a claim judged without the instant it was measured at is refused too', /names no measured_at/.test(noInstant), noInstant)

// Two readings: one is a fixed sample beside this test, the other is written here. The windows and
// the cards table are a fixture tree of this test's own -- a promotion red table and its record, and a
// cards table with a card, two load entries and one entry whose window has passed -- so nothing here
// depends on which promotion tables the working tree's reports directory holds. The sample is judged by the
// same rule a promotion's record is judged by.
const sampleDir = path.join(root, 'test', 'tools', 'fixtures', 'known-reds')
const fixtureTree = fs.mkdtempSync(path.join(os.tmpdir(), 'known-reds-tree-'))
const fixtureReports = path.join(fixtureTree, 'internal', 'reports')
fs.mkdirSync(fixtureReports, { recursive: true })
fs.writeFileSync(
    path.join(fixtureReports, '2026-12-01-promotion-9-reds.tsv'),
    '# plan\tcase\tkind\tdetail\n' +
        'fixture.plan\theld.case\tassertion\tthe reading found this red\n' +
        'fixture.plan\tcarded.case\tassertion\tthe reading found this red\n',
)
fs.writeFileSync(
    path.join(fixtureReports, '2026-12-01-promotion-9.record.json'),
    JSON.stringify({ measured_at: '2026-12-09T01:02:03Z', pushed_develop_sha: 'a-fixture-sha' }),
)
fs.writeFileSync(
    path.join(fixtureReports, '2026-12-01-promotion-reds-cards.tsv'),
    [
        '# plan\tentry\titem',
        'fixture.plan\tcarded.case\tC-fixture-card',
        'fixture.plan\theld.case\tenv-fixture',
        'fixture.plan\tload_1207.case\tenv-load-1207',
        'fixture.plan\tload_1208.case\tenv-load-1208',
        '# window\tenv-fixture\t2026-12-07T00:00:00Z\t2026-12-08T00:00:00Z\tthe load of the day before',
        '# window\tenv-load-1207\t2026-12-07T18:00:00+08:00\t2026-12-07T23:59:59+08:00\tthe evening of 12-07',
        '# window\tenv-load-1208\t2026-12-07T00:00:00+08:00\t2026-12-08T23:59:59+08:00\tthe nights of 12-07 and 12-08',
        '',
    ].join('\n'),
)
const treeCards = cardsTable(fixtureTree)
check(
    'the fixture keeps a window for every entry its cards table holds a red for',
    treeCards.present &&
        treeCards.problems.length === 0 &&
        treeCards.claims.size === 3 &&
        [...new Set([...treeCards.claims.values()])].every((item) => treeCards.windows.has(item)),
    JSON.stringify({
        present: treeCards.present,
        name: treeCards.name,
        problems: treeCards.problems,
        items: [...new Set([...treeCards.claims.values()])],
        windows: [...treeCards.windows.keys()],
    }),
)

const atSample = measuredAtOf(JSON.parse(fs.readFileSync(path.join(sampleDir, 'promotion-sample.record.json'), 'utf8')))
const rowsSample = rowsOfTable(fs.readFileSync(path.join(sampleDir, 'promotion-sample-reds.tsv'), 'utf8'))
const judgedSample = splitReds(rowsSample, {
    known: new Set(rowsSample.map((row) => `${row.plan}\t${row.test}`)),
    environment: { windows: treeCards.windows, claims: treeCards.claims, measuredAt: atSample },
})
// The tree's own claims, asked at the instant the sample was measured at. No case an entry claims
// is red in that table, so nothing came off it -- which is a fact about the table, not a pass: the
// judgement firing is shown on the tree's own claim, below.
const claimedRedSample = rowsSample.filter((row) => treeCards.claims.has(`${row.plan}\t${row.test}`))
check(
    'no case the tree’s entries claim is red in the sample, so that reading met the entries nowhere',
    claimedRedSample.length === 0 && judgedSample.detached.length === 0,
    JSON.stringify({ claimed: claimedRedSample.map((row) => `${row.plan}/${row.test}`), detached: judgedSample.detached.length }),
)
const claim1207 = [...treeCards.claims.entries()].find(([, item]) => item === 'env-load-1207')
const claim1208 = [...treeCards.claims.entries()].find(([, item]) => item === 'env-load-1208')
const claimRow = (key) => ({ plan: key.split('\t')[0], test: key.split('\t')[1] })
const judgedAt = (key, item, measuredAt) =>
    verdictOf(claimRow(key), {
        known: new Set([key]),
        environment: { windows: treeCards.windows, claims: treeCards.claims, measuredAt },
    })
const claimSample = claim1207 ? judgedAt(claim1207[0], 'env-load-1207', atSample) : { state: 'no env-load-1207 claim' }
check(
    'a case the tree does claim comes off when judged at that instant, and the sentence names the entry and its window',
    claimSample.state === 'detached' &&
        claimSample.item === 'env-load-1207' &&
        claimSample.why.includes(atSample) &&
        claimSample.why.includes(treeCards.windows.get('env-load-1207').from) &&
        claimSample.why.includes(treeCards.windows.get('env-load-1207').to),
    JSON.stringify(claimSample),
)
console.log(`environment: sample measured at ${atSample}; ${rowsSample.length} rows, ${judgedSample.detached.length} off an environment entry`)
if (claimSample.state === 'detached') console.log(`  claim: ${claimSample.key.replace('\t', '/')} -> ${claimSample.why}`)
const at152 = '2026-12-08T03:00:00+08:00'
const rows152 = [{ plan: 'fixture.plan', test: 'load_1208.case' }, { plan: 'fixture.plan', test: 'carded.case' }]
const judged152 = splitReds(rows152, {
    known: new Set(rows152.map((row) => `${row.plan}\t${row.test}`)),
    environment: { windows: treeCards.windows, claims: treeCards.claims, measuredAt: at152 },
})
check(
    'a reading inside the load window reads the cases the entry held as known there',
    judged152.detached.length === 0 && judged152.newReds.length === 0,
    JSON.stringify({ detached: judged152.detached.map((one) => `${one.row.plan}/${one.row.test}`), at: at152 }),
)
const held152 = claim1208 ? judgedAt(claim1208[0], 'env-load-1208', at152) : { state: 'no env-load-1208 claim' }
check(
    'and the same kind of claim reads as known at that instant, which is inside that entry’s window',
    held152.state === 'known',
    JSON.stringify({ state: held152.state, at: at152, window: treeCards.windows.get('env-load-1208') ?? null }),
)
console.log(`environment: inside-window reading at ${at152}; ${rows152.length} rows, ${judged152.detached.length} off an environment entry`)


// What the host ended without measuring is written out one by one: a case absent from the red table is
// what a reader takes for green when nothing else says otherwise.
const recordSample = JSON.parse(fs.readFileSync(path.join(sampleDir, 'promotion-sample.record.json'), 'utf8'))
const unanswered = unmeasuredSection(recordSample)
check(
    'the cases the host ended without measuring are named, not left out of the table',
    unanswered.length === 5 && unanswered.some((one) => one.case === 'benchmarks.smoke/benchmarks.rq3.rnn_residual'),
    JSON.stringify(unanswered),
)
const recordLines = formatReadRecord({
    plans: ['test/plans'],
    backends: null,
    reds: 0,
    baseline: 'a-table',
    tier: 'fast',
    identity: { run: 'a-run', sha256: 'a-summary', summaryPath: 'test/results/fetched/a-run/summary.json', started: 'an-instant' },
    unmeasured: unanswered,
}).split('\n')
check(
    'and the record says in words that they are not green',
    recordLines.some((line) => /^# unmeasured 5 .*not green/.test(line)) && recordLines.filter((line) => line.startsWith('# unmeasured\t')).length === 5,
    recordLines.filter((line) => line.startsWith('# unmeasured')).join('\n'),
)
console.log(recordLines.filter((line) => line.startsWith('# unmeasured')).join('\n'))

// The consumer, not the library. A merge reading counts its reds with the runner's
// `mergeReadingKnownCounts`, and a judgement that only the library knows is a run that still calls the
// red known -- the state this change exists to end. The fixture is a small tree of its own: a reading
// that lists one red, a cards table that gives it to an environment entry, and a window that does not
// reach the instant the reading was measured at. Asking the count about that red is asking it the way
// the runner asks -- a row of the merge reading, with the tree whose tables it compares.
process.env.CAMEL_READING_MODE = 'merge'
const consumerRow = (plan, test) => ({ plan, test, tier: 'fast', red: true })
const smallTree = fixtureTree
const counted = (rows, tree = undefined) =>
    mergeReadingKnownCounts({ root: tree, targets: tree ? [] : [path.join('test', 'plans', 'feat', 'modules')] }, { timings: rows })
const heldByWindow = counted([consumerRow('fixture.plan', 'held.case')], smallTree)
check(
    'the merge reading counts a red its entry’s window no longer reaches as new, and says so as one off an entry',
    heldByWindow.known === 0 && heldByWindow.new === 1 && heldByWindow.detached === 1,
    JSON.stringify(heldByWindow),
)
const cardRow = { plan: 'fixture.plan', test: 'carded.case' }
const countedCard = counted([consumerRow(cardRow.plan, cardRow.test)], smallTree)
check(
    'and a red the same table lists for a card is still known, so the window did not widen the judgement',
    countedCard.known === 1 && countedCard.new === 0 && countedCard.detached === 0,
    JSON.stringify({ countedCard, row: cardRow }),
)
const countedAbsent = counted([consumerRow('nowhere.plan', 'nothing_here')], smallTree)
check(
    'and a red no table lists is still new, and is not called one off an entry',
    countedAbsent.known === 0 && countedAbsent.new === 1 && countedAbsent.detached === 0,
    JSON.stringify(countedAbsent),
)
console.log(`consumer: 1 red the entry held -> known ${heldByWindow.known}, new ${heldByWindow.new}, off an entry ${heldByWindow.detached}`)
delete process.env.CAMEL_READING_MODE

// A narrowed reading names its new reds by the promotion's rule: a red the table lists is not one, a
// red a standing statement owns is not one, and a statement the baseline has used up answers for nothing.
{
    const tables = {
        HEAD: 'nowhere.plan\tused_up\tC-1\nnowhere.plan\towned\tC-2\n# blocks\tnowhere.plan\tthere_before\tC-3\n',
        baseline: 'nowhere.plan\tused_up\tC-1\n',
    }
    const reports = path.join(smallTree, 'internal', 'reports')
    const recordFile = fs.readdirSync(reports).filter((name) => /-promotion-\d+\.record\.json$/.test(name)).sort().at(-1)
    const doc = JSON.parse(fs.readFileSync(path.join(reports, recordFile), 'utf8'))
    fs.writeFileSync(path.join(reports, recordFile), JSON.stringify({ ...doc, tip: 'baseline' }))
    const runGit = ([verb, ...rest]) => {
        const at = rest.at(-1).split(':')[0]
        return verb === 'ls-tree' ? '2026-01-01-promotion-reds-cards.tsv\n' : tables[at] ?? null
    }
    const lines = newRedLines(
        [cardRow, ...['used_up.jit', 'owned.jit', 'plain', 'there_before.jit'].map((test) => ({ plan: 'nowhere.plan', test }))].map((row) => ({ tier: 'fast', ...row })),
        { root: smallTree, runGit, isBackEnd: (name) => name === 'jit' },
    )
    check(
        'a narrowed reading names the reds a promotion would refuse, and a used-up statement does not own one',
        lines.length === 4 && lines[1] === '[NEW] nowhere.plan plain' && /used_up\.jit \(the statement of C-1 is used up/.test(lines[2]) && /^\[NEW\] 2 new red\(s\).*, 1 more owned/.test(lines[3]),
        lines.join('\n'),
    )
    check('a red that stands on integration already is said with its card and not counted as brought', /^\[HELD\] nowhere\.plan there_before\.jit .*C-3/.test(lines[0]) && /1 more on integration already/.test(lines[3]), lines.join('\n'))
    const table = parseCardTable(tables.HEAD)
    check('a promotion reads no card in the row of a red that blocks it', table.rows.length === 2 && table.blocks.length === 1 && table.refused.length === 0, JSON.stringify(table))
}
{
    // The newest promotion read one back end; the one before it read them all.
    const tree = fs.mkdtempSync(path.join(os.tmpdir(), 'known-reds-backends-'))
    const reports = path.join(tree, 'internal', 'reports')
    fs.mkdirSync(reports, { recursive: true })
    const publish = (n, read, reds) => {
        const names = ['fvm', 'jit', 'nvm']
        fs.writeFileSync(path.join(reports, `2026-01-01-promotion-${n}.record.json`), JSON.stringify({ pushed_develop_sha: 'a'.repeat(40), backends: { read, names } }))
        fs.writeFileSync(path.join(reports, `2026-01-01-promotion-${n}-reds.tsv`), ['# plan\ttest', ...reds.map((one) => `p\t${one}\tfail\t`)].join('\n') + '\n')
    }
    publish(1, 'all', ['kept.jit', 'fixed.fvm', 'single'])
    publish(2, 'fvm', ['stands.fvm'])
    const known = [...parseRedTable(newestPromotionTable(tree).text)].sort()
    check(
        'a table that read one back end takes the others from the newest that read them all, and nothing it read itself',
        JSON.stringify(known) === JSON.stringify(['p\tkept.jit', 'p\tstands.fvm']),
        known.join('\n'),
    )
    fs.rmSync(tree, { recursive: true, force: true })
}
fs.rmSync(fixtureTree, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`known-reds: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
