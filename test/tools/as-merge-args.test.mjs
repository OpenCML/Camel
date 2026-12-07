// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What `-AsMerge` refuses beside it, and what it lets through.
 *
 * `-AsMerge` is one reading: the plans, the back ends and the layer are the merge selection's own. A
 * parameter that cannot change what that reading covers used to be accepted and dropped in silence,
 * so a transcript that looked like a normal run could report a layer nobody asked for -- a lane that
 * named `-Tier fast` while the merge reading took `fast,slow` read the widening nowhere.
 *
 * Two things are measured, both without a host:
 *
 *   1. the decision itself, through `Get-CamelAsMergeArgRefusal` (dot-sourced from
 *      `internal/tools/camel-remote-args.ps1`): which parameters it refuses, which it lets through,
 *      and that a `-Tier` naming the merge layer's own set is accepted while another set is not;
 *   2. four real invocations of `camel-remote.ps1`, for the exit code and the sentence a lane sees.
 *      Three are refusals; the fourth (`-Tier <the merge layer> -UpdateGolden`) is refused for the
 *      recording instead of the layer, which is what proves the layer itself passed.
 *
 * The layer is taken from `scripts/lib/merge-selection.mjs` -- the same file the tool asks -- so a
 * change of `MERGE_TIER` moves this test and that refusal together.
 *
 * Exit: 0 when every check holds, 1 when one does not (and 0 with a skip note when `pwsh` is absent).
 */
import os from 'node:os'
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { MERGE_TIER } from '../../scripts/lib/merge-selection.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..')
const ARGS_HELPER = path.join(REPO_ROOT, 'internal', 'tools', 'camel-remote-args.ps1')
const TOOL = path.join(REPO_ROOT, 'internal', 'tools', 'camel-remote.ps1')

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function finish() {
    const failed = checks.filter((one) => !one.holds)
    for (const one of failed) {
        console.log(`FAIL  ${one.name}`)
        const lines = String(one.detail).split('\n').filter(Boolean).slice(0, 6)
        for (const line of lines) console.log(`      ${line}`)
    }
    console.log(`as-merge-args: ${checks.length} checks, ${failed.length} failed`)
    process.exit(failed.length === 0 ? 0 : 1)
}

const probe = spawnSync('pwsh', ['-NoProfile', '-Command', '$PSVersionTable.PSVersion.Major'], { encoding: 'utf8' })
if (probe.status !== 0) {
    console.error(`no pwsh on this host (${path.basename(probe.error ? probe.error.message : 'exit ' + probe.status)}): camel-remote.ps1 has nothing to answer`)
    console.log('as-merge-args: 0 checks, 0 failed (skipped)')
    process.exit(0)
}

