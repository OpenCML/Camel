#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The check a push to `develop` is held to: the tip being published has a promotion record.
 *
 * A push to `develop` publishes a *tip*, and the reading that covers a tip is the whole layer
 * measured on it, the comparison with the previous promotion case by case, and what the timeouts of
 * that run said once they were run alone. The record is a JSON document committed beside the
 * promotion reports, whose name says which promotion it is, and whose fields are the four things the
 * reading has to be able to answer: which tip, the layer's cells, what it was compared with, and
 * what its timeouts did when they were run alone.
 *
 * It is read from this checkout's `HEAD` and not from the tree of the commit being pushed, and the
 * reason is not convenience: a commit cannot contain a file that names its own sha, so a record that
 * says `tip: <the commit it is in>` cannot exist. The record is therefore always written above the
 * tip it names -- one merge, or one push, after that tip was measured -- and the tree that carries it
 * is the tree the push leaves from. The guard that goes with that is `merge-base --is-ancestor`: the
 * tip being published has to be on this checkout's history, or the record would be about a tree this
 * tree does not have.
 *
 * Usage:
 *   node scripts/promotion-record.mjs <local-sha>
 *
 * Exit codes: 0 the tip has a record that holds, 1 it has none or the record does not hold, 2 it
 * could not be decided (the commit is not on this history, the records cannot be read), which must
 * never read as "this tip is wrong".
 *
 * The last line of stdout states the same answer in fields, for a caller that is not a person:
 * `PROMOTION_RECORD_STATE {json}` with `status` (accepted, refused, undecided), `exit`, and
 * `refusals[]` -- one `reason` per refusal, with the counts that decided it. The sentences above it
 * are what a person repairs the record from, so their wording is free to change; the names of the
 * reasons are not, and a test of this script reads them instead of the sentences.
 */

import { execFileSync } from './lib/child-process.mjs'

const SHA = /^[0-9a-f]{40}$/

function say(line) {
    console.log(line)
}

// The line a reader other than a person reads. The sentences above it are for whoever repairs the
// record, so their wording is free to change; this shape is not, and a caller that has to act on a
// refusal reads it instead of matching the prose. One line, on stdout, after every sentence: `status`
// is 'accepted', 'refused' or 'undecided'; `exit` is the code the process leaves with; `refusals`
// names one `reason` per refusal, with the counts that decided it.
const STATE = 'PROMOTION_RECORD_STATE '

function finish(status, code, refusals = [], extra = {}) {
    say(STATE + JSON.stringify({ status, exit: code, ...extra, refusals }))
    process.exit(code)
}

function refuse(code, reason, why, detail = {}) {
    say(`promotion-record: ${why}`)
    finish(code === 2 ? 'undecided' : 'refused', code, [{ reason, ...detail }])
}

