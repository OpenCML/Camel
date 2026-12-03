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
 * Usage: node scripts/hooks/reading-record-check.mjs <tree> <git common dir> <value>
 *   exit 0 the line stands (or it is `docs-only`), 1 it does not and the reason is printed.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'

const [tree, commonArg, value = ''] = process.argv.slice(2)
if (!tree || !commonArg) {
    console.log('the reading check was called without a tree and a git common directory')
    process.exit(1)
}
const line = String(value).trim()
if (line === 'docs-only') process.exit(0)

const named = line.replace(/^camel-read\//, '').replace(/\.lane$/, '')
if (!/^[0-9a-f]{7,40}$/.test(named)) {
    console.log(`the Lane-Reading line reads "${line}"; it has to name the record the tool wrote, as camel-read/<lane tip sha>`)
    process.exit(1)
}
const common = path.isAbsolute(commonArg) ? commonArg : path.resolve(tree, commonArg)
const candidates = [path.join(common, 'camel-read', `${named}.lane`), path.join(common, 'camel-read', named)]
const file = candidates.find((one) => fs.existsSync(one))
if (!file) {
    console.log(`there is no record camel-read/${named}: the tool writes one when the lane reads its own tip, and a line that names a record nobody wrote is a line no run stands behind`)
    process.exit(1)
}
const text = fs.readFileSync(file, 'utf8')
const field = (key) => {
    const found = new RegExp(`^${key}=(.*)$`, 'm').exec(text)
    return found ? found[1].trim() : ''
}
const fresh = field('new')
if (fresh !== '0') {
    const count = fresh === '' ? 'nothing (the record does not say)' : fresh
    console.log(`the record camel-read/${named} says new=${count}; a lane hands in a reading with new=0, and the reds it carries are the ones the newest promotion lists`)
    process.exit(1)
}
const baseField = field('base')
// A run records the base it was given, which may be a ref (`origin/integration`) rather than a sha:
// the check resolves it in this tree, and a base that cannot be resolved is a base nobody can point at.
let base = baseField
if (!/^[0-9a-f]{7,40}$/.test(baseField)) {
    const resolved = spawnSync('git', ['-C', tree, 'rev-parse', '--verify', '--quiet', `${baseField}^{commit}`], { encoding: 'utf8' })
    base = resolved.status === 0 ? resolved.stdout.trim() : ''
}
if (!/^[0-9a-f]{7,40}$/.test(base)) {
    console.log(`the record camel-read/${named} names no base; a reading is taken against a base commit, and without it nobody can say which tip it measured`)
    process.exit(1)
}
const newest = newestPromotion(tree)
if (!newest) process.exit(0)
const ancestor = spawnSync('git', ['-C', tree, 'merge-base', '--is-ancestor', newest.tip, base], { encoding: 'utf8' })
if (ancestor.status !== 0) {
    console.log(`the record camel-read/${named} was taken on a base behind the newest promotion ${newest.n} (${newest.tip.slice(0, 12)}): rebase the lane onto that tip, read it there and hand the new record in`)
    process.exit(1)
}
process.exit(0)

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