// --- 1. the decision, in one pwsh run ---------------------------------------
const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'as-merge-args-'))
const decisionScript = path.join(scratch, 'decide.ps1')
const psQuote = (text) => `'${String(text).replace(/'/g, "''")}'`
const layer = MERGE_TIER
fs.writeFileSync(
    decisionScript,
    [
        `. ${psQuote(ARGS_HELPER)}`,
        `$layer = Get-CamelAsMergeLayer -Path ${psQuote(REPO_ROOT)}`,
        '$cases = [ordered]@{}',
        `$cases['none'] = Get-CamelAsMergeArgRefusal -MergeLayer $layer`,
        `$cases['plan'] = Get-CamelAsMergeArgRefusal -Plan @('test/plans/smoke') -MergeLayer $layer`,
        `$cases['changed'] = Get-CamelAsMergeArgRefusal -Changed $true -MergeLayer $layer`,
        `$cases['tier-all'] = Get-CamelAsMergeArgRefusal -TierNamed $true -Tier 'all' -MergeLayer $layer`,
        `$cases['tier-fast'] = Get-CamelAsMergeArgRefusal -TierNamed $true -Tier 'fast' -MergeLayer ${psQuote(layer)}`,
        `$cases['tier-same-other-order'] = Get-CamelAsMergeArgRefusal -TierNamed $true -Tier 'slow,fast' -MergeLayer ${psQuote(layer)}`,
        `$cases['tier-same'] = Get-CamelAsMergeArgRefusal -TierNamed $true -Tier ${psQuote(layer)} -MergeLayer ${psQuote(layer)}`,
        `$cases['tier-no-layer'] = Get-CamelAsMergeArgRefusal -TierNamed $true -Tier 'all' -MergeLayer ''`,
        `$cases['golden'] = Get-CamelAsMergeArgRefusal -UpdateGolden $true -MergeLayer $layer`,
        `$cases['entry'] = Get-CamelAsMergeArgRefusal -Entry @('one') -MergeLayer $layer`,
        `$cases['ast'] = Get-CamelAsMergeArgRefusal -UpdateAstHashes $true -MergeLayer $layer`,
        `$cases['ast-only'] = Get-CamelAsMergeArgRefusal -AstOnly @('a.cml') -MergeLayer $layer`,
        `$cases['ast-drop'] = Get-CamelAsMergeArgRefusal -AstDrop @('a.cml') -MergeLayer $layer`,
        `$cases['fetch'] = Get-CamelAsMergeArgRefusal -FetchFileNamed $true -MergeLayer $layer`,
        `$cases['from-this-run'] = Get-CamelAsMergeArgRefusal -FromThisRun $true -MergeLayer $layer`,
        `$cases['clean'] = Get-CamelAsMergeArgRefusal -Clean $true -MergeLayer $layer`,
        `$cases['cancel-checkout'] = Get-CamelAsMergeArgRefusal -CancelCheckout 'other' -MergeLayer $layer`,
        `[ordered]@{ layer = $layer; cases = $cases } | ConvertTo-Json -Compress -Depth 4`,
    ].join('\n'),
)
const decided = spawnSync('pwsh', ['-NoProfile', '-File', decisionScript], { encoding: 'utf8' })
let decision = null
try {
    decision = JSON.parse(String(decided.stdout || 'null'))
} catch {
    decision = null
}
check('the decision script answers', decision !== null && typeof decision.layer === 'string', String(decided.stdout) + String(decided.stderr))
if (decision === null || typeof decision.layer !== 'string') finish()

check('the layer is read from merge-selection.mjs, not copied here', decision.layer === layer && layer.length > 0, `layer=${decision.layer} mergeTier=${layer}`)
check('nothing beside -AsMerge is allowed through', decision.cases.none === '', decision.cases.none)
check('-Plan is refused', /excludes -Plan/.test(decision.cases.plan), decision.cases.plan)
check('-Changed is refused', /excludes -Plan/.test(decision.cases.changed), decision.cases.changed)
check('-Tier all is refused and names the whole-layer form', /-Tier 'all' names another one/.test(decision.cases['tier-all']) && /-Tier all -Backends all/.test(decision.cases['tier-all']), decision.cases['tier-all'])
check('-Tier fast is refused when the merge reading is not fast alone', /names another one/.test(decision.cases['tier-fast']), decision.cases['tier-fast'])
check('the same layer set in another order is allowed', decision.cases['tier-same-other-order'] === '', decision.cases['tier-same-other-order'])
check('the merge layer itself is allowed', decision.cases['tier-same'] === '', decision.cases['tier-same'])
check('a layer that cannot be read refuses a named -Tier instead of guessing', /this tree cannot say which one it is/.test(decision.cases['tier-no-layer']), decision.cases['tier-no-layer'])
check('-UpdateGolden is refused', /-UpdateGolden writes a golden and -Entry narrows a reading/.test(decision.cases.golden), decision.cases.golden)
check('-Entry is refused', /-UpdateGolden writes a golden and -Entry narrows a reading/.test(decision.cases.entry), decision.cases.entry)
check('-UpdateAstHashes is refused', /-UpdateAstHashes, -AstOnly and -AstDrop/.test(decision.cases.ast), decision.cases.ast)
check('-AstOnly is refused', /-UpdateAstHashes, -AstOnly and -AstDrop/.test(decision.cases['ast-only']), decision.cases['ast-only'])
check('-AstDrop is refused', /-UpdateAstHashes, -AstOnly and -AstDrop/.test(decision.cases['ast-drop']), decision.cases['ast-drop'])
check('-FetchFile is refused', /-FetchFile and -FromThisRun/.test(decision.cases.fetch), decision.cases.fetch)
check('-FromThisRun is refused', /-FetchFile and -FromThisRun/.test(decision.cases['from-this-run']), decision.cases['from-this-run'])
check('-Clean is refused', /-Clean, -Cancel and -CancelCheckout/.test(decision.cases.clean), decision.cases.clean)
check('-CancelCheckout is refused', /-Clean, -Cancel and -CancelCheckout/.test(decision.cases['cancel-checkout']), decision.cases['cancel-checkout'])

