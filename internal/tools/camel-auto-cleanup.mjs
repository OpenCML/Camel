#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The half-day cleanup: one scheduler-friendly entry point for the local temporary directories
 * created through `scripts/lib/temp-dir.mjs`, and one-line records for every pass.
 *
 * `--tick` is what the oversight beat calls. It reads the shared policy, the last run and the free
 * space, and starts at most one background `--run` when the half-day interval has passed, when one
 * hour has passed since the last run and a root is below the alert line, or when no run was ever
 * recorded. It never blocks the caller; the child owns the cleanup and the record line.
 *
 * `--run` is the pass itself. It deletes only a directory that has a creation record under
 * `.camel-temp-registry/`, whose recorded PID is gone, that has been idle, that has no lock and
 * that is not a dirty or unpushed git tree. Everything else is left alone and counted as skipped.
 * A pass is a dry run unless `--apply` is given or the policy sets `apply` to true; the report-only
 * first day is therefore the default.
 *
 * The main repository's git maintenance is additive and runs in every pass, report-only included:
 * it writes a reachable commit-graph with changed paths, writes a multi-pack-index when there are
 * more than fifty packs, and records the `for-each-ref` time before and after. It is one process at
 * a time and never runs `gc`, `repack -d` or `prune`.
 *
 * Free space is read from the machine that holds the root: the local root through `statfs`, the
 * build host through one `df` over ssh. The same policy supplies both roots and both thresholds.
 * An apply pass also runs the build host's existing sweep and reclaim through
 * `camel-remote.ps1 -CleanupOnly`, which takes no build or test slot; a report-only pass does not.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { randomUUID } from 'node:crypto'
import { fileURLToPath } from 'node:url'
import { spawn, spawnSync } from '../../scripts/lib/child-process.mjs'
import { archiveOldLogs, expiredArchives } from './camel-log-archive.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const DEFAULT_POLICY = path.join(HERE, 'camel-cleanup-policy.json')
const GIB = 1024 * 1024 * 1024
const REGISTRY = '.camel-temp-registry'

export function readPolicy(file = DEFAULT_POLICY) {
    return JSON.parse(fs.readFileSync(file, 'utf8'))
}

export function freeGb(root) {
    const stats = fs.statfsSync(root)
    return (stats.bavail * stats.bsize) / GIB
}

export function hostFreeGb(host, root = '/', timeout = 10_000) {
    if (!host) return null
    const run = spawnSync(
        'ssh',
        ['-o', 'BatchMode=yes', '-o', 'ConnectTimeout=5', host, `df -B1 ${root} | tail -1`],
        { encoding: 'utf8', timeout, maxBuffer: 1 << 20 },
    )
    if (run.status !== 0) return null
    const parts = String(run.stdout ?? '').trim().split(/\s+/)
    const available = Number(parts[3])
    return Number.isFinite(available) && available > 0 ? available / GIB : null
}

function runHostCleanup({ host, repo, deleteEnabled, noHost }) {
    if (noHost || !host) return { skipped: 'no-host' }
    if (!deleteEnabled) return { skipped: 'report-only' }
    const root = repo ?? path.resolve(HERE, '..', '..')
    const tool = path.join(root, 'internal', 'tools', 'camel-remote.ps1')
    if (!fs.existsSync(tool)) return { skipped: 'camel-remote.ps1 not found' }
    try {
        const result = spawnSync('pwsh', ['-NoProfile', '-File', tool, '-Path', root, '-CleanupOnly'], {
            encoding: 'utf8',
            timeout: 30 * 60_000,
            maxBuffer: 8 << 20,
        })
        const tail = [result.stdout, result.stderr]
            .filter(Boolean)
            .join('\n')
            .trim()
            .split(/\r?\n/)
            .slice(-3)
            .join(' | ')
        return { ok: result.status === 0, exit: result.status, tail }
    } catch (error) {
        return { ok: false, exit: null, error: error.message }
    }
}

export function pidAlive(pid) {
    if (!Number.isInteger(pid) || pid <= 0) return false
    try {
        process.kill(pid, 0)
        return true
    } catch (error) {
        return error && error.code === 'EPERM'
    }
}

