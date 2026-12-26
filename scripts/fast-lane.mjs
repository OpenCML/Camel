// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Land the changes a build never reads, as they arrive.
 *
 *   node scripts/fast-lane.mjs --seat <worktree> --watch    a pass every two minutes, until stopped
 *   node scripts/fast-lane.mjs --seat <worktree>            one pass
 *   node scripts/fast-lane.mjs --seat <worktree> --status   what the last pass found
 *
 * A pass looks at `fsh-dev` and at every branch whose tip carries the trailer `Fast-Lane: yes`. A
 * branch integration does not hold yet is handed, alone, to `scripts/merge-batch.mjs --no-build`, which
 * decides from the merged tree whether a build reads any of it. If one does, the branch is left to the
 * batches that build; nobody's word is taken for it. The seat is a worktree of its own, so a batch that
 * is building is not waited for. Make it with `internal/tools/new-worktree.ps1`, which installs the
 * hooks and the local settings a push needs; a tree added by hand has neither, and every pass fails.
 *
 * What a pass found is written to `camel-fast-lane.json` in the common git directory: the time of the
 * pass and one row a branch, `landed`, `needs-build`, `overtaken` or `failed` with the reason. The oversight watch
 * reads it and speaks up when passes stop or a branch fails. A branch that needs a build or failed is
 * tried again when its tip moves, and a failed one also once an hour. A branch the merge tool stopped
 * because integration moved under it is `overtaken`: that run says nothing about the branch, so the next
 * pass tries it again. A check that failed is a failure whether integration moved or not. One whose tip moved or went away meanwhile is dropped the same way. Branches that change
 * a tool go last: their checks may take many minutes, and a page does not wait for them.
 *
 * Options: `--remote <name>` (default origin), `--every <seconds>` (default 120), `--host-check <command>`
 * is handed on to merge-batch, `--merge-tool <file>` names another copy of it (the self-check's).
 */
import fs from 'node:fs'
import path from 'node:path'
import { parseArgs } from 'node:util'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'
import { gitOverNetwork } from './lib/git-network.mjs'

const ALWAYS = ['fsh-dev']
const RETRY_FAILED = 3600_000
const NEEDS_BUILD = 10
const TIP_MOVED = 3
const text = { type: 'string' }
const { values: opt } = parseArgs({
    options: { seat: text, remote: { ...text, default: 'origin' }, every: { ...text, default: '120' }, 'host-check': text, 'merge-tool': text, watch: { type: 'boolean' }, status: { type: 'boolean' } },
})
/** Why a landing stopped, from what the merge said: the checks it names as failed and where their whole output is, or its last lines. */
const whyOf = (said) => {
    const lines = said.split('\n').map((line) => line.trim()).filter((line) => line && !line.startsWith('MERGE_BATCH'))
    const named = lines.filter((line) => /^(?:FAIL|not ok)\b|^whole output: /.test(line))
    return named.some((line) => !line.startsWith('whole output')) ? named.join(' / ').slice(0, 2000) : lines.slice(-6).join(' / ').slice(-800)
}
const say = (line) => process.stdout.write(`fast-lane: ${line}\n`)
const stop = (line) => {
    process.stderr.write(`fast-lane: ${line}\n`)
    process.exit(2)
}
if (!opt.seat) stop('--seat <worktree> is required')
const seat = path.resolve(opt.seat)
const every = Number(opt.every)
if (!(every >= 1)) stop(`--every takes seconds, got '${opt.every}'`)

const run = (args) => spawnSync('git', ['-C', seat, ...args], { encoding: 'utf8', maxBuffer: 1 << 26 })
const git = (args) => {
    const out = run(args)
    if (out.status !== 0) throw new Error(`git ${args[0]}: ${(out.stderr ?? '').trim() || out.status}`)
    return out.stdout.trim()
}
function fetchAll() {
    const out = gitOverNetwork(['-C', seat, 'fetch', '--quiet', '--prune', opt.remote], {}, { say })
    if (out.status !== 0) throw new Error(`git fetch: ${(out.stderr ?? '').trim() || out.status}`)
}
const common = path.resolve(seat, git(['rev-parse', '--git-common-dir']))
const stateFile = path.join(common, 'camel-fast-lane.json')
const lockFile = path.join(common, 'camel-fast-lane.lock')
const integration = `refs/remotes/${opt.remote}/integration`

function readState() {
    try {
        return JSON.parse(fs.readFileSync(stateFile, 'utf8'))
    } catch {
        return { branches: {} }
    }
}
function writeState(state) {
    fs.writeFileSync(`${stateFile}.new`, `${JSON.stringify(state, null, 2)}\n`)
    fs.renameSync(`${stateFile}.new`, stateFile)
}

const alive = (pid) => {
    try {
        process.kill(pid, 0)
        return true
    } catch (error) {
        return error.code === 'EPERM'
    }
}
/** One pass at a time on one repository; a lock whose process is gone is taken over. */
function lock() {
    for (let tries = 0; tries < 2; tries++) {
        try {
            fs.writeFileSync(lockFile, String(process.pid), { flag: 'wx' })
            return true
        } catch (error) {
            if (error.code !== 'EEXIST') throw error
            const holder = Number(fs.readFileSync(lockFile, 'utf8'))
            if (holder > 0 && alive(holder)) return false
            fs.rmSync(lockFile, { force: true })
        }
    }
    return false
}

/** The branches to look at, with their tips: the ones always looked at, and the ones that say so; pages before tools. */
function candidates() {
    const rows = git(['for-each-ref', `--format=%(refname:lstrip=3)%09%(objectname)%09%(contents:trailers:key=Fast-Lane,valueonly,separator=%2C)`, `refs/remotes/${opt.remote}`])
    const all = rows.split('\n').filter(Boolean).map((row) => row.split('\t')).filter(([name, , trailer]) => ALWAYS.includes(name) || trailer?.trim() === 'yes')
    const tools = new Set(all.filter(([, sha]) => run(['diff', '--quiet', `${integration}...${sha}`, '--', 'scripts', 'internal/tools']).status !== 0).map(([name]) => name))
    return [...all.filter(([name]) => !tools.has(name)), ...all.filter(([name]) => tools.has(name))]
}

function pass() {
    if (!lock()) {
        say('another pass is running')
        return
    }
    const state = readState()
    try {
        fetchAll()
        if (git(['status', '--porcelain', '--untracked-files=no'])) throw new Error(`the seat ${seat} has uncommitted changes`)
        const seen = {}
        const stands = (name, sha) => run(['rev-parse', '-q', '--verify', `refs/remotes/${opt.remote}/${name}`]).stdout?.trim() === sha
        for (const [name, sha] of candidates()) {
            // An earlier branch of this pass may have taken minutes.
            if (!stands(name, sha)) continue
            if (run(['merge-base', '--is-ancestor', sha, integration]).status === 0) {
                if (state.branches[name]?.sha === sha) seen[name] = { ...state.branches[name], outcome: 'landed' }
                continue
            }
            // Commits that bring nothing, like a merge of integration into the branch, leave nothing to land.
            if (run(['merge-tree', '--write-tree', integration, sha]).stdout?.trim() === git(['rev-parse', `${integration}^{tree}`])) {
                seen[name] = { sha, outcome: 'landed', at: Date.now(), since: Date.now() }
                continue
            }
            const last = state.branches[name]
            const same = last?.sha === sha
            if (same && (last.outcome === 'needs-build' || (last.outcome === 'failed' && Date.now() - last.at < RETRY_FAILED))) {
                seen[name] = last
                continue
            }
            // Said before the work: one that changes what every host run goes through takes many minutes.
            writeState({ at: Date.now(), seat, branches: { ...state.branches, ...seen }, landing: `${name}@${sha.slice(0, 10)}` })
            // The tool that merges is integration's own, as the merge tool itself demands.
            const base = git(['rev-parse', integration])
            git(['checkout', '--quiet', '--detach', base])
            const args = [opt['merge-tool'] ?? path.join(seat, 'scripts/merge-batch.mjs'), '--seat', seat, '--remote', opt.remote, '--lane', `${name}@${sha}`, '--records-branch', name, '--no-build', '--atomic', '--push']
            if (opt['host-check']) args.push('--host-check', opt['host-check'])
            const out = spawnSync(process.execPath, args, { cwd: seat, encoding: 'utf8', maxBuffer: 1 << 28 })
            const said = `${out.stdout ?? ''}${out.stderr ?? ''}`
            fetchAll()
            const landed = run(['merge-base', '--is-ancestor', sha, integration]).status === 0
            const outcome = landed ? 'landed' : out.status === NEEDS_BUILD ? 'needs-build' : !stands(name, sha) || (out.status === TIP_MOVED && git(['rev-parse', integration]) !== base) ? 'overtaken' : 'failed'
            const row = { sha, outcome, at: Date.now(), since: same ? last.since : Date.now() }
            // An overtaken run says why it stopped too: a stop the arrival did not cause would otherwise be read as one it did.
            if (outcome === 'failed' || outcome === 'overtaken') row.why = whyOf(said)
            seen[name] = row
            say(`${name}@${sha.slice(0, 10)}: ${outcome}${row.why ? `: ${row.why}` : ''}`)
        }
        writeState({ at: Date.now(), seat, branches: seen })
    } catch (error) {
        writeState({ ...state, at: Date.now(), seat, error: error.message })
        say(error.message)
        process.exitCode = 2
    } finally {
        fs.rmSync(lockFile, { force: true })
    }
}

if (opt.status) {
    const state = readState()
    say(state.at ? `last pass ${Math.round((Date.now() - state.at) / 1000)} s ago${state.error ? `, stopped: ${state.error}` : ''}` : 'no pass yet')
    for (const [name, row] of Object.entries(state.branches)) say(`${name}@${row.sha.slice(0, 10)}: ${row.outcome}${row.why ? `: ${row.why}` : ''}`)
} else if (opt.watch) {
    // Each pass is a process of its own, started from the seat, so a landed change to this file is in
    // force at the next pass.
    const self = fs.existsSync(path.join(seat, 'scripts/fast-lane.mjs')) ? path.join(seat, 'scripts/fast-lane.mjs') : fileURLToPath(import.meta.url)
    const args = [self, '--seat', seat, '--remote', opt.remote, ...(opt['host-check'] ? ['--host-check', opt['host-check']] : [])]
    const idle = new Int32Array(new SharedArrayBuffer(4))
    for (;;) {
        spawnSync(process.execPath, args, { stdio: 'inherit' })
        Atomics.wait(idle, 0, 0, every * 1000)
    }
} else pass()