// --- 2. what a lane actually sees -------------------------------------------
function runTool(args) {
    const run = spawnSync('pwsh', ['-NoProfile', '-File', TOOL, '-Path', REPO_ROOT, ...args], {
        encoding: 'utf8',
        cwd: REPO_ROOT,
        timeout: 120000,
    })
    return { status: run.status, said: `${run.stdout || ''}\n${run.stderr || ''}` }
}

const tierAll = runTool(['-AsMerge', '-Tier', 'all'])
check('-AsMerge -Tier all: exit 2 and the sentence', tierAll.status === 2 && /-AsMerge reads the layer the merge selection names/.test(tierAll.said) && /-Tier 'all' names another one/.test(tierAll.said), `${tierAll.status}\n${tierAll.said}`)

const tierFast = runTool(['-AsMerge', '-Tier', 'fast'])
check('-AsMerge -Tier fast: refused, naming the layer the merge reading takes', tierFast.status === 2 && new RegExp(`\\(${layer.replace(/,/g, ',')}\\)`).test(tierFast.said) && /-Tier 'fast' names another one/.test(tierFast.said), `${tierFast.status}\n${tierFast.said}`)

const golden = runTool(['-AsMerge', '-Tier', layer, '-UpdateGolden'])
check('-AsMerge -Tier <merge layer> -UpdateGolden: the layer passes, the recording is refused', golden.status === 2 && /-UpdateGolden writes a golden and -Entry narrows a reading/.test(golden.said) && !/-Tier '.*' names another one/.test(golden.said), `${golden.status}\n${golden.said}`)

const plan = runTool(['-AsMerge', '-Plan', 'test/plans/smoke'])
check('-AsMerge -Plan: exit 2 and the sentence', plan.status === 2 && /excludes -Plan and -Changed/.test(plan.said), `${plan.status}\n${plan.said}`)

// --- 3. the same defect outside -AsMerge ------------------------------------
// Parameters of a test run, given to a run with no test in it: accepted and carried nowhere before,
// refused now. These three are the audit's own cases and cost one invocation each.
const backends = runTool(['-Backends', 'fvm'])
check('-Backends with no plan run: exit 2 and the sentence', backends.status === 2 && /-Backends names the back ends a plan run keeps/.test(backends.said), `${backends.status}\n${backends.said}`)

const env = runTool(['-Env', 'CAMEL_ALLOCSHIM_SITES=a.cpp:12'])
check('-Env with no plan run: exit 2 and the sentence', env.status === 2 && /-Env sets the environment of the test run/.test(env.said), `${env.status}\n${env.said}`)

const cancelCheckout = runTool(['-CancelCheckout', 'other'])
check('-CancelCheckout without -Cancel: exit 2 and the sentence', cancelCheckout.status === 2 && /-CancelCheckout names the checkout -Cancel acts on/.test(cancelCheckout.said), `${cancelCheckout.status}\n${cancelCheckout.said}`)

fs.rmSync(scratch, { recursive: true, force: true })
finish()