function readJson(file, fallback) {
    try {
        return JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch {
        return fallback
    }
}

function writeJson(file, value) {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    const partial = `${file}.partial-${process.pid}`
    fs.writeFileSync(partial, `${JSON.stringify(value, null, 2)}\n`)
    fs.renameSync(partial, file)
}

function under(base, candidate) {
    const root = path.resolve(base)
    const one = path.resolve(candidate)
    return one !== root && one.startsWith(root + path.sep)
}

function dirBytes(dir) {
    let total = 0
    const walk = (one) => {
        let entries
        try {
            entries = fs.readdirSync(one, { withFileTypes: true })
        } catch {
            return
        }
        for (const entry of entries) {
            const child = path.join(one, entry.name)
            if (entry.isSymbolicLink()) continue
            if (entry.isDirectory()) walk(child)
            else {
                try {
                    total += fs.statSync(child).size
                } catch {
                    // A file that vanished is not a reason to stop the pass.
                }
            }
        }
    }
    walk(dir)
    return total
}

function gitState(dir) {
    const run = (args) =>
        spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8', timeout: 20_000, maxBuffer: 1 << 20 })
    if (!fs.existsSync(path.join(dir, '.git'))) return { checked: false, dirty: false, unpushed: false }
    const status = run(['status', '--porcelain'])
    if (status.status !== 0) return { checked: true, unreadable: true }
    const log = run(['log', '--all', '--not', '--remotes', '--oneline'])
    if (log.status !== 0) return { checked: true, unreadable: true }
    const refs = run(['for-each-ref', '--format=%(refname)', 'refs/camel/archive', 'refs/archive'])
    return {
        checked: true,
        dirty: String(status.stdout ?? '').trim() !== '',
        unpushed: String(log.stdout ?? '').trim() !== '',
        archived: refs.status === 0 && String(refs.stdout ?? '').trim() !== '',
    }
}

const GIT_MAINTENANCE_TIMEOUT = 30 * 60_000
const PACK_THRESHOLD = 50

function defaultGit(repo, args, timeout = GIT_MAINTENANCE_TIMEOUT) {
    return spawnSync('git', ['-C', repo, ...args], {
        encoding: 'utf8',
        timeout,
        maxBuffer: 16 << 20,
    })
}

function forEachRef(repo, runGit) {
    const started = Date.now()
    const result = runGit(repo, ['for-each-ref', '--format=%(refname)'], 300_000)
    const ok = result.status === 0
    const refs = ok ? String(result.stdout ?? '').trim().split(/\r?\n/).filter(Boolean).length : null
    return { ms: Date.now() - started, ok, refs }
}

function packCount(repo, runGit) {
    const result = runGit(repo, ['rev-parse', '--git-path', 'objects/pack'], 60_000)
    if (result.status !== 0) return null
    const raw = String(result.stdout ?? '').trim()
    if (!raw) return null
    const dir = path.isAbsolute(raw) ? raw : path.resolve(repo, raw)
    try {
        return fs.readdirSync(dir).filter((name) => name.endsWith('.pack')).length
    } catch {
        return null
    }
}

/**
 * The additive maintenance of the main repository, one git command at a time: a reachable
 * commit-graph with changed paths, then a multi-pack-index when the repository has more than
 * fifty packs. `for-each-ref` is timed before and after. `gc`, `repack -d` and `prune` are never
 * invoked here. Failures are recorded in the returned reading and do not stop the cleanup pass.
 */
export function gitMaintenance(repo, options = {}) {
    const runGit = options.runGit ?? defaultGit
    const packThreshold = options.packThreshold ?? PACK_THRESHOLD
    const countPacks = options.packCount ?? ((where) => packCount(where, runGit))
    if (!repo) return { skipped: 'no-repo' }
    const before = forEachRef(repo, runGit)

    const graphStarted = Date.now()
    const graph = runGit(repo, ['commit-graph', 'write', '--reachable', '--changed-paths'], GIT_MAINTENANCE_TIMEOUT)
    const commitGraph = {
        ok: graph.status === 0,
        exit: graph.status,
        ms: Date.now() - graphStarted,
    }
    if (!commitGraph.ok) commitGraph.error = String(graph.stderr ?? '').trim().slice(0, 400)

    const packs = countPacks(repo)
    let multiPackIndex = { skipped: packs === null ? 'packs unknown' : `packs ${packs} <= ${packThreshold}` }
    if (packs !== null && packs > packThreshold) {
        const midxStarted = Date.now()
        const midx = runGit(repo, ['multi-pack-index', 'write'], GIT_MAINTENANCE_TIMEOUT)
        multiPackIndex = { ok: midx.status === 0, exit: midx.status, ms: Date.now() - midxStarted }
        if (!multiPackIndex.ok) multiPackIndex.error = String(midx.stderr ?? '').trim().slice(0, 400)
    }

    const after = forEachRef(repo, runGit)
    return {
        commitGraph,
        packs,
        packThreshold,
        multiPackIndex,
        forEachRef: {
            beforeMs: before.ms,
            beforeOk: before.ok,
            beforeRefs: before.refs,
            afterMs: after.ms,
            afterOk: after.ok,
            afterRefs: after.refs,
        },
    }
}

export function assessRecord(record, base, policy, now = Date.now()) {
    const why = []
    if (!record || typeof record !== 'object') return { delete: false, why: ['no record'] }
    if (record.keep === true) return { delete: false, why: ['explicit keep'] }
    if (!under(base, record.dir)) return { delete: false, why: ['outside the recorded parent'] }
    if (!fs.existsSync(record.dir)) return { delete: false, why: ['directory absent'] }
    if (!record.creator || !record.purpose || !Number.isFinite(Date.parse(record.createdAt)) || !Number.isInteger(record.pid)) {
        return { delete: false, why: ['creation record incomplete'] }
    }
    if (pidAlive(record.pid)) return { delete: false, why: [`creator pid ${record.pid} alive`] }
    const idleMinutes = (now - fs.statSync(record.dir).mtimeMs) / 60_000
    if (idleMinutes < policy.testDirIdleMinutes) return { delete: false, why: [`idle ${Math.round(idleMinutes)}m`] }
    if (fs.existsSync(path.join(record.dir, '.lock')) || fs.existsSync(path.join(record.dir, '.lease'))) {
        return { delete: false, why: ['lock or lease present'] }
    }
    const git = gitState(record.dir)
    if (git.unreadable) return { delete: false, why: ['git state unreadable'] }
    if (git.dirty) return { delete: false, why: ['git tree dirty'] }
    if (git.unpushed && !git.archived) return { delete: false, why: ['unpushed commit without archive ref'] }
    if (!record.purpose.trim()) return { delete: false, why: ['no purpose'] }
    return { delete: true, why: ['recorded test scratch', 'creator gone', 'idle', 'no lock', 'no dirty or unpushed git tree', 'regenerable'] }
}

export function scanRecords(base, policy, now = Date.now()) {
    const registry = path.join(base, REGISTRY)
    if (!fs.existsSync(registry)) return []
    const found = []
    for (const name of fs.readdirSync(registry).filter((one) => one.endsWith('.json'))) {
        const record = readJson(path.join(registry, name), null)
        if (!record) continue
        const judged = assessRecord(record, base, policy, now)
        found.push({ record, file: path.join(registry, name), ...judged, bytes: judged.delete ? dirBytes(record.dir) : 0 })
    }
    return found
}

function recordLine(line, file) {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.appendFileSync(file, `${JSON.stringify(line)}\n`)
}

function startRun(script, args, env) {
    const child = spawn(process.execPath, [script, ...args], {
        detached: true,
        stdio: 'ignore',
        env: { ...process.env, ...env },
        windowsHide: true,
    })
    child.unref()
    return child.pid
}

export function tick({ policyFile, stateFile, script = fileURLToPath(import.meta.url), host, repo, localRoot, noHost = false, spawnRun = true, now = Date.now() }) {
    const policy = readPolicy(policyFile)
    const root = localRoot ?? policy.localRoot ?? (process.platform === 'win32' ? 'D:\\' : '/')
    const state = readJson(stateFile, {})
    let local = null
    let remote = null
    try {
        local = freeGb(root)
    } catch {
        local = null
    }
    if (!noHost) {
        const buildHost = host ?? policy.host
        remote = hostFreeGb(buildHost, '/')
    }
    const low = [local !== null && local < policy.alertFreeGb ? `local ${local.toFixed(1)} GB` : null,
        remote !== null && remote < policy.alertFreeGb ? `host ${remote.toFixed(1)} GB` : null].filter(Boolean)
    const running = Number.isInteger(state.runningPid) && pidAlive(state.runningPid)
    const lastRun = Number.isFinite(Date.parse(state.lastRunAt)) ? Date.parse(state.lastRunAt) : null
    const sinceLast = lastRun === null ? Infinity : now - lastRun
    const spacingOk = sinceLast >= policy.minRunSpacingMinutes * 60_000
    const intervalOk = sinceLast >= policy.cleanupIntervalHours * 60 * 60_000
    let trigger = null
    if (!running && local !== null) {
        if (intervalOk || lastRun === null) trigger = 'schedule'
        else if (low.length > 0 && spacingOk) trigger = 'low-disk'
    }
    let alert = null
    const lastAlert = Number.isFinite(Date.parse(state.lastAlertAt)) ? Date.parse(state.lastAlertAt) : null
    if (low.length > 0 && (lastAlert === null || now - lastAlert >= 12 * 60 * 60_000)) {
        alert = {
            text: `磁盘偏低：${low.join('，')}（告警线 ${policy.alertFreeGb} GB，起新构建线 ${policy.refuseNewBuildsFreeGb} GB）；清理已按策略排队${policy.apply ? '' : '（首日仅报告）'}。`,
            key: 'low',
        }
        state.lastAlertAt = new Date(now).toISOString()
    }
    if (trigger && spawnRun) {
        const pid = startRun(script, ['--run', '--trigger', trigger, '--state', stateFile, '--policy', policyFile, ...(host ? ['--host', host] : []), ...(noHost ? ['--no-host'] : []), ...(localRoot ? ['--local-root', localRoot] : []), ...(repo ? ['--repo', repo] : [])], {})
        state.runningPid = pid
        state.lastStartedAt = new Date(now).toISOString()
        state.lastTrigger = trigger
    }
    writeJson(stateFile, state)
    return {
        at: new Date(now).toISOString(),
        localFreeGb: local === null ? null : Number(local.toFixed(2)),
        hostFreeGb: remote === null ? null : Number(remote.toFixed(2)),
        running,
        trigger,
        started: Boolean(trigger && spawnRun),
        alert,
        policy: { alertFreeGb: policy.alertFreeGb, refuseNewBuildsFreeGb: policy.refuseNewBuildsFreeGb, apply: policy.apply },
    }
}

export function run({ policyFile, stateFile, logFile, trigger = 'manual', host, repo, localRoot, noHost = false, apply = false, base, archiveLogs = true, archiveRoot, now = Date.now() }) {
    const policy = readPolicy(policyFile)
    const root = localRoot ?? policy.localRoot ?? (process.platform === 'win32' ? 'D:\\' : '/')
    const tempBase = base ?? os.tmpdir()
    const started = Date.now()
    let freeBefore = null
    let hostBefore = null
    try {
        freeBefore = freeGb(root)
    } catch {
        freeBefore = null
    }
    if (!noHost) hostBefore = hostFreeGb(host ?? policy.host, '/')
    const candidates = scanRecords(tempBase, policy, now)
    const deleted = []
    const skipped = []
    const deleteEnabled = apply || policy.apply === true
    for (const one of candidates) {
        if (!one.delete) {
            skipped.push({ dir: one.record.dir, why: one.why })
            continue
        }
        if (!deleteEnabled) {
            skipped.push({ dir: one.record.dir, why: ['report-only: would delete'], wouldDelete: true, bytes: one.bytes })
            continue
        }
        try {
            fs.rmSync(one.record.dir, { recursive: true, force: true, maxRetries: 3, retryDelay: 50 })
            try {
                fs.rmSync(one.file, { force: true })
            } catch {
                // A stale record is harmless.
            }
            deleted.push({ dir: one.record.dir, bytes: one.bytes, why: one.why })
        } catch (error) {
            skipped.push({ dir: one.record.dir, why: [`delete failed: ${error.message}`] })
        }
    }
    let archiveResult = { archives: [], planned: [], skipped: [] }
    if (archiveLogs !== false) {
        try {
            archiveResult = archiveOldLogs({
                root: archiveRoot ?? tempBase,
                policy,
                apply: deleteEnabled,
                now,
                trigger,
                logFile,
            })
        } catch (error) {
            skipped.push({ dir: '<archive>', why: [`archive failed: ${error.message}`] })
        }
    }
    let retentionResult = { candidates: [], skipped: [], deleted: [] }
    if (repo) {
        try {
            retentionResult = expiredArchives({ root: archiveRoot ?? tempBase, policy, repo, now, apply: deleteEnabled })
        } catch (error) {
            skipped.push({ dir: '<retention>', why: [`retention check failed: ${error.message}`] })
        }
    }
    const hostCleanup = runHostCleanup({ host: host ?? policy.host, repo, deleteEnabled, noHost })
    const git = gitMaintenance(repo)
    let freeAfter = null
    let hostAfter = null
    try {
        freeAfter = freeGb(root)
    } catch {
        freeAfter = null
    }
    if (!noHost) hostAfter = hostFreeGb(host ?? policy.host, '/')
    const line = {
        time: new Date(now).toISOString(),
        trigger,
        mode: deleteEnabled ? 'apply' : 'dry-run',
        localFreeBeforeGb: freeBefore === null ? null : Number(freeBefore.toFixed(2)),
        localFreeAfterGb: freeAfter === null ? null : Number(freeAfter.toFixed(2)),
        hostFreeBeforeGb: hostBefore === null ? null : Number(hostBefore.toFixed(2)),
        hostFreeAfterGb: hostAfter === null ? null : Number(hostAfter.toFixed(2)),
        deleted: { count: deleted.length, bytes: deleted.reduce((sum, one) => sum + one.bytes, 0) },
        archive: {
            count: archiveResult.archives?.length ?? 0,
            planned: archiveResult.planned?.length ?? 0,
            bytes: archiveResult.bytes ?? 0,
            skipped: archiveResult.skipped?.length ?? 0,
        },
        retention: {
            candidates: retentionResult.candidates?.length ?? 0,
            deleted: retentionResult.deleted?.length ?? 0,
            skipped: retentionResult.skipped?.length ?? 0,
        },
        skipped: { count: skipped.length, reasons: skipped.slice(0, 20) },
        hostCleanup,
        git,
        durationMs: Date.now() - started,
    }
    recordLine(line, logFile)
    const state = readJson(stateFile, {})
    state.lastRunAt = new Date(now).toISOString()
    state.lastTrigger = trigger
    state.lastReading = { localFreeGb: line.localFreeAfterGb, hostFreeGb: line.hostFreeAfterGb }
    delete state.runningPid
    writeJson(stateFile, state)
    return { line, candidates: candidates.length, deleted, skipped, archive: archiveResult, retention: retentionResult, hostCleanup, git }
}

export function gate({ policyFile, root, localRoot, noHost = false, host, now = Date.now() }) {
    const policy = readPolicy(policyFile)
    const local = freeGb(localRoot ?? policy.localRoot ?? (process.platform === 'win32' ? 'D:\\' : '/'))
    const remote = noHost ? null : hostFreeGb(host ?? policy.host, '/')
    const free = remote !== null ? remote : local
    return {
        root: remote !== null ? '/' : localRoot ?? policy.localRoot,
        freeGb: Number(free.toFixed(2)),
        refuse: free < policy.refuseNewBuildsFreeGb,
        alert: free < policy.alertFreeGb,
        thresholdGb: policy.refuseNewBuildsFreeGb,
        alertGb: policy.alertFreeGb,
        at: new Date(now).toISOString(),
    }
}

function parseArgs(argv) {
    const options = {}
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--tick') options.command = 'tick'
        else if (arg === '--run') options.command = 'run'
        else if (arg === '--gate') options.command = 'gate'
        else if (arg === '--apply') options.apply = true
        else if (arg === '--no-host') options.noHost = true
        else if (arg === '--no-spawn') options.spawnRun = false
        else if (arg === '--trigger') options.trigger = argv[++i]
        else if (arg === '--state') options.stateFile = argv[++i]
        else if (arg === '--log') options.logFile = argv[++i]
        else if (arg === '--policy') options.policyFile = argv[++i]
        else if (arg === '--host') options.host = argv[++i]
        else if (arg === '--local-root') options.localRoot = argv[++i]
        else if (arg === '--base') options.base = argv[++i]
        else if (arg === '--repo') options.repo = argv[++i]
        else throw new Error(`unknown argument ${arg}`)
    }
    return options
}

function main() {
    const options = parseArgs(process.argv.slice(2))
    const policyFile = options.policyFile ?? DEFAULT_POLICY
    const stateFile = options.stateFile ?? path.join(os.tmpdir(), 'camel-cleanup-state.json')
    const logFile = options.logFile ?? path.join(os.tmpdir(), 'cleanup-runs.log')
    if (options.command === 'tick') {
        const result = tick({ ...options, policyFile, stateFile })
        process.stdout.write(`${JSON.stringify(result)}\n`)
    } else if (options.command === 'run') {
        const result = run({ ...options, policyFile, stateFile, logFile, base: options.base })
        process.stdout.write(`${JSON.stringify(result.line)}\n`)
    } else if (options.command === 'gate') {
        process.stdout.write(`${JSON.stringify(gate({ ...options, policyFile }))}\n`)
    } else {
        process.stderr.write('usage: camel-auto-cleanup.mjs --tick|--run|--gate [--apply] [--state FILE] [--log FILE] [--policy FILE] [--host HOST] [--local-root DIR] [--no-host] [--base DIR]\n')
        process.exit(2)
    }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) main()
