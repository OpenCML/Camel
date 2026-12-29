// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `--backends` value a run forwards.
 *
 * The ask is forwarded as given, and "no ask at all" is `null`. What a `--changed` run adds when the
 * caller named no back end is the selection's answer (`backendsForChanges`): every back end when the
 * change touches a path one is implemented in, nothing otherwise. Whether a reading record also
 * wrote `backends_read=` / `backends_covered=` beside a `backends=` line is not decided here either:
 * that record form (the `.lane` file) is gone -- a reading's record is one text, made from the
 * summary, and the summary keeps the names it ran (`scripts/lib/read-record.mjs`).
 *
 * Run with `node test/tools/multi-backend-records.test.mjs`.
 */

import { backendsAskedIn, changedRunBackends } from '../runner.mjs'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

// `--backends` is read as the ask in both spellings; no ask is `null`.
{
    check('--backends=a,b is read as the ask', backendsAskedIn(['--tier', 'fast', '--backends=nvm,fvm']) === 'nvm,fvm', String(backendsAskedIn(['--tier', 'fast', '--backends=nvm,fvm'])))
    check('--backends a,b is read as the ask', backendsAskedIn(['--backends', 'nvm,fvm', '--tier', 'fast']) === 'nvm,fvm', String(backendsAskedIn(['--backends', 'nvm,fvm'])))
    check('no --backends reads as no ask', backendsAskedIn(['--tier', 'fast']) === null, String(backendsAskedIn(['--tier', 'fast'])))
}

// `--changed` with no list reads what the change touches; a list the caller gave stands.
{
    const nvm = ['docs/test-plans.md', 'src/stdlib/std/nvm/nodevm.cpp']
    const widened = changedRunBackends(['--tier', 'fast'], nvm)
    check(
        'a changed run over a back end\'s sources reads every back end and says which path asked',
        widened !== null && widened.args.join(' ') === '--backends all' && widened.why.includes('src/stdlib/std/nvm/nodevm.cpp (nvm)'),
        JSON.stringify(widened),
    )
    check('a changed run that touches no back end keeps the default', changedRunBackends(['--tier', 'fast'], ['docs/test-plans.md']) === null)
    check('a changed run keeps the list the caller gave', changedRunBackends(['--backends', 'fvm'], nvm) === null)
}

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`multi-backend-records: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)
