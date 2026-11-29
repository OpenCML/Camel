// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Counts the negative tests that pin only `expect_exit` and nothing about the diagnostic.
 *
 * The number this prints is the one a decision needs: how many negative cases would still pass if the
 * diagnostic they provoke turned into a different one, or into none at all. A case counts as negative when
 * its `kind` is `negative`, inherited from `[defaults]` the way the plan format says; it counts as pinned
 * when it carries `expect_diagnostic_name`, `expect_stderr_contains` or `expect_stderr_exact`, also
 * inherited. Everything else is read line by line, one section at a time -- a plan file is a sequence of
 * `[defaults]` and `[[tests]]` blocks, and a regular expression over the whole text either loses the
 * inheritance or counts the same `kind` line twice.
 *
 * Usage:
 *   node scripts/negative-tests-without-a-diagnostic.mjs            one line per directory, then a total
 *   node scripts/negative-tests-without-a-diagnostic.mjs --tsv      one row per test, for a spreadsheet
 *   node scripts/negative-tests-without-a-diagnostic.mjs --list     one line per test
 */

import fs from 'node:fs'
import path from 'node:path'

const PLAN_ROOT = path.join(process.cwd(), 'test', 'plans')
const PIN_FIELDS = ['expect_diagnostic_name', 'expect_stderr_contains', 'expect_stderr_exact']

const args = new Set(process.argv.slice(2))
const tsv = args.has('--tsv')
const list = args.has('--list')

const keyOf = (line) => {
    const m = /^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=/.exec(line)
    return m === null ? null : m[1]
}

const plans = []
const walk = (dir) => {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(full)
        else if (entry.name.endsWith('.toml')) plans.push(full)
    }
}
walk(PLAN_ROOT)
plans.sort()

const rows = []
let negative = 0

for (const file of plans) {
    const lines = fs.readFileSync(file, 'utf8').split(/\r?\n/)
    const planTierLine = lines.find((line) => /^\s*tier\s*=/.exec(line) !== null)
    // An old label is read as `fast` (test/tools/run-tests.mjs#TIERS and #testTier): the five tier
    // names are the whole set, and a plan carrying `feat`, `smoke` or `benchmark` runs in the fast layer.
    const declared = planTierLine === undefined ? 'fast' : planTierLine.split('=')[1].trim().replace(/^"|"$/g, '')
    const tier = ['smoke', 'feat', 'benchmark'].includes(declared) ? 'fast' : declared


    let section = 'top'
    let defaults = { kind: null, pinned: false }
    let test = null

    const finish = () => {
        if (test === null) return
        const kind = test.kind ?? defaults.kind
        const pinned = test.pinned || defaults.pinned
        if (kind === 'negative') {
            negative += 1
            if (!pinned) {
                rows.push({
                    plan: path.relative(path.join(process.cwd(), 'test', 'plans'), file).split(path.sep).join('/'),
                    test: test.name ?? '(unnamed)',
                    tier,
                    line: test.line,
                })
            }
        }
        test = null
    }

    for (let i = 0; i < lines.length; i += 1) {
        const line = lines[i]
        const trimmed = line.trim()
        if (trimmed.startsWith('[')) {
            finish()
            if (/^\[defaults\]/.exec(trimmed) !== null) {
                section = 'defaults'
                defaults = { kind: null, pinned: false }
            } else if (/^\[\[tests\]\]/.exec(trimmed) !== null) {
                section = 'test'
                test = { name: null, kind: null, pinned: false, line: i + 1 }
            } else {
                section = 'other'
            }
            continue
        }
        const key = keyOf(line)
        if (key === null) continue
        const value = line.split('=').slice(1).join('=').trim()
        const plain = value.replace(/^"|"$/g, '')
        if (section === 'defaults') {
            if (key === 'kind') defaults.kind = plain
            else if (PIN_FIELDS.includes(key)) defaults.pinned = true
        } else if (section === 'test' && test !== null) {
            if (key === 'name') test.name = plain
            else if (key === 'kind') test.kind = plain
            else if (PIN_FIELDS.includes(key)) test.pinned = true
        }
    }
    finish()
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