function git(cwd, args, allowFailure = false) {
    try {
        return execFileSync('git', ['-C', cwd, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
    } catch (error) {
        if (allowFailure) return null
        refuse(2, 'cannot-read', `git ${args.join(' ')} failed in ${cwd}: ${error.stderr?.trim() || error.message}`)
    }
}

function promotionRecords(root, ref) {
    const listed = git(root, ['ls-tree', '-r', '--name-only', ref, '--', 'internal/reports'], true)
    if (listed === null) return { problem: `its tree could not be listed (${ref})` }
    const records = []
    for (const file of listed.split('\n').map((line) => line.trim()).filter(Boolean)) {
        if (!file.endsWith('.record.json')) continue
        let text
        try {
            text = execFileSync('git', ['-C', root, 'show', `${ref}:${file}`], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
        } catch (error) {
            records.push({ file, problem: `it could not be read from ${ref.slice(0, 9)}: ${error.message}` })
            continue
        }
        let doc
        try {
            doc = JSON.parse(text)
        } catch (error) {
            records.push({ file, problem: `it does not parse at ${ref.slice(0, 9)}: ${error.message}` })
            continue
        }
        if (doc?.kind !== 'promotion') continue
        records.push({ file, doc, from: ref })
    }
    return { records }
}

function count(value) {
    return typeof value === 'number' && Number.isInteger(value) && value >= 0 ? value : null
}

// One record's own four answers. Every refusal names the field and what a pass needs it to say, so
// the repair is in the record and not in this file.
function promotionProblems(doc, tip) {
    const problems = []
    // One refusal is one object: `reason` is the name a caller acts on and does not change with the
    // wording, `text` is the sentence a person reads, and `detail` holds the counts that decided it.
    const add = (reason, text, detail = {}) => problems.push({ reason, text, detail })
    const which = String(doc.promotion ?? '?')
    if (String(doc.tip || '') !== tip) {
        add('tip-mismatch', `promotion ${which}: it records tip ${String(doc.tip || 'nothing').slice(0, 9)}, and this push publishes ${tip.slice(0, 9)}`, { promotion: which, recorded: String(doc.tip || ''), publishes: tip })
    }
    // A record that says the reading was not read states no counts, and is not asked for them: the
    // owner asked for the tip to be published before the reading of the layer on it was read, and the
    // four counts are exactly what was not read. What it does have to say is why, and what it would
    // have been compared with, so the reading it stands for can still be looked for later.
    if (doc.unread === true) {
        if (!String(doc.unread_note || '').trim()) {
            add('unread-note-missing', `promotion ${which}: it says the reading was not read and does not say why (unread_note)`, { promotion: which })
        }
        if (!String((doc.comparison || {}).against || '').trim()) {
            add('comparison-missing', `promotion ${which}: comparison.against names no earlier promotion, so nothing was compared case by case`, { promotion: which })
        }
        return problems
    }
    const read = doc.readings || {}
    const cells = ['total', 'pass', 'fail', 'skip'].map((name) => count(read[name]))
    if (cells.some((one) => one === null)) {
        add('readings-not-counts', `promotion ${which}: readings.total/pass/fail/skip have to be four counts; it has ${JSON.stringify(read)}`, { promotion: which, readings: read })
    } else if (cells[0] === 0) {
        add('readings-empty', `promotion ${which}: readings.total is 0, so the layer it claims to have measured is empty`, { promotion: which })
    } else if (cells[1] + cells[2] + cells[3] > cells[0]) {
        add('readings-overflow', `promotion ${which}: ${cells[1]} pass + ${cells[2]} fail + ${cells[3]} skip is more than ${cells[0]} cases`, { promotion: which, total: cells[0], summed: cells[1] + cells[2] + cells[3] })
    }
    for (const field of ['tier', 'scope']) {
        if (!String(doc[field] || '').trim()) {
            add(field === 'tier' ? 'tier-missing' : 'scope-missing', `promotion ${which}: it does not say ${field === 'tier' ? 'which layer' : 'what was measured'} (${field})`, { promotion: which })
        }
    }
    const cmp = doc.comparison || {}
    if (!String(cmp.against || '').trim()) {
        add('comparison-missing', `promotion ${which}: comparison.against names no earlier promotion, so nothing was compared case by case`, { promotion: which })
    }
    if (count(cmp.new_reds) === null || count(cmp.vanished_reds) === null) {
        add('comparison-counts-missing', `promotion ${which}: comparison.new_reds and comparison.vanished_reds have to be counts`, { promotion: which })
    } else if (count(cmp.new_reds) > 0) {
        // The same rule the push applies to a merge, at the develop layer: a red the newest promotion
        // did not list is a red a lane owns and has named, not a refusal by itself. What refuses is a
        // new red nobody answered for -- and then the sentence names it and the plan it lives in, so
        // the repair is one `attribute=` line.
        const attributed = count(cmp.attributed_reds)
        const unanswered = Array.isArray(cmp.unattributed_reds) ? cmp.unattributed_reds.filter((one) => String(one).trim()) : null
        if (attributed === null || unanswered === null) {
            add(
                'new-reds-unattributed',
                `promotion ${which}: comparison.new_reds is ${cmp.new_reds}, so the record has to say how many of them name a lane ` +
                    '(comparison.attributed_reds) and which name none (comparison.unattributed_reds)',
                { promotion: which, new_reds: count(cmp.new_reds), attributed: null, unattributed: null },
            )
        } else if (unanswered.length > 0 || attributed < count(cmp.new_reds)) {
            const named = unanswered.length > 0 ? `: ${unanswered.join(', ')}` : ''
            add(
                'new-reds-unattributed',
                `promotion ${which}: comparison.new_reds is ${cmp.new_reds}, and ${unanswered.length > 0 ? unanswered.length : count(cmp.new_reds) - attributed} of them name no lane that owns them${named}`,
                {
                    promotion: which,
                    new_reds: count(cmp.new_reds),
                    attributed,
                    unattributed: unanswered.length > 0 ? unanswered.length : count(cmp.new_reds) - attributed,
                    unattributed_reds: unanswered,
                },
            )
        }
    }
    // A timeout is not a red until it was run alone and failed again: that is the one thing this
    // field has to show, and the two lists are what makes "every timeout accounted for" checkable
    // instead of a sentence.
    const rerun = doc.timeouts_rerun || {}
    const timedOut = count(rerun.count)
    const green = Array.isArray(rerun.green) ? rerun.green : null
    const stillRed = Array.isArray(rerun.still_red_not_timeout) ? rerun.still_red_not_timeout : null
    if (timedOut === null || green === null || stillRed === null) {
        add(
            'timeouts-fields-missing',
            `promotion ${which}: timeouts_rerun needs count, green[] and still_red_not_timeout[] -- a timeout counts as red only ` +
                'after it was run alone and failed again',
            { promotion: which },
        )
    } else if (green.length + stillRed.length !== timedOut) {
        add(
            'timeouts-unaccounted',
            `promotion ${which}: timeouts_rerun.count is ${timedOut}, but ${green.length} green and ${stillRed.length} still red ` +
                `account for ${green.length + stillRed.length}: every timeout has to be run alone and land in one of the two`,
            { promotion: which, count: timedOut, green: green.length, still_red: stillRed.length },
        )
    } else if (timedOut > 0 && rerun.run_alone !== true) {
        add('timeouts-not-rerun', `promotion ${which}: timeouts_rerun.run_alone is not true, so its ${timedOut} timeout(s) were never re-run alone`, { promotion: which, count: timedOut })
    }
    return problems
}

function doVerifyPromotion() {
    const [localSha] = process.argv.slice(2)
    if (!localSha || !SHA.test(localSha)) {
        refuse(2, 'bad-sha', `a <local-sha> is needed as a full commit sha; it got '${localSha ?? ''}'`, { got: String(localSha ?? '') })
    }
    const root = process.cwd()

    // The pushed tip has to be on this checkout's history: a record read here is about a tree that
    // contains this one, and a push of a commit from somewhere else is not a tip this tree can have
    // measured. This is exit 2 and not 1 -- a checkout that cannot see the commit has answered
    // nothing about it.
    if (git(root, ['merge-base', '--is-ancestor', localSha, 'HEAD'], true) === null) {
        refuse(
            2,
            'tip-not-on-history',
            `the commit being pushed as develop (${localSha.slice(0, 9)}) is not on this checkout's history, so a ` +
                `promotion record read here cannot be about it; push from the checkout that carries the tip being published`,
            { tip: localSha },
        )
    }

    // One place: this checkout's tree. The record cannot live inside the commit it names (a commit
    // cannot contain its own sha), so it is written above that tip and travels with the tree the push
    // leaves from.
    const found = []
    const unreadable = []
    const listed = promotionRecords(root, 'HEAD')
    if (listed.problem) unreadable.push(`HEAD: ${listed.problem}`)
    for (const one of listed.records || []) {
        if (one.problem) unreadable.push(`${one.file}: ${one.problem}`)
        else found.push(one)
    }

    const mine = found.filter((one) => String(one.doc.tip || '') === localSha)
    if (mine.length === 0) {
        say(`promotion-record: the tip ${localSha.slice(0, 9)} has no promotion record -- 缺晋级记录`)
        say('  A develop push publishes a tip, and the reading that covers a tip is the promotion record: the')
        say('  whole layer measured on it, the comparison with the previous promotion case by case, and what its')
        say('  timeouts said once they were run alone.')
        const named = found.map((one) => `${one.file} (tip ${String(one.doc.tip || 'nothing').slice(0, 9)})`)
        say(`  promotion record(s) the tree being pushed from has: ${named.length ? named.join(', ') : 'none'}`)
        for (const one of unreadable) say(`  also unreadable: ${one}`)
        say('  what repairs it: write internal/reports/<date>-promotion-<n>.record.json with kind "promotion",')
        say("  tip = this sha, the layer's four counts and tier/scope, comparison.against, and timeouts_rerun,")
        say('  and commit it on the tree this push leaves from.')
        // A checkout that could read nothing has not answered the question; one that read records and
        // found none naming this tip has answered it.
        const code = found.length === 0 && unreadable.length > 0 ? 2 : 1
        finish(code === 2 ? 'undecided' : 'refused', code, [
            { reason: 'no-record', tip: localSha, records: found.length, unreadable: unreadable.length },
        ])
    }
    if (mine.length > 1) {
        const tips = mine.map((one) => one.file).join(', ')
        refuse(2, 'two-records', `two promotion records claim the tip ${localSha.slice(0, 9)} (${tips}); one tip has one reading`, { tip: localSha, files: mine.map((one) => one.file) })
    }

    const record = mine[0]
    const problems = promotionProblems(record.doc, localSha)
    if (problems.length > 0) {
        say(`promotion-record: the promotion record for ${localSha.slice(0, 9)} (${record.file}) does not hold`)
        for (const problem of problems) say(`  ${problem.text}`)
        say('')
        say('  A develop push is checked against a promotion record, so a record that cannot say which tip,')
        say('  which layer, what it was compared with, or what its timeouts did is not one.')
        finish('refused', 1, problems.map((one) => ({ reason: one.reason, ...one.detail })), { tip: localSha, record: record.file })
    }
    if (record.doc.unread === true) {
        say(
            `promotion-record: the tip ${localSha.slice(0, 9)} has a promotion record (${record.file}): ` +
                `promotion ${record.doc.promotion ?? '?'}, the reading was not read -- ${String(record.doc.unread_note)}, ` +
                `and would have been compared with ${String(record.doc.comparison.against)}`,
        )
        finish('accepted', 0, [], { tip: localSha, record: record.file, unread: true })
    }
    const read = record.doc.readings
    say(
        `promotion-record: the tip ${localSha.slice(0, 9)} has a promotion record (${record.file}): ` +
            `promotion ${record.doc.promotion ?? '?'}, ${read.total} case(s) ${read.pass} pass / ${read.fail} fail / ${read.skip} skip, ` +
            `compared with ${String(record.doc.comparison.against)}, ${record.doc.timeouts_rerun.count} timeout(s) re-run`,
    )
    finish('accepted', 0, [], { tip: localSha, record: record.file })
}

doVerifyPromotion()
