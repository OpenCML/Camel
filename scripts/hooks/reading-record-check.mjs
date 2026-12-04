#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Whether the `Lane-Reading` line of a merge stands: the reading is a record the tool wrote
 * (`<git common dir>/camel-read/<lane tip>`), and the line names it. Three things are asked, and the
 * answer to each is a sentence the lane can act on:
 *
 *   1. the record is there -- a line that names a record nobody wrote describes a run that did not
 *      happen, and a hand-written line is the shape this replaced;
 *   2. the record says `new=0` -- a reading with a red the newest promotion does not list is not a
 *      reading a merge may land on;
 *   3. the record's `base` is the newest promotion's tip or a descendant of it -- a reading taken on
 *      a tree older than the last promotion compared a tip nobody pushes to, so its `new=0` says
 *      nothing about the line it lands on.
 *
 * Usage: node scripts/hooks/reading-record-check.mjs <work tree directory> <git common dir> <value>
 *   exit 0 the line stands (or it is `docs-only`), 1 it does not and the reason is printed.
 *   The first argument is the directory of a checkout, not a commit: a commit id there is refused by
 *   name, so the refusal does not read as a fault of the record.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { attributeGap, newRedsOf } from '../lib/own-reading.mjs'

const [tree, commonArg, value = ''] = process.argv.slice(2)
if (!tree || !commonArg) {
    console.log('the reading check was called without a tree and a git common directory')
    process.exit(1)
}
if (!fs.existsSync(tree) || !fs.statSync(tree).isDirectory()) {
    const shape = /^[0-9a-f]{7,40}$/.test(tree) ? ', which is a commit id' : ''
    console.log(`the reading check's first argument is the work tree directory it runs in; "${tree}" is not a directory${shape}. The record is named by the Lane-Reading value (the third argument), not here.`)
    process.exit(1)
}
const line = String(value).trim()
if (line === 'docs-only') process.exit(0)

