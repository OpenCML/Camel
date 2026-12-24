// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Self-checks for `camel-auto-cleanup.mjs`: the half-day schedule, the two thresholds, the
 * four-criteria judgement over recorded temporary directories, and the one-line record.
 */
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { run, tick, gate, readPolicy, gitMaintenance } from './camel-auto-cleanup.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const base = fs.mkdtempSync(path.join(os.tmpdir(), 'cleanup-test-base-'))
process.on('exit', () => fs.rmSync(base, { recursive: true, force: true }))
const stateFile = path.join(base, 'state.json')
const logFile = path.join(base, 'runs.log')
const policyFile = path.join(base, 'policy.json')
const old = new Date(Date.now() - 24 * 60 * 60_000)

function policy(overrides = {}) {
    const value = {
        ...readPolicy(path.join(here, 'camel-cleanup-policy.json')),
        alertFreeGb: 0,
        refuseNewBuildsFreeGb: 0,
        testDirIdleMinutes: 120,
        host: '',
        localRoot: base,
        apply: false,
        ...overrides,
    }
    fs.writeFileSync(policyFile, JSON.stringify(value))
    return value
}

function record(registryBase, name, fields) {
    const dir = path.join(registryBase, name)
    fs.mkdirSync(dir, { recursive: true })
    fs.utimesSync(dir, Number(old) / 1000, Number(old) / 1000)
    if (fields === null) return dir
    const registry = path.join(registryBase, '.camel-temp-registry')
    fs.mkdirSync(registry, { recursive: true })
    fs.writeFileSync(
        path.join(registry, `${name}.json`),
        JSON.stringify({ dir, prefix: `${name}-`, creator: 'test', purpose: 'test scratch', pid: 999999, createdAt: old.toISOString(), keep: false, ...fields }),
    )
    return dir
}

// --- 1. the schedule and the 40/15 thresholds ------------------------------------------------
policy({ alertFreeGb: 0 })
let result = tick({ policyFile, stateFile, localRoot: base, noHost: true, spawnRun: false, now: Date.now() })
assert.equal(result.trigger, 'schedule', 'a state with no run starts one')
assert.equal(result.alert, null, 'free above the alert line is not an alert')

policy({ alertFreeGb: 999999, refuseNewBuildsFreeGb: 999999 })
fs.writeFileSync(stateFile, JSON.stringify({ lastRunAt: new Date().toISOString() }))
result = tick({ policyFile, stateFile, localRoot: base, noHost: true, spawnRun: false, now: Date.now() })
assert.equal(result.trigger, null, 'within one hour and just started, no second pass')
assert.ok(result.alert, 'free below the alert line raises one')

fs.writeFileSync(stateFile, JSON.stringify({ lastRunAt: new Date(Date.now() - 61 * 60_000).toISOString(), lastAlertAt: new Date().toISOString() }))
result = tick({ policyFile, stateFile, localRoot: base, noHost: true, spawnRun: false, now: Date.now() })
assert.equal(result.trigger, 'low-disk', 'after one hour a low disk starts a pass')
assert.equal(result.alert, null, 'the alert waits twelve hours before repeating')

policy({ alertFreeGb: 0 })
fs.writeFileSync(stateFile, JSON.stringify({ lastRunAt: new Date(Date.now() - 11 * 60 * 60_000).toISOString() }))
result = tick({ policyFile, stateFile, localRoot: base, noHost: true, spawnRun: false, now: Date.now() })
assert.equal(result.trigger, null, 'eleven hours since the last run is not half a day')
fs.writeFileSync(stateFile, JSON.stringify({ lastRunAt: new Date(Date.now() - 12.1 * 60 * 60_000).toISOString() }))
result = tick({ policyFile, stateFile, localRoot: base, noHost: true, spawnRun: false, now: Date.now() })
assert.equal(result.trigger, 'schedule', 'twelve hours since the last run starts one')

policy({ alertFreeGb: 999999, refuseNewBuildsFreeGb: 999999 })
const refused = gate({ policyFile, localRoot: base, noHost: true })
assert.equal(refused.refuse, true, 'below the refusal line refuses a new build')
policy({ alertFreeGb: 0, refuseNewBuildsFreeGb: 0 })
const allowed = gate({ policyFile, localRoot: base, noHost: true })
assert.equal(allowed.refuse, false, 'above the line allows one')

