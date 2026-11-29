// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Every plan the selection rules name must exist.
//
// A rule that names a plan nobody can run selects nothing for the change it was written for, and the
// change is read as covered. The runner refuses such a name when a change reaches it; this reads them
// all, so a plan that was renamed or removed is found when it happens and not when a change first
// reaches the rule. Plan names are relative to test/plans: a directory, or a plan file with or without
// its `.plan.toml` suffix. A directory rule names the prefix under which its path is mirrored, which
// must be a directory.
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const plans = path.join(root, 'test', 'plans')
const doc = JSON.parse(fs.readFileSync(path.join(root, 'test', 'plan-selection.json'), 'utf8'))

const entryName = (entry) => (typeof entry === 'string' ? entry : String(entry?.plan ?? ''))
const resolves = (name) => {
    const base = path.join(plans, ...name.split('/').filter(Boolean))
    return [base, `${base}.plan.toml`].some((candidate) => fs.existsSync(candidate))
}

const missing = []
const named = []
for (const [index, rule] of (doc.rules || []).entries()) {
    for (const entry of rule.plans || []) named.push({ where: `rules[${index}] (${(rule.paths || [])[0] ?? ''})`, name: entryName(entry) })
}
for (const [index, rule] of (doc.directoryRules || []).entries()) {
    const prefix = String(rule.plans || '')
    if (prefix) {
        const dir = path.join(plans, ...prefix.split('/').filter(Boolean))
        if (!fs.existsSync(dir) || !fs.statSync(dir).isDirectory()) missing.push(`directoryRules[${index}] names the directory '${prefix}', which is not under test/plans`)
    }
    for (const entry of rule.also || []) named.push({ where: `directoryRules[${index}] also`, name: entryName(entry) })
}
for (const entry of doc.slowCaseOwners?.entries || []) named.push({ where: 'slowCaseOwners', name: entryName(entry) })
for (const { where, name } of named) {
    if (name && !resolves(name)) missing.push(`${where} names the plan '${name}', which is not under test/plans`)
}

for (const line of missing) console.log(`FAIL  ${line}`)
console.log(`selection-plans-exist: ${named.length} named plans, ${missing.length} missing`)
process.exit(missing.length === 0 ? 0 : 1)
