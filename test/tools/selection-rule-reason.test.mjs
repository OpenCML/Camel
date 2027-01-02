// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A selection reason names the rule that reached the file.
 *
 * `scripts/coverage-table.mjs` reads a row's pattern out of the reason -- `rule <path> -> <plan>`, or
 * `directory rule <path> -> ...`, or `self rule` for a file that names itself -- and stops with "its
 * reason names no rule path" when a selected file's reason has none. So a reason that reports only
 * which *kind* of rule fired leaves the coverage table without a pattern, and the table cannot be
 * regenerated at all.
 *
 * The rules that apply to every file of a kind (`alsoEverywhere` in `test/plan-selection.json`) are
 * one such kind. They have no path prefix; what identifies them is the suffix they take, and their
 * reasons carry it in the same shape as the rules matched by path. This holds that shape, and holds
 * the shape of every other reason with it: a hit that names no rule is a failure wherever it appears.
 *
 * It also holds that a changed case is read by every plan that runs it. The path of a case names the
 * plan that mirrors its directory, and a case is often run by a plan somewhere else.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { caseInputFiles, excludedByRule, loadSelectionRules, plansForChanges } from '../runner.mjs'

const FRONTEND = 'feat/parse/frontend.plan.toml'

const checks = []
const check = (name, holds, detail = '') => checks.push({ name, holds: Boolean(holds), detail })

/**
 * One hit of a reason, as `plansForChanges` writes it: the rule that reached the file, and what it
 * selected. A hit without a rule path is one the coverage table cannot turn into a pattern; `self
 * rule` is the one shape whose rule *is* the changed file, so it names no path and needs none.
 */
const SHAPES = [
    /^directory rule \S+ -> /,
    /^rule \S+ -> /,
    /^every-file rule \S+ -> /,
    /^self rule -> /,
    /^case input -> /,
]
const namesARule = (hit) => SHAPES.some((shape) => shape.test(hit))

const hitsOf = (reason) => reason.slice(reason.indexOf(': ') + 2).split('; ')

// A `.cml` change: the front-end AST record reads every `.cml` outside the record dirs,
// which is what the every-file rule is for.
const astReason = plansForChanges(['benchmarks/rq2/x.cml'])
const astHits = astReason ? hitsOf(astReason.reasons[0]) : []
check(
    'a .cml change selects the AST record plan, and its reason names the rule that took the file',
    astReason !== null && astReason.names.includes(FRONTEND) && astHits.some((hit) => namesARule(hit)),
    JSON.stringify(astReason && astReason.reasons),
)

// The first rule that names a path takes it, so the rule for one table under `src/kernel/` has to
// stand before the wide rule of that directory: a table of examples is read by two plans, not by
// most of the fast layer.
const pins = plansForChanges(['src/kernel/diagnostics/examples.tsv'])
check(
    'the diagnostics tables are taken by their own rule, not by the wide kernel rule',
    pins !== null && pins.names.length === 2 && !pins.names.includes('feat/compile'),
    JSON.stringify(pins && pins.names),
)

// A test-only pass is reached by its name alone: the plans that name one, and no whole directory.
const testPass = plansForChanges(['test/passes/test/commit_checks.cpp'])
check(
    'a test-only pass selects the plans that name one, and no directory of plans beside smoke',
    testPass !== null &&
        testPass.names.includes('feat/opt/commit_checks.plan.toml') &&
        testPass.names.every((name) => name === 'smoke' || name.endsWith('.plan.toml')),
    JSON.stringify(testPass && testPass.names),
)

const everyFile = astHits.find((hit) => hit.includes(FRONTEND) && /^rule \S+ -> /.test(hit))
const pattern = everyFile ? (/^(?:every-file |)rule (\S+) -> /.exec(everyFile) || [])[1] : null
check(
    'the reason of the every-file rule carries the pattern that identifies it, not only its kind',
    pattern === '.cml',
    JSON.stringify(everyFile),
)

// The every-file rule is scoped by its suffix: a file of another kind gets no such reason.
const textReason = plansForChanges(['benchmarks/rq2/x.txt'])
check(
    'a file the rule does not take gets no every-file reason',
    textReason === null || !textReason.reasons.some((reason) => reason.includes('(every file of that kind)')),
    JSON.stringify(textReason && textReason.reasons),
)

// Every reason of a mixed selection: no hit may be left without a rule.
const mixed = [
    'benchmarks/rq2/x.cml',
    'src/stdlib/std.cml',
    'test/cases/parse/constructs/constas.cml',
    'test/plans/feat/parse/frontend.plan.toml',
    'docs/test-plans.md',
    'scripts/test.js',
]
const mixedSelection = plansForChanges(mixed)
const withoutRule = (mixedSelection ? mixedSelection.reasons : [])
    .flatMap((reason) => hitsOf(reason).filter((hit) => !namesARule(hit)).map((hit) => `${reason.slice(0, reason.indexOf(': '))}: ${hit}`))
check(
    `every reason of a ${mixed.length}-file selection names its rule`,
    mixedSelection !== null && withoutRule.length === 0,
    withoutRule.join('\n'),
)

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const relative = (file) => path.relative(root, file).replace(/\\/g, '/')
const rules = loadSelectionRules()
const unread = []
for (const [file, plans] of caseInputFiles()) {
    if (excludedByRule(rules, relative(file))) continue
    const selection = plansForChanges([relative(file)])
    const targets = selection ? selection.targets.map((target) => path.resolve(target)) : []
    for (const plan of plans) {
        if (excludedByRule(rules, relative(plan))) continue
        if (targets.some((target) => plan === target || plan.startsWith(target + path.sep))) continue
        unread.push(`${relative(file)}: not read by ${relative(plan)}`)
    }
}
check('a changed case selects every plan that names it', unread.length === 0, unread.join('\n'))

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`selection-rule-reason: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)