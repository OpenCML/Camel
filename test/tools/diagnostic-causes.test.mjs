// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Cause chains in the short diagnostic form, and the runner's `expect_cause_name` assertion.
 *
 * Run with `node test/tools/diagnostic-causes.test.mjs`. The parser cases are pure functions of
 * text; the runner cases use `test/tools/selftest/cause` and `tool = "node"`, with an install path
 * that exists only so the run's preflight passes and is never started. No build is needed.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import {
    diagnosticCauseNames,
    diagnosticHasCauseName,
    parseDiagnostics,
} from './run-tests.mjs'

const checks = []
function check(name, holds, detail = '') {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

const stripAnsi = (text) => text.replace(/\x1b\[[0-9;]*m/g, '')
const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const runner = path.join(here, 'run-tests.mjs')
const fixture = path.join(here, 'selftest', 'cause', 'cause.plan.toml')

// ---- the parser, without starting anything ------------------------------------------------
const one = [
    "(main)target.cml:5:1: [Error]: outer (name=RuntimeDiag::UnhandledError, code=0x04000051)",
    "  caused by: SemanticDiag::InvalidTypeArgument: its argument is a rule set held in a variable (generic_variable.cml:19:16)",
].join('\n')
{
    const diagnostics = parseDiagnostics(one)
    const diagnostic = diagnostics[0]
    check('one top-level diagnostic is read', diagnostics.length === 1, JSON.stringify(diagnostics))
    check('its top-level name is still the outer name', diagnostic.name === 'RuntimeDiag::UnhandledError', JSON.stringify(diagnostic))
    check(
        'the indented caused-by line is a cause with name and position',
        diagnostic.cause.name === 'SemanticDiag::InvalidTypeArgument'
            && diagnostic.cause.path === 'generic_variable.cml'
            && diagnostic.cause.line === 19
            && diagnostic.cause.column === 16
            && diagnostic.cause.message === 'its argument is a rule set held in a variable',
        JSON.stringify(diagnostic.cause),
    )
    check(
        'the cause chain names are cause-only; the top-level name is not a cause',
        JSON.stringify(diagnosticCauseNames(diagnostic)) === '["SemanticDiag::InvalidTypeArgument"]'
            && !diagnosticHasCauseName(diagnostic, 'RuntimeDiag::UnhandledError')
            && diagnosticHasCauseName(diagnostic, 'SemanticDiag::InvalidTypeArgument'),
        JSON.stringify(diagnosticCauseNames(diagnostic)),
    )
}

const nested = [
    "(main)nested.cml:1:1: [Error]: outer (name=RuntimeDiag::UnhandledError, code=0x04000051)",
    "  caused by: SemanticDiag::PassWrap: the pass could not be built (wrap.cml:3:4)",
    "    caused by: SemanticDiag::MetricRuleSetNotKnown: the metric cannot be read (generic_variable_metric.cml:15:16)",
    "(main)second.cml:7:2: [Error]: another outer (name=RuntimeDiag::Second, code=0x04000001)",
    "  caused by: SemanticDiag::Other: not this one (other.cml:8:9)",
].join('\n')
{
    const diagnostics = parseDiagnostics(nested)
    check('two top-level diagnostics keep their own blocks', diagnostics.length === 2, JSON.stringify(diagnostics))
    check(
        'a deeper caused-by line is the cause of the cause',
        diagnostics[0].cause.cause.name === 'SemanticDiag::MetricRuleSetNotKnown'
            && diagnostics[0].cause.cause.line === 15
            && diagnostics[0].cause.cause.column === 16,
        JSON.stringify(diagnostics[0].cause),
    )
    check(
        'the chain is walked at every depth',
        JSON.stringify(diagnosticCauseNames(diagnostics[0])) ===
            '["SemanticDiag::PassWrap","SemanticDiag::MetricRuleSetNotKnown"]'
            && diagnosticHasCauseName(diagnostics[0], 'SemanticDiag::PassWrap')
            && diagnosticHasCauseName(diagnostics[0], 'SemanticDiag::MetricRuleSetNotKnown')
            && diagnosticHasCauseName(diagnostics[0], 'SemanticDiag::Other') === false,
        JSON.stringify(diagnosticCauseNames(diagnostics[0])),
    )
    check(
        'a cause line stays with the top-level diagnostic above it',
        diagnostics[1].cause.name === 'SemanticDiag::Other'
            && diagnosticHasCauseName(diagnostics[1], 'SemanticDiag::MetricRuleSetNotKnown') === false,
        JSON.stringify(diagnostics[1]),
    )
}

{
    const noCause = "(main)plain.cml:2:3: [Error]: plain (name=RuntimeDiag::Plain, code=0x04000002)"
    const diagnostics = parseDiagnostics(noCause)
    check(
        'a diagnostic with no cause has no cause chain',
        diagnostics.length === 1 && diagnostics[0].cause === undefined
            && diagnosticCauseNames(diagnostics[0]).length === 0,
        JSON.stringify(diagnostics),
    )
}

{
    const windowsPath = [
        "(main)win.cml:1:1: [Error]: outer (name=RuntimeDiag::UnhandledError, code=0x04000051)",
        "  caused by: SemanticDiag::InvalidTypeArgument: a rule set held in a variable (C:\\work\\generic_variable.cml:19:16)",
    ].join('\n')
    const cause = parseDiagnostics(windowsPath)[0].cause
    check(
        'a drive-letter colon stays in the cause path',
        cause.path === 'C:\\work\\generic_variable.cml' && cause.line === 19 && cause.column === 16,
        JSON.stringify(cause),
    )
}

// ---- expect_cause_name through the runner --------------------------------------------------
const install = fs.mkdtempSync(path.join(os.tmpdir(), 'diagnostic-causes-install-'))
const binDir = path.join(install, 'bin')
fs.mkdirSync(binDir, { recursive: true })
const fakeCamel = path.join(binDir, process.platform === 'win32' ? 'camel.exe' : 'camel')
fs.writeFileSync(fakeCamel, '')
const run = (args) => {
    const proc = spawnSync(process.execPath, [runner, '--camel', fakeCamel, '--jobs', '1', ...args], {
        cwd: repo,
        encoding: 'utf8',
        env: { ...process.env },
    })
    return { status: proc.status, output: stripAnsi(`${proc.stdout}${proc.stderr}`) }
}
const runFixture = run([fixture])
{
    const statuses = {}
    for (const [, status, name] of runFixture.output.matchAll(/^\[(PASS|FAIL|XFAIL|SKIP)\] (\S+)/gm)) {
        statuses[name.split('.').pop()] = status
    }
    const expected = {
        cause_ok: 'PASS',
        cause_nested_ok: 'PASS',
        cause_top_level_not_cause: 'FAIL',
        cause_wrong: 'FAIL',
        cause_requires_matching_top_level: 'FAIL',
        cause_missing: 'FAIL',
    }
    for (const [name, status] of Object.entries(expected)) {
        check(
            `expect_cause_name: ${name} is ${status}`,
            statuses[name] === status,
            `got ${statuses[name]}; ${runFixture.output}`,
        )
    }
    check(
        'the runner exits red on a fixture with deliberate failures',
        runFixture.status === 1,
        `${runFixture.status}; ${runFixture.output}`,
    )
    check(
        'a top-level name is not accepted as a cause',
        runFixture.output.includes('cause RuntimeDiag::UnhandledError'),
        runFixture.output,
    )
    check(
        'a wrong cause name names the missing cause',
        runFixture.output.includes('cause SemanticDiag::NotThere'),
        runFixture.output,
    )
    check(
        'the cause is pinned under the matching top-level diagnostic, not another one',
        runFixture.output.includes('RuntimeDiag::SomethingElse')
            && runFixture.output.includes('cause SemanticDiag::InvalidTypeArgument'),
        runFixture.output,
    )
}

{
    const badPlan = path.join(install, 'bad-cause-type.plan.toml')
    fs.writeFileSync(
        badPlan,
        [
            'id = "diagnostic-causes.bad-type"',
            'order = 1',
            'tier = "fast"',
            '',
            '[[tests]]',
            'name = "bad_cause_type"',
            'kind = "behavior"',
            'tool = "node"',
            'case = "nothing.mjs"',
            'args = ["${case}"]',
            'expect_cause_name = 5',
        ].join('\n') + '\n',
    )
    const bad = run([badPlan])
    check(
        'expect_cause_name refuses a non-string where the plan is read',
        bad.status === 1 && bad.output.includes('expect_cause_name must be a string'),
        `${bad.status}; ${bad.output}`,
    )
}

fs.rmSync(install, { recursive: true, force: true })

let failed = 0
for (const one of checks) {
    if (!one.holds) failed += 1
    process.stdout.write(`${one.holds ? 'ok  ' : 'FAIL'}  ${one.name}${one.holds ? '' : `\n      ${one.detail}`}\n`)
}
process.stdout.write(`diagnostic-causes: ${checks.length} checks, ${failed} failed\n`)
process.exit(failed === 0 ? 0 : 1)