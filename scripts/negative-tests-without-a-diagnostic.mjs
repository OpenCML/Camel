// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Counts the negative tests that pin only `expect_exit` and nothing about the diagnostic.
 *
 * The number this prints is the one a decision needs: how many negative cases would still pass if the
 * diagnostic they provoke turned into a different one, or into none at all. A case counts as negative when
 * its `kind` is `negative`, inherited from `[defaults]` (the runner's loader merges them); it counts as pinned
 * when it carries `expect_diagnostic_name`, `expect_stderr_contains` or `expect_stderr_exact`, also
 * inherited. Plans are read through the test runner's own loader and tier rule
 * (`test/tools/run-tests.mjs`: `loadPlanEntries`, `testTier`), so this script holds no second copy of either.
 *
 * Usage:
 *   node scripts/negative-tests-without-a-diagnostic.mjs            one line per directory, then a total
 *   node scripts/negative-tests-without-a-diagnostic.mjs --tsv      one row per test, for a spreadsheet
 *   node scripts/negative-tests-without-a-diagnostic.mjs --list     one line per test
 */

import fs from 'node:fs'
import path from 'node:path'

import { loadPlanEntries, planLineOf, testTier } from '../test/tools/run-tests.mjs'

const PLAN_ROOT = path.join(process.cwd(), 'test', 'plans')
const PIN_FIELDS = ['expect_diagnostic_name', 'expect_stderr_contains', 'expect_stderr_exact']

const args = new Set(process.argv.slice(2))
const tsv = args.has('--tsv')
const list = args.has('--list')

const plans = []
const walk = (dir) => {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full)
        else if (entry.name.endsWith('.plan.toml')) plans.push(full)
    }
}
walk(PLAN_ROOT)
plans.sort()

const rows = []
const unread = []
let negative = 0

for (const file of plans) {
    // The runner's own reading of a plan: `[defaults]` already merged into every entry, the tier
    // decided by its `testTier`. A plan the schema rejects has no entries to count, and is listed as
    // unread: a count that skipped it would be smaller than the tree's, and read as the tree's.
    let loaded
    try {
        loaded = loadPlanEntries(file)
    } catch (error) {
        unread.push({ file, why: String(error.message).split('\n')[0] })
        continue
    }
    for (const entry of loaded.entries) {
        if (entry.kind !== 'negative') continue
        negative += 1
        if (PIN_FIELDS.some((field) => entry[field] !== undefined)) continue
        rows.push({
            plan: path.relative(PLAN_ROOT, file).split(path.sep).join('/'),
            test: entry.name ?? '(unnamed)',
            tier: testTier(loaded.doc, entry),
            line: entry.name === undefined ? null : planLineOf(file, `name = "${entry.name}"`),
        })
    }
}

const byDir = new Map()
const byTier = new Map()
for (const row of rows) {
    const group = row.plan.split('/')[0]
    const dirKey = row.plan.split('/').slice(0, -1).join('/')
    byDir.set(dirKey, (byDir.get(dirKey) ?? 0) + 1)
    byTier.set(row.tier, (byTier.get(row.tier) ?? 0) + 1)
    void group
}

if (tsv) {
    console.log(['plan', 'test', 'tier', 'line'].join('\t'))
    for (const row of rows) console.log([row.plan, row.test, row.tier, String(row.line)].join('\t'))
} else if (list) {
    for (const row of rows) console.log(`${row.plan}\t${row.test}\t${row.tier}`)
} else {
    console.log(`negative tests: ${negative}`)
    console.log(`negative tests without a diagnostic: ${rows.length}`)
    console.log('')
    console.log('by directory (offenders):')
    for (const [dir, count] of [...byDir.entries()].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0]))) {
        console.log(`  ${String(count).padStart(5)}  test/plans/${dir}`)
    }
    console.log('')
    console.log('by tier (offenders):')
    for (const [tier, count] of [...byTier.entries()].sort((a, b) => b[1] - a[1] || a[0].localeCompare(b[0]))) {
        console.log(`  ${String(count).padStart(5)}  ${tier}`)
    }
}

// The plans that could not be read, after the figures, on standard error so a `--tsv` or `--list` stream
// stays data. The exit is not 0: the figures above count only the plans that were read.
if (unread.length > 0) {
    for (const one of unread) console.error(`not read: ${path.relative(PLAN_ROOT, one.file).split(path.sep).join('/')}: ${one.why}`)
    console.error(`${unread.length} plan(s) not read; the counts above leave them out`)
    process.exitCode = 1
}
