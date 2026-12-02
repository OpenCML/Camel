// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a reading records about the back ends it read, and what `--as-merge` forwards.
 *
 * Two things are decided here with fixed text and fixed arguments, so neither needs a host, a build or
 * `pwsh`: (1) the record's `backends_read=` / `backends_covered=` lines, beside a `backends=` line whose
 * old meaning (absent = every back end) must not change; (2) the `--backends` value an `--as-merge` run
 * forwards, which used to be replaced in silence by the merge selection's own answer.
 *
 * Run with `node test/tools/multi-backend-records.test.mjs`.
 */

import { formatLaneRecord, parseLaneRecord } from '../../scripts/lib/own-reading.mjs'
import { asMergeBackends, backendsAskedIn } from '../runner.mjs'

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const base = {
    commit: 'c0ffee',
    tree: 't0',
    mode: 'merge',
    base: 'b0',
    dirty: 0,
    cases: 'whole',
    plans: ['test/plans/smoke'],
    tier: 'fast',
    total: 6,
    pass: 6,
    fail: 0,
    reds: [],
}
const lines = (record) => formatLaneRecord(record).split('\n').filter((line) => line.startsWith('backends'))

// 1. A limit that chose two of four: both the old field and the countable pair, and the pair is read back.
{
    const text = formatLaneRecord({ ...base, backends: ['nvm', 'fvm'], backendsRead: ['fvm', 'nvm'], backendsCovered: 2 })
    const only = lines({ ...base, backends: ['nvm', 'fvm'] })
    check('a limited record writes backends= as before', only.includes('backends=nvm,fvm'), only.join(' | '))
    check('a limited record writes backends_read=', text.includes('backends_read=fvm,nvm'), text)
    check('a limited record writes backends_covered=2', text.includes('backends_covered=2'), text)
    const back = parseLaneRecord(text)
    check('the pair is read back', back.backendsRead?.join(',') === 'fvm,nvm' && back.backendsCovered === 2, JSON.stringify(back))
}

// 2. A run that read every back end: `backends=` stays absent (old meaning), the names are written out.
{
    const text = formatLaneRecord({ ...base, backends: null, backendsRead: ['fvm', 'inline_jit', 'nvm', 'prl'], backendsCovered: 4 })
    check('an every-back-end record has no backends= line', !text.includes('\nbackends='), text)
    check('an every-back-end record names them', text.includes('backends_read=fvm,inline_jit,nvm,prl'), text)
    check('an every-back-end record counts four', text.includes('backends_covered=4'), text)
    const back = parseLaneRecord(text)
    check('parsed: every back end reads as null plus four names', back.backends === null && back.backendsCovered === 4, JSON.stringify(back))
}

// 3. A record written before this change, and a run that expanded no case over back ends.
{
    const old = 'commit=c0ffee\ntree=t0\nmode=merge\nbase=b0\ndirty=0\ncases=whole\nplans=test/plans/smoke\nbackends=fvm\ntier=fast\ntotal=6\npass=6\nfail=0\n'
    const back = parseLaneRecord(old)
    check('an old record parses unchanged', back.backends?.join(',') === 'fvm' && back.backendsRead === null && back.backendsCovered === null, JSON.stringify(back))
    const none = formatLaneRecord({ ...base, backends: ['fvm'], backendsRead: null, backendsCovered: null })
    check('a record with no expansion grows no line', !none.includes('backends_read=') && !none.includes('backends_covered='), none)
}

// 4. `--as-merge` forwards the caller's list; the merge's own answer stands in only when none was given.
{
    check(
        'an explicit list is forwarded as given',
        asMergeBackends({ askedBackends: 'nvm,fvm,jit,prl', wantedBackends: ['fvm'] }) === 'nvm,fvm,jit,prl',
        asMergeBackends({ askedBackends: 'nvm,fvm,jit,prl', wantedBackends: ['fvm'] }),
    )
    check(
        'no list means the merge selection decides',
        asMergeBackends({ askedBackends: null, wantedBackends: ['fvm', 'nvm'] }) === 'fvm,nvm',
        asMergeBackends({ askedBackends: null, wantedBackends: ['fvm', 'nvm'] }),
    )
    check('no list and no answer means all', asMergeBackends({ askedBackends: null, wantedBackends: null }) === 'all', asMergeBackends({ askedBackends: null, wantedBackends: null }))
    check('--backends=a,b is read as the ask', backendsAskedIn(['--tier', 'fast', '--backends=nvm,fvm']) === 'nvm,fvm', String(backendsAskedIn(['--tier', 'fast', '--backends=nvm,fvm'])))
    check('--backends a,b is read as the ask', backendsAskedIn(['--backends', 'nvm,fvm', '--tier', 'fast']) === 'nvm,fvm', String(backendsAskedIn(['--backends', 'nvm,fvm'])))
    check('no --backends reads as no ask', backendsAskedIn(['--tier', 'fast']) === null, String(backendsAskedIn(['--tier', 'fast'])))
}

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`multi-backend-records: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)