// A batch of several lanes carries their records on one line, comma separated: every one of them
// has to stand, and a line with no token at all names no reading.
const tokens = line.split(/[\s,]+/).filter(Boolean)
const names = tokens.map((one) => one.replace(/^camel-read\//, '').replace(/\.lane$/, ''))
const bad = names.find((one) => !/^[0-9a-f]{7,40}$/.test(one))
if (names.length === 0 || bad !== undefined) {
    console.log(`the Lane-Reading line reads "${line}"; it has to name the record the tool wrote, as camel-read/<lane tip sha>`)
    process.exit(1)
}
const common = path.isAbsolute(commonArg) ? commonArg : path.resolve(tree, commonArg)
for (const named of names) {
    const complaint = checkOne(named, common)
    if (complaint) {
        // A line of several records says which one failed and which rule it broke: the whole batch is
        // refused, and the reader has to know where to look.
        console.log(names.length > 1 ? `the Lane-Reading line names camel-read/${named}; ${complaint}` : complaint)
        process.exit(1)
    }
}
process.exit(0)

/** What is wrong with one named record, or null when it stands. */
function checkOne(named, dir) {
    const candidates = [path.join(dir, 'camel-read', `${named}.lane`), path.join(dir, 'camel-read', named)]
    const file = candidates.find((one) => fs.existsSync(one))
    if (!file) {
        return `there is no record camel-read/${named}: the tool writes one when the lane reads its own tip, and a line that names a record nobody wrote is a line no run stands behind`
    }
    const text = fs.readFileSync(file, 'utf8')
    const field = (key) => {
        const found = new RegExp(`^${key}=(.*)$`, 'm').exec(text)
        return found ? found[1].trim() : ''
    }
    const fresh = field('new')
    if (fresh === '' || !/^\d+$/.test(fresh)) {
        const count = fresh === '' ? 'nothing (the record does not say)' : fresh
        return `the record camel-read/${named} says new=${count}; a record has to say how many of its reds the newest promotion does not list, and a record that does not say has not been compared with one`
    }
    if (fresh !== '0') {
        const reds = []
        for (const raw of text.split(/\r?\n/)) {
            if (!raw.startsWith('red=')) continue
            const [plan = '', test = '', planPath = '', flaky = ''] = raw.slice(4).split('\t')
            reds.push({ plan, test, plan_path: planPath, flaky })
        }
        if (reds.length === 0) {
            return `the record camel-read/${named} says new=${fresh} and carries no red line; a count with nothing counted behind it is not a reading`
        }
        const attributes = []
        for (const raw of text.split(/\r?\n/)) {
            if (!raw.startsWith('attribute=')) continue
            const [name = '', run = '', lane = '', files = ''] = raw.slice(10).split('\t')
            attributes.push({ case: name, run, lane, files })
        }
        // Which of these reds the newest promotion does not list is asked the way the writer asked
        // it (`newRedsOf`), not by counting the red lines: a red the table already lists is not one
        // anybody has to answer for, and demanding a line for it refused records whose `new=` was
        // smaller than their red count.
        const plans = (field('plans') || '').split(',').filter(Boolean)
        const answer = newRedsOf(reds, { repo: tree, plans })
        const newReds = answer ? answer.newReds : reds.map((one) => ({ plan: one.plan, case: one.test }))
        const { missing } = attributeGap(newReds.map((one) => `${one.plan}\t${one.case}`), attributes)
        if (missing.length > 0) {
            const [plan = '', test = ''] = missing[0].split('\t')
            return `the record camel-read/${named} says new=${fresh}, and ${plan}/${test} has no attribution: write an attribute line 'attribute=<plan>/<case>\t<run>\t<lane>\t<files>' for every red the newest promotion does not list, or fix the red and read again`
        }
    }
    return checkBase(named, field('base'))
}

/**
 * The record's base has to be the newest promotion's tip or a descendant of it: a reading taken
 * behind the newest promotion measured a tip nobody pushes to.
 */
function checkBase(named, baseField) {
    // A run records the base it was given, which may be a ref (`origin/integration`) rather than a
    // sha: the check resolves it in this tree, and a base nobody can point at is no base.
    let base = baseField
    if (!/^[0-9a-f]{7,40}$/.test(baseField)) {
        const resolved = spawnSync('git', ['-C', tree, 'rev-parse', '--verify', '--quiet', `${baseField}^{commit}`], { encoding: 'utf8' })
        base = resolved.status === 0 ? resolved.stdout.trim() : ''
    }
    if (!/^[0-9a-f]{7,40}$/.test(base)) {
        return `the record camel-read/${named} names no base; a reading is taken against a base commit, and without it nobody can say which tip it measured`
    }
    const newest = newestPromotion(tree)
    if (!newest) return null
    const ancestor = spawnSync('git', ['-C', tree, 'merge-base', '--is-ancestor', newest.tip, base], { encoding: 'utf8' })
    if (ancestor.status !== 0) {
        return `the record camel-read/${named} was taken on a base behind the newest promotion ${newest.n} (${newest.tip.slice(0, 12)}): rebase the lane onto that tip, read it there and hand the new record in`
    }
    return null
}

/** The newest promotion record the tree holds: its number and the tip it was measured on. */
function newestPromotion(root) {
    const dir = path.join(root, 'internal', 'reports')
    let names = []
    try {
        names = fs.readdirSync(dir)
    } catch {
        return null
    }
    let best = null
    for (const name of names) {
        const found = /^(\d{4}-\d{2}-\d{2})-promotion-(\d+)\.record\.json$/.exec(name)
        if (!found) continue
        let doc
        try {
            doc = JSON.parse(fs.readFileSync(path.join(dir, name), 'utf8'))
        } catch {
            continue
        }
        if (!doc || typeof doc.tip !== 'string' || !/^[0-9a-f]{7,40}$/.test(doc.tip)) continue
        const n = Number(found[2])
        if (best === null || n > best.n) best = { n, tip: doc.tip }
    }
    return best
}