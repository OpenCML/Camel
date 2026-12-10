// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The rules that judge pure test-running time: `test-time-over` (a merge reading past 15 minutes of
// test phase, a promotion past 30) and `run-flagged` (a run the 30-minute cap ended, an approved
// full-tier or stress run). The build and the queue are context in the text and never count.

import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const plugin = path.resolve(here, '../../internal/tools/camel-oversight')
const { RULES, DEFAULT_LIMITS } = await import(pathToFileURL(path.join(plugin, 'rules.js')).href)
// The runner enforces the cap and the plugin reports it: the two have to name the same number.
const { TEST_CAP_MINUTES } = await import(pathToFileURL(path.resolve(here, 'run-tests.mjs')).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}

const rule = RULES.find((r) => r.id === 'test-time-over')
const flagged = RULES.find((r) => r.id === 'run-flagged')
const run = (extra) => ({ runId: 'r1', phase: 'plan', worktree: 'wt-seat', branch: 'lane/x', kind: 'merge', testSeconds: 0, buildSeconds: 0, queueSeconds: 0, ...extra })
const read = (runs, extra = {}) => ({ m: { panel: { running: runs, flagged: [], ...extra } }, limits: DEFAULT_LIMITS })

check('the limits sit with the others', DEFAULT_LIMITS.mergeTestMinutes === 15 && DEFAULT_LIMITS.promoteTestMinutes === 30 && DEFAULT_LIMITS.testCapMinutes === TEST_CAP_MINUTES)
check('the rule is urgent and tells the decision-maker per run', rule.level === 'urgent')

// ---- merge: 15 minutes -------------------------------------------------------------------------
{
    const over = rule.check(read([run({ testSeconds: 16 * 60 })]))
    check('a merge reading past 15 test minutes fires', over !== null && over.text.includes('合并') && over.text.includes('16 分钟') && over.text.includes('15 分钟'), over && over.text)
    check('the text names the run', over.text.includes('wt-seat') && over.text.includes('lane/x'))
    check('the warning goes to the decision-maker as one tell per run', over.tells.length === 1 && over.tells[0].key === 'r1')
    check('a merge reading under 15 minutes is silent', rule.check(read([run({ testSeconds: 14 * 60 })])) === null)
    check('a run that has left the plan phase is not judged by the layer limit', rule.check(read([run({ testSeconds: 16 * 60, phase: 'checks' })])) === null)
    check('a reading with no test phase yet is silent', rule.check(read([run({ testSeconds: null })])) === null)
}

// ---- promotion: 30 minutes --------------------------------------------------------------------
{
    const over = rule.check(read([run({ kind: 'promote', testSeconds: 31 * 60 })]))
    check('a promotion past 30 test minutes fires', over !== null && over.text.includes('晋级') && over.text.includes('30 分钟'), over && over.text)
    check('a promotion under 30 minutes is silent', rule.check(read([run({ kind: 'promote', testSeconds: 29 * 60 })])) === null)
}

// ---- the two thresholds differ -------------------------------------------------------------------
{
    const twenty = 20 * 60
    check('20 test minutes fire for a merge', rule.check(read([run({ testSeconds: twenty })])) !== null)
    check('20 test minutes do not fire for a promotion', rule.check(read([run({ kind: 'promote', testSeconds: twenty })])) === null)
}

// ---- build and queue do not count -------------------------------------------------------------
{
    const slowBuild = run({ testSeconds: 5 * 60, buildSeconds: 50 * 60, queueSeconds: 40 * 60 })
    check('a long build and queue with a short test phase stay silent', rule.check(read([slowBuild])) === null)
    const both = rule.check(read([run({ testSeconds: 20 * 60, buildSeconds: 600, queueSeconds: 120 })]))
    check('build and queue seconds appear as context when it fires', both.text.includes('构建 600 秒') && both.text.includes('排队 120 秒'), both.text)
    check('a lane run is never judged by these limits', rule.check(read([run({ kind: 'lane', testSeconds: 3 * 3600 })])) === null)
    check('a row with no kind is never judged', rule.check(read([run({ kind: null, testSeconds: 3 * 3600 })])) === null)
}

// ---- one key per run -----------------------------------------------------------------------------
{
    const a = rule.check(read([run({ testSeconds: 16 * 60 })]))
    const b = rule.check(read([run({ testSeconds: 25 * 60 })]))
    check('the key does not move as the minutes grow, so it is told once', a.key === b.key && a.tells[0].key === b.tells[0].key)
    const two = rule.check(read([run({ testSeconds: 16 * 60 }), run({ runId: 'r2', worktree: 'wt-other', testSeconds: 17 * 60 })]))
    check('each run over its limit gets its own tell', two.tells.map((t) => t.key).sort().join() === 'r1,r2')
}

// ---- the cap and the approval, written to the tell stream ---------------------------------
{
    const none = flagged.check({ m: { panel: { running: [], flagged: [] } }, limits: DEFAULT_LIMITS })
    check('no flagged run, no alert', none === null)
    const capped = flagged.check({ m: { panel: { running: [], flagged: [{ runId: 'r9', worktree: 'wt-a', branch: 'lane/y', capped: true, cappedUnrun: 12, approvedBy: null }] } }, limits: DEFAULT_LIMITS })
    check('a capped run says so in the agreed words', capped.tells[0].text === '测试运行超过 30 分钟已截断：wt-a / lane/y，未跑 12 项', capped.tells[0].text)
    check('the capped run is told once, keyed by run', capped.tells[0].key === 'r9:capped' && flagged.level === 'urgent')
    const approved = flagged.check({ m: { panel: { running: [], flagged: [{ runId: 'r8', worktree: 'wt-b', branch: null, capped: false, approvedBy: 'D-1202-340' }] } }, limits: DEFAULT_LIMITS })
    check('an approved full-tier run is announced with its approval id', approved.tells[0].text.includes('D-1202-340') && approved.tells[0].key === 'r8:approved', approved.tells[0].text)
}

console.log(`${checks - failed}/${checks} checks passed`)
process.exit(failed === 0 ? 0 : 1)