// --- 2. only recorded, idle, dead-creator scratch is deleted; the rest is skipped ------------
policy()
fs.writeFileSync(stateFile, JSON.stringify({}))
const stale = record(base, 'stale', {})
const kept = record(base, 'kept', { keep: true })
const active = record(base, 'active', { pid: process.pid })
const untracked = record(base, 'untracked', null)
const dry = run({ policyFile, stateFile, logFile, trigger: 'manual', noHost: true, base, apply: false })
assert.equal(dry.candidates, 3, 'three creation records were read')
assert.equal(dry.deleted.length, 0, 'a report-only pass deletes nothing')
assert.ok(fs.existsSync(stale) && fs.existsSync(kept) && fs.existsSync(active) && fs.existsSync(untracked))
const dryWhy = dry.skipped.map((one) => JSON.stringify(one.why)).join('\n')
assert.match(dryWhy, /report-only/, 'the report-only skip is named')
assert.match(dryWhy, /explicit keep/, 'the keep switch is a reason')
assert.match(dryWhy, /creator pid .* alive/, 'a live creator is a reason')

const real = run({ policyFile, stateFile, logFile, trigger: 'manual', noHost: true, base, apply: true })
assert.equal(real.deleted.length, 1, 'only the stale recorded directory is deleted')
assert.equal(fs.existsSync(stale), false)
assert.ok(fs.existsSync(kept) && fs.existsSync(active) && fs.existsSync(untracked), 'keep, live creator and untracked survive')
const lines = fs.readFileSync(logFile, 'utf8').trim().split('\n').map((one) => JSON.parse(one))
assert.equal(lines.length, 2, 'one line per pass')
assert.ok(lines[1].time && lines[1].trigger && lines[1].deleted.count === 1 && lines[1].skipped.count > 0 && lines[1].durationMs >= 0)

// --- 3. additive git maintenance runs on the main repository in every pass -------------------
const repo = fs.mkdtempSync(path.join(os.tmpdir(), 'cleanup-test-repo-'))
process.on('exit', () => fs.rmSync(repo, { recursive: true, force: true }))
function git(args) {
    const result = spawnSync('git', ['-C', repo, ...args], { encoding: 'utf8', timeout: 60_000 })
    assert.equal(result.status, 0, `git ${args.join(' ')}: ${result.stderr}`)
    return result.stdout
}
git(['init', '-q'])
git(['config', 'user.email', 'cleanup-test@example.com'])
git(['config', 'user.name', 'cleanup test'])
fs.writeFileSync(path.join(repo, 'tracked.txt'), 'one\n')
git(['add', 'tracked.txt'])
git(['commit', '-q', '-m', 'initial'])
const withRepo = run({ policyFile, stateFile, logFile, trigger: 'manual', noHost: true, base, apply: false, repo })
const gitLine = withRepo.line.git
assert.ok(gitLine && gitLine.commitGraph.ok, 'commit-graph write ran on the main repository')
assert.ok(Number.isFinite(gitLine.forEachRef.beforeMs) && Number.isFinite(gitLine.forEachRef.afterMs), 'for-each-ref is timed before and after')
assert.ok(gitLine.packs >= 0, 'the pack count is read')
assert.ok(fs.existsSync(path.join(repo, '.git', 'objects', 'info', 'commit-graph')), 'the commit-graph file exists after the pass')
assert.ok(fs.readFileSync(logFile, 'utf8').trim().split('\n').length === 3, 'the maintenance result is in the pass line')

const commands = []
const fakeGit = (dir, args) => {
    commands.push(args.join(' '))
    if (args[0] === 'for-each-ref') return { status: 0, stdout: 'refs/heads/main\nrefs/remotes/origin/integration\n' }
    return { status: 0, stdout: '' }
}
const moreThanFifty = gitMaintenance('/fake-repo', { runGit: fakeGit, packCount: () => 51 })
assert.ok(commands.includes('commit-graph write --reachable --changed-paths'), 'the commit-graph command is exact')
assert.ok(commands.includes('multi-pack-index write'), 'more than fifty packs writes a multi-pack-index')
assert.equal(moreThanFifty.multiPackIndex.ok, true, 'the multi-pack-index result is recorded')
assert.ok(!commands.some((one) => /^(gc|repack|prune)\b/.test(one)), 'no gc, repack or prune command is ever run')
assert.equal(moreThanFifty.forEachRef.beforeRefs, 2, 'the ref count is recorded')
const fiftyCommands = []
gitMaintenance('/fake-repo', {
    runGit: (dir, args) => {
        fiftyCommands.push(args.join(' '))
        if (args[0] === 'for-each-ref') return { status: 0, stdout: '' }
        return { status: 0, stdout: '' }
    },
    packCount: () => 50,
})
assert.ok(!fiftyCommands.includes('multi-pack-index write'), 'fifty packs is not more than fifty')

console.log(`cleanup-test: all checks passed (base ${base})`)
