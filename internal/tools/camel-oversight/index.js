// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// camel-oversight: the collaboration engine between another machine and the
// coordinator (a session in this DSH process). Three parts:
//
//   the channel -- the other side reads the coordinator's state and sends it dispatches; the
//                   coordinator acknowledges and speaks back, pushed as it happens;
//   the watch    -- every few minutes the plugin measures the repository, the lines and cards, the lanes
//                   and the build host itself (rules.js), and reminds the coordinator only of what is
//                   off: a healthy hour costs it no context at all. It also re-states the standing
//                   rules (internal/collab/rules.md) once an hour, against a long context forgetting
//                   them. This replaces the coordinator's own scheduled prompts;
//   the panel    -- client.js draws the readings, the alerts and every reminder in the GUI.
//
// HTTP routes on the web server the GUI already has, and the model's tools:
//   GET  /oversee/state  the target session's status (idle or running, and since when), its live lanes
//                        (subagents, running or inactive), every root session, a summary of each recent
//                        turn, the messages not yet acknowledged, and the build host's load;
//   GET  /oversee/tail   the last n events of a session, each reduced to one line;
//   POST /oversee/say    {id, text, mode?, about?} queues a user message into the target session, filed
//                        under a line or card (`about`);
//   POST /oversee/bind   {card, agent, lane?, worktree?} registers a helper of the other side on a card
//                        (slot dm, outside the development slots); a worktree given becomes its working
//                        directory; /oversee/unbind {agent} removes the row and leaves the directory;
//   GET  /oversee/acks   what the model said about each message (taken, declined, done), and what it
//                        sent of its own accord;
//   GET  /oversee/events a server-sent event stream that pushes each acknowledgement, each message
//                        the model sends, and the claimed session ending, as they happen;
//   tools oversight_claim, oversight_ack, oversight_tell, oversight_readings, oversight_bind, oversight_unbind  the model's side.
//
// The routes are raw web-server routes, outside the GUI's launch-token login. The gate is the network:
// the web server stays on loopback and `tailscale serve` publishes it to the tailnet, whose ACL decides
// who reaches it. A delivery records the Tailscale login that `tailscale serve` attached, as a claim.
//
// A message is queued with `agent.followup` (the next turn) or, with mode "steer", `agent.steer` (the
// nearest step). Neither cancels the running turn. Each message carries an id; a second delivery
// of the same id is acknowledged and dropped, so a retried request does not start a second turn.

import { randomUUID } from 'node:crypto'
import { execFile } from 'node:child_process'
import { appendFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs'
import { readFile } from 'node:fs/promises'
import os from 'node:os'
import v8 from 'node:v8'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import * as bootMeasure from './measure.js'
import * as bootRules from './rules.js'
import * as bootLines from './lines.js'
import * as bootCleanup from './cleanup.js'
import { SLOTS, EXTERNAL_SLOT, applyEntry, classify, expiredRows } from './slots.js'

// The parts that change most often -- the rules, their limits and texts, and what is measured --
// are reloaded when they change, at the next beat, without restarting the host: a restart stops
// every agent that is working. They are read from the line merges land on -- origin/integration, or
// origin/develop where there is no integration branch -- the content that has passed the merge gate
// and been pushed, never from the checkout's working tree: a merge in progress there holds content
// that has not been measured yet, and a lane's half-done edit may sit there too. Develop moves only
// when integration is promoted, hours apart, and a fix to these files should not wait for that. A
// file that fails to load leaves the version in use in place and is reported. The routes, the tools
// and the session wiring in this file still need a restart.
const HOT_REFS = ['origin/integration', 'origin/develop']
async function hotRef(repo) {
    for (const ref of HOT_REFS) {
        if (await gitIn(repo, ['rev-parse', '--verify', '--quiet', ref]).then(() => true, () => false)) return ref
    }
    return HOT_REFS[HOT_REFS.length - 1]
}
const HOT_DIR = path.join(os.homedir(), '.camel-oversight', 'hot')
const hot = {
    rules: { module: bootRules, blob: null, error: null },
    measure: { module: bootMeasure, blob: null, error: null },
    lines: { module: bootLines, blob: null, error: null },
}
// A wait that ends. `execFile`'s own timeout kills the process it started, but its callback waits for the
// pipes, and a grandchild that outlives the kill holds them open: the promise then never settles, and a
// beat waiting for it stops every beat after it.
const within = (seconds, what, promise) => {
    let timer
    const limit = new Promise((_, reject) => {
        timer = setTimeout(() => reject(new Error(`${what} gave no answer in ${seconds} s`)), seconds * 1000)
    })
    return Promise.race([promise, limit]).finally(() => clearTimeout(timer))
}
const gitIn = (repo, args) =>
    within(60, `git ${args[0]}`, new Promise((resolve, reject) =>
        execFile('git', ['-C', repo, ...args], { env: { ...process.env, GIT_OPTIONAL_LOCKS: '0' }, maxBuffer: 16 << 20, timeout: 50_000, killSignal: 'SIGKILL', windowsHide: true },
            (error, stdout) => (error ? reject(error) : resolve(stdout)))))
// The references every reading stands on (the pushed line, fsh-dev, the branches). Taken once at the
// start of each beat, before anything reads one: a branch's behind count and the hot-reloaded files all
// come from them. The measurement is told it happened and does not fetch again. Only references are updated,
// never the working tree, and a fetch still running from the last beat makes this beat skip rather
// than stack a second one behind it. A failed or timed-out fetch leaves the references as they were
// and is reported as `refsStale`, so a reading built on them says so.
export const REFS_FETCH_SECONDS = 45
const refsFetch = { running: false, stale: false, at: null, error: null }
export const refsState = () => ({ ...refsFetch })
export function refreshPushedRefs(repo, remote = 'origin', seconds = REFS_FETCH_SECONDS) {
    if (!repo) return Promise.resolve(refsState())
    if (refsFetch.running) return Promise.resolve({ ...refsState(), skipped: true })
    refsFetch.running = true
    const fetched = new Promise((resolve) => {
        execFile(
            'git',
            ['-C', repo, 'fetch', '--no-tags', '--prune', remote],
            {
                env: { ...process.env, GIT_OPTIONAL_LOCKS: '0', GIT_TERMINAL_PROMPT: '0' },
                timeout: seconds * 1000,
                killSignal: 'SIGKILL',
                windowsHide: true,
                maxBuffer: 1 << 20,
            },
            (error, stdout, stderr) => {
                refsFetch.running = false
                refsFetch.at = Date.now()
                refsFetch.stale = Boolean(error)
                refsFetch.error = error
                    ? error.killed
                        ? `timed out after ${seconds} s`
                        : String(stderr || error.message).trim().split(/\r?\n/)[0].slice(0, 200)
                    : null
                resolve(refsState())
            },
        )
    })
    return within(seconds + 10, 'git fetch', fetched).catch((error) => {
        Object.assign(refsFetch, { running: false, at: Date.now(), stale: true, error: error.message })
        return refsState()
    })
}
// The text of a file as the merged line has it (hotRef), or null when it cannot be read.
async function pushedText(repo, file) {
    const ref = await hotRef(repo)
    return gitIn(repo, ['show', `${ref}:${file}`]).catch(() => null)
}
async function reloadHot(repo, onChange) {
    if (!repo) return
    const HOT_REF = await hotRef(repo)
    for (const [name, file] of [['rules', 'rules.js'], ['measure', 'measure.js'], ['lines', 'lines.js']]) {
        const slot = hot[name]
        const spec = `internal/tools/camel-oversight/${file}`
        let blob
        try {
            blob = (await gitIn(repo, ['rev-parse', `${HOT_REF}:${spec}`])).trim()
        } catch (error) {
            slot.error = `${spec} at ${HOT_REF}: ${String(error.message).split(/\r?\n/)[0]}`
            continue
        }
        if (slot.blob === null) {
            // The version imported at start is the file this process loaded. It stands until the pushed
            // one changes only if it is the pushed one: a start from an older copy (a live directory
            // synced from a line behind) would otherwise be taken for current and never replaced.
            const loaded = await gitIn(repo, ['hash-object', path.join(LOADED_FROM, file)]).then((out) => out.trim(), () => null)
            if (loaded === blob) {
                slot.blob = blob
                continue
            }
        }
        if (blob === slot.blob) continue
        slot.blob = blob // a broken version is not retried every beat
        try {
            const text = await gitIn(repo, ['show', `${HOT_REF}:${spec}`])
            mkdirSync(HOT_DIR, { recursive: true })
            const copy = path.join(HOT_DIR, `${name}-${blob.slice(0, 12)}.mjs`)
            if (!existsSync(copy)) writeFileSync(copy, text)
            slot.module = await import(pathToFileURL(copy).href)
            slot.error = null
            onChange && onChange({ file, blob: blob.slice(0, 12), ok: true })
        } catch (error) {
            slot.error = `${file}: ${error.message}`
            onChange && onChange({ file, blob: blob.slice(0, 12), ok: false, error: error.message })
        }
    }
}

// The dispatches a session that claims the channel is owed again: the ones of the last `hours` that
// went to another session, that nobody answered and nothing replaced, oldest first.
export function unansweredDispatches(delivered, acks, superseded, session, now, hours) {
    const since = now - hours * 3_600_000
    return [...delivered.values()]
        .filter((entry) => entry.session && entry.session !== session && entry.at >= since && !acks.has(entry.id) && !superseded.has(entry.id))
        .sort((a, b) => a.at - b.at)
}

// The dispatches a host restart took out of the session's own queue: filed to this session before the
// plugin started, recent, neither answered nor replaced, never seen leaving the queue (`arrived`
// holds the message ids that did), and not waiting in it now. One the session read in the last minute
// before the restart is listed too: read twice is harmless, never read is not.
export function lostInRestart(delivered, acks, superseded, session, arrived, isQueued, startedAt, hours) {
    const since = startedAt - hours * 3_600_000
    return [...delivered.values()]
        .filter((entry) => entry.session === session && entry.messageId && entry.at >= since && entry.at < startedAt)
        .filter((entry) => !acks.has(entry.id) && !superseded.has(entry.id) && !arrived.has(entry.messageId) && !isQueued(entry.messageId))
        .sort((a, b) => a.at - b.at)
}

// The part of the rules page that travels with every request and every refresh: the text before its
// first level-2 heading, followed by a line naming where the rest is. The rest is read when it is
// needed, not carried on each step. If that part alone is over `maxBytes`, nothing of it travels and
// the line says so, so a page that grew past what a session can carry is seen, not silently sent.
export function standingRules(text, file, maxBytes) {
    const all = text.replace(/\r\n/g, '\n').trim()
    const lines = all.split('\n')
    const cut = lines.findIndex((line) => /^## /.test(line))
    const head = (cut < 0 ? all : lines.slice(0, cut).join('\n')).trim()
    const rest = cut < 0 ? '' : `The rest of ${file} (from line ${cut + 1}, ${lines.length - cut} lines) is read when it is needed; it is not repeated here.`
    if (Buffer.byteLength(head, 'utf8') > maxBytes) {
        return `The standing rules in ${file} are ${Buffer.byteLength(head, 'utf8')} bytes before its first level-2 heading, over the ${maxBytes} a session carries on every step; read the page itself, and tell the decision-maker the rules need cutting.`
    }
    return rest ? `${head}\n\n${rest}` : head
}

export const name = 'camel-oversight'
export const inject = ['agents', 'webServer', 'tools', 'systemPrompt', 'timer', 'workingDirectory']

// The directory this file was imported from, as the process sees it. It is the loading path, and the
// reload route reads it rather than assuming: the profile decides where the plugin comes from, and a
// sync into a directory nothing loads from would replace files no one runs.
const LOADED_FROM = path.dirname(fileURLToPath(import.meta.url))

const DEFAULTS = {
    logFile: path.join(os.homedir(), '.camel-oversight', 'log.jsonl'),
    sender: 'decision-maker',
    tailLimit: 400,
    turnsInState: 8,
    // The repository the watch measures; empty turns the watch off (the channel still works).
    repo: '',
    watchSeconds: 300,
    // How long one measurement may take before the beat gives it up and the next one starts afresh.
    // A slow host makes a measurement take many minutes; this is for one that never ends.
    measureSeconds: 1800,
    stateDir: '',
    buildHost: '',
    // The third line is how many runs hold a test slot, read from the host's own admission script:
    // a count of process names matching `ctest|camel` says how busy the machine looks, and the two
    // are exactly what a reader has to tell apart -- one run's slot can carry a wide plan and a
    // sweep that never took a slot of its own. A tree whose installed script cannot be read answers
    // -1, because "no slot is in use" is not something an unreadable table proves. The fourth line is
    // the four space categories the tool records beside the installs and runs, in MiB; it is read from
    // those records rather than measured, so the beat does not walk the archive. The fifth is the free
    // space of the home directory's disk, in KiB.
    buildProbe: 'cat /proc/loadavg; nproc; ~/camel-work/bin/host-slots.sh status 2>/dev/null | awk \'/^test:/{f=1;seen=1;next} /^[a-z]+:/{f=0} f && NF {n++} END {print (seen ? n+0 : -1)}\'; ~/camel-work/bin/host-slots.sh usage "$HOME/camel-work" 2>/dev/null; df -Pk ~ | awk \'NR==2 {print $4}\'',
    rulesFile: 'internal/collab/rules.md',
    rulesRefreshMinutes: 60,
    // The rules ride in every request and are injected again each refresh, so their size is paid on
    // every step of the coordinator's session. Only the page's opening part travels (up to its first
    // level-2 heading); past this many bytes even that part is replaced by a pointer to the page.
    rulesMaxBytes: 32 * 1024,
    // Unread dispatches the coordinator may have queued before a new one is refused with 'reorganize'.
    queueLimit: 3,
    // A tool call in the claimed session that has not returned after blockWarnMinutes is reported;
    // after blockCancelMinutes the turn is cancelled (queued messages kept) and the coordinator told why.
    blockWarnMinutes: 10,
    blockCancelMinutes: 30,
    // Never cancelled for blocking: cancelling a turn that waits on a subagent ends the subagent too.
    blockExempt: ['wait_agent'],
    // Calls that only wait on a background job. A queued dispatch reaches the session only when its turn
    // ends, so a session that waits in a loop of these never reads one: once a dispatch has been held
    // heldDispatchMinutes, the wait is ended and the turn handed back. Only a wait whose job outlives the
    // turn belongs here: cancelling a turn that waits on a subagent (`wait_agent`) ends the subagent
    // with it, and the lanes it was running are lost.
    waitTools: ['job_output'],
    heldDispatchMinutes: 2,
    // How old the running turn is before a dispatch queued behind it is added to its context instead.
    turnDeliverMinutes: 15,
    limits: {},
    // Where the pushed plugin is put and loaded from. The script that puts it there and the line it is
    // taken from are not paths of a checkout: a checkout's working tree may stand on another branch or
    // hold an unpushed edit (the main one is the author's workspace). Left null, the script is taken
    // from the same pushed line as the plugin (hotRef), and so is the commit; set them only to test a
    // change to the script itself.
    liveDir: 'D:\\Projects\\camel-oversight-live',
    syncScript: null,
    syncRef: null,
    // The half-day cleanup rides this beat: `camel-auto-cleanup.mjs --tick` reads the one policy
    // file and starts at most one background pass. The script path defaults beside the repository's
    // tools; the state and log default where the cleanup tool already keeps them.
    cleanup: true,
    cleanupScript: null,
    cleanupPolicy: null,
    cleanupState: null,
    cleanupLog: null,
    cleanupLocalRoot: null,
}

const clip = (text, n) => {
    const flat = String(text ?? '').replace(/\s+/g, ' ').trim()
    return flat.length > n ? flat.slice(0, n - 1) + '…' : flat
}

const textOf = (content) =>
    Array.isArray(content)
        ? content.filter((block) => block && block.type === 'text').map((block) => block.text).join(' ')
        : ''

/// One line per session event; the kinds that say nothing about progress are left out.
function summarize(event) {
    const d = event.data || {}
    switch (event.type) {
        case 'turn/start':
            return `turn ${d.turn} started`
        case 'turn/end':
            return `turn ${d.turn} ended (${d.reason && d.reason.kind ? d.reason.kind : 'done'})`
        case 'user/message':
            return `user: ${clip(textOf(d.content), 300)}`
        case 'assistant/message':
            return `assistant: ${clip(textOf(d.message && d.message.content), 300)}${d.interrupted ? ' [interrupted]' : ''}`
        case 'tool/call':
            return `call ${d.name}(${clip(d.arguments, 200)})`
        case 'tool/result':
            return d.error
                ? `result: error ${d.error.code}${d.error.reason ? ' ' + clip(d.error.reason, 160) : ''}`
                : `result: ${clip(textOf(d.message && d.message.content), 160)}`
        default:
            return null
    }
}

// Values that belong to one machine (the build host's ssh name, where the log goes) live in a file on
// that machine, not in the repository's patch: two layers that both insert this plugin leave only one
// of them mounted, and the one that wins need not be the one that carries the values.
const LOCAL_CONFIG = path.join(os.homedir(), '.camel-oversight', 'config.json')

export function apply(ctx, rawConfig) {
    let local = {}
    try {
        if (existsSync(LOCAL_CONFIG)) local = JSON.parse(readFileSync(LOCAL_CONFIG, 'utf8'))
    } catch (error) {
        ctx.logger && ctx.logger.warn(`camel-oversight: ${LOCAL_CONFIG} is not JSON: ${error.message}`)
    }
    const config = { ...DEFAULTS, ...(rawConfig || {}), ...local }

    // ---- durable log: deliveries and acknowledgements survive a restart ----------------------
    const delivered = new Map() // id -> {id, at, mode, text}
    const acks = new Map() // id -> {id, at, status, note}
    // Both ledgers grow with every reminder delivered and every acknowledgement taken, and nothing ever
    // reads an old one back: after days of watching they are tens of thousands of entries the plugin
    // holds alive. They are trimmed to the newest few hundred, oldest first.
    const trimLedger = (map, limit) => {
        while (map.size > limit) {
            const first = map.keys().next()
            if (first.done) break
            map.delete(first.value)
        }
    }
    // An answer is kept for as long as the dispatch it answers is: the two are one record. Bounding
    // each on its own let a burst of answers push out the answers to dispatches still in memory, which
    // then read as unanswered and were owed again.
    const keepAcksOfDelivered = () => {
        for (const id of [...acks.keys()]) if (!delivered.has(id)) acks.delete(id)
    }
    const superseded = new Map() // id -> the id of the dispatch that replaced it before it was read
    const arrived = new Set() // the message ids of dispatches seen to have left the queue, so read
    const startedAt = Date.now()
    let restartChecked = false // whether the queue a restart may have emptied has been looked at
    let claimed = null // the session that called oversight_claim last
    let dmLastSeen = null // the last request the oversight client made
    const promptReach = { target: 0, other: 0, none: 0 } // whom the prompt context was assembled for
    const tells = [] // what the model sent with oversight_tell
    const told = new Set() // rule:key of the rule-raised tells already sent, so a run is told once
    const gates = [] // every binding and dispatch the lines' rules did not simply pass; see gate()
    const binding = new Map() // child (id or name) -> its slot row; see slots.js
    const record = (entry) => {
        try {
            mkdirSync(path.dirname(config.logFile), { recursive: true })
            appendFileSync(config.logFile, JSON.stringify(entry) + '\n')
        } catch (error) {
            ctx.logger && ctx.logger.warn(`camel-oversight: could not write the log: ${error.message}`)
        }
    }
    if (existsSync(config.logFile)) {
        for (const line of readFileSync(config.logFile, 'utf8').split('\n')) {
            if (!line.trim()) continue
            try {
                const entry = JSON.parse(line)
                if (entry.kind === 'say') { delivered.set(entry.id, entry); trimLedger(delivered, 500) }
                if (entry.kind === 'ack') acks.set(entry.id, entry)
                if (entry.kind === 'superseded') superseded.set(entry.id, entry.by)
                if (entry.kind === 'claim') claimed = entry.session
                if (entry.kind === 'arrived') arrived.add(entry.messageId)
                if (entry.kind === 'injected' && entry.messageId && delivered.has(entry.id)) delivered.get(entry.id).messageId = entry.messageId
                if (entry.kind === 'tell') {
                    if (entry.tellKey) told.add(entry.tellKey)
                    tells.push(entry)
                    // The same bound as a live tell (below): the log keeps every one, memory the last 200.
                    if (tells.length > 200) tells.splice(0, tells.length - 200)
                }
                if (entry.kind === 'bind' || entry.kind === 'unbind') applyEntry(binding, entry)
                if (entry.kind === 'gate') gates.push(entry)
            } catch {
                // A torn last line from a crash is skipped; the rest of the log still holds.
            }
        }
        keepAcksOfDelivered()
    }

    // ---- what the sessions are doing ---------------------------------------------------------
    const tails = new Map() // session id -> [{seq, time, type, line}]
    // How many events each live session has produced since this process started: the host keeps a
    // session's history in its own memory, so this is the reading that says which sessions the heap
    // grows with.
    const volume = new Map() // session id -> events
    const since = new Map() // agent id -> time its status last changed
    // The claimed session's tool calls that have not returned, and its last assistant text: what the
    // drift checks below read (a call that blocks the session, a turn that ends by asking the owner).
    const pendingCalls = new Map() // callId -> {name, at, warned}
    let lastAssistantText = ''
    let onTargetEvent = () => {}
    ctx.effect(() =>
        ctx.on('session/event', (session, event) => {
            const id = String(session.id)
            if (id === claimed) onTargetEvent(event)
            volume.set(id, (volume.get(id) || 0) + 1)
            const line = summarize(event)
            if (line === null) return
            const tail = tails.get(id) || []
            tail.push({ seq: event.seq, time: event.time, type: event.type, line })
            if (tail.length > config.tailLimit) tail.splice(0, tail.length - config.tailLimit)
            tails.set(id, tail)
        }),
    )
    ctx.effect(() =>
        ctx.on('agent/status', ({ agent }) => {
            since.set(String(agent.id), Date.now())
        }),
    )

    const headerOf = (agent) => (agent && agent.session && agent.session.header) || {}
    // The subagent runtime is not a dependency of the whole plugin (the channel works without it); it is
    // bound when present, the way DSH's own plugins bind an optional service, and released with it.
    let subagentsRef = null
    if (typeof ctx.inject === 'function') ctx.inject(['subagents'], (inner) => {
        const bound = inner.subagents
        subagentsRef = bound
        inner.effect(() => () => {
            if (subagentsRef === bound) subagentsRef = null
        })
    })
    const subagentService = () => subagentsRef || ctx.get('subagents')
    // A root session is one no other session spawned: the coordinator's own, never a lane.
    const isRoot = (agent) => {
        if (!agent) return false
        const subagents = subagentService()
        try {
            if (subagents && typeof subagents.rootOf === 'function') return subagents.rootOf(agent) === agent
        } catch {
            // fall through to the session header
        }
        return !headerOf(agent).parentSession
    }
    const lastEventAt = (id) => {
        const tail = tails.get(id)
        return tail && tail.length ? tail[tail.length - 1].time : null
    }

    // A root session is one that no other session spawned. Every one is listed in the state, with
    // its directory, so the reader can see which sessions exist and which one is the target.
    const roots = () => ctx.agents.list().filter(isRoot)
    const sessionsNow = () =>
        roots().map((agent) => {
            const id = String(agent.id)
            return {
                id,
                cwd: headerOf(agent).cwd ?? null,
                createdAt: headerOf(agent).createdAt ?? null,
                status: agent.status,
                since: since.get(id) ?? null,
                lastEventAt: lastEventAt(id),
                claimed: claimed === id,
            }
        })

    // The session a message lands in: the one a request names, else the one that last called
    // oversight_claim. A process holds many sessions and none is guessed at: with no claim, or a
    // claimed session that has ended, there is no target and a delivery is refused.
    const target = (named) => ctx.agents.get(named || claimed || '') || null

    // One line per recent turn: its start, the tools it called, and how it ended.
    const recentTurns = (id, count) => {
        const tail = tails.get(id) || []
        const turns = []
        let current = null
        for (const entry of tail) {
            if (entry.type === 'turn/start') {
                current = { start: entry.time, lines: [], end: null }
                turns.push(current)
            } else if (current) {
                if (entry.type === 'turn/end') current.end = entry.line
                else if (entry.type === 'tool/call') current.lines.push(entry.line.slice(5, 60))
            }
        }
        return turns.slice(-count).map((turn) => ({
            started: turn.start,
            ended: turn.end,
            calls: turn.lines.length,
            tools: [...new Set(turn.lines.map((line) => line.split('(')[0]))],
        }))
    }

    const answer = (res, status, value) => {
        const body = JSON.stringify(value)
        res.writeHead(status, {
            'content-type': 'application/json; charset=utf-8',
            'content-length': Buffer.byteLength(body),
            'cache-control': 'no-store',
        })
        res.end(body)
    }

    const readBody = (req, limit = 64 * 1024) =>
        new Promise((resolve, reject) => {
            const chunks = []
            let size = 0
            req.on('data', (chunk) => {
                size += chunk.length
                if (size > limit) {
                    reject(new Error(`body longer than ${limit} bytes`))
                    req.destroy()
                    return
                }
                chunks.push(chunk)
            })
            req.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')))
            req.on('error', reject)
        })

    const route = (pathname, method, handler) =>
        ctx.effect(() =>
            ctx.webServer.register({
                kind: 'exact',
                path: pathname,
                handler: async (req, res) => {
                    if (req.method !== method) return answer(res, 405, { error: `use ${method}` })
                    const url = new URL(req.url, 'http://local')
                    // The oversight client names itself, so its absence can be read: the GUI
                    // polls the same routes and must not count as the other side being there.
                    if (url.searchParams.get('client') === 'dm') dmLastSeen = Date.now()
                    try {
                        await handler(req, res, url)
                    } catch (error) {
                        answer(res, 500, { error: clip(error && error.message ? error.message : error, 300) })
                    }
                },
            }),
        )

    // A dispatch is owed an answer once the coordinator has read it. One still waiting in its queue is
    // listed by `queuedDispatches`, not here: naming its id before its text arrives asks for an
    // answer to a message the coordinator cannot see.
    const pending = () => {
        const agent = target()
        return [...delivered.values()]
            .filter((entry) => !acks.has(entry.id) && !superseded.has(entry.id))
            .filter((entry) => !(agent && entry.messageId && stillQueued(agent, entry.messageId)))
            .map((entry) => entry.id)
    }

    // Whether a message is still waiting in the agent's queue, unread.
    const stillQueued = (agent, messageId) => {
        const inbox = agent && agent.inbox
        if (!inbox) return false
        return [...(inbox.nextTurn || []), ...(inbox.nextStep || [])].some((message) => message && message.id === messageId)
    }
    // The dispatches the coordinator has not read yet, oldest first.
    const queuedDispatches = (agent) =>
        [...delivered.values()]
            .filter((entry) => entry.messageId && !superseded.has(entry.id) && stillQueued(agent, entry.messageId))
            .sort((a, b) => a.at - b.at)
            .map((entry) => entry.id)

    // ---- the push half: a server-sent event stream ----------------------------------------------
    // What the coordinator says back (an acknowledgement, a message of its own, the claimed session
    // ending) is pushed to every open /oversee/events stream as it happens, so the reader learns it
    // without polling. A comment line every 25 seconds keeps proxies from closing an idle stream.
    // Every event worth replaying is kept (and rebuilt from the log at load), so a reader that lost
    // the stream -- a tailnet hiccup, a restart on either side -- asks for what it missed with
    // `?since=<ms>` instead of losing it.
    const streams = new Set()
    // The streams the oversight client holds open. An open one is that side being there now, however
    // long ago it last sent a request.
    const dmStreams = new Set()
    const dmSeenAt = () => (dmStreams.size > 0 ? Date.now() : dmLastSeen)
    const replayable = []
    const remember = (event) => {
        if (event.kind === 'beat') return
        replayable.push(event)
        if (replayable.length > 500) replayable.splice(0, replayable.length - 500)
    }
    for (const entry of [...acks.values(), ...tells]) remember(entry)
    replayable.sort((a, b) => a.at - b.at)
    const emit = (event) => {
        remember(event)
        const frame = `data: ${JSON.stringify(event)}\n\n`
        for (const res of streams) res.write(frame)
    }
    ctx.effect(() =>
        ctx.on('agent/disposed', ({ agent }) => {
            if (String(agent.id) === claimed) emit({ kind: 'session-ended', session: claimed, at: Date.now() })
        }),
    )

    // The lanes are the live agents of the target session's subagent tree, read from the process every
    // time they are asked for, so the count cannot go stale the way a hand-kept table does. It is the
    // live set, not the durable catalog: the catalog read (`listDescendants`) walks every child's
    // history and does not return within seconds, and a lane that is not live is not a lane at work.
    // A lane run by another process is not in this process and is not counted.
    // Tree membership by the sessions' own headers: a child session records its parent, so following
    // `parentSession` upwards from a live agent reaches the root it belongs to. This needs nothing but
    // the agents list; the subagent runtime, when it is bound, only supplies the lanes' names.
    const rootIdOf = (agent) => {
        let current = agent
        for (let depth = 0; current && depth < 16; depth += 1) {
            const parent = headerOf(current).parentSession
            if (!parent) return String(current.id)
            const next = ctx.agents.get(parent)
            if (!next) return String(parent)
            current = next
        }
        return null
    }
    const lanesOf = async (id) => {
        const subagents = subagentService()
        const root = id ? ctx.agents.get(id) : null
        if (!root) return { unreadable: 'no claimed session' }
        const members = []
        for (const agent of ctx.agents.list()) {
            if (agent === root) continue
            let inTree = rootIdOf(agent) === String(root.id)
            if (!inTree && subagents && typeof subagents.rootOf === 'function') {
                try {
                    inTree = subagents.rootOf(agent) === root
                } catch {
                    inTree = false
                }
            }
            if (!inTree) continue
            let name = String(agent.id)
            try {
                if (subagents && typeof subagents.namesOf === 'function') name = subagents.namesOf(agent).self
            } catch {
                // an agent whose tree is being torn down keeps its id as its name
            }
            members.push({ id: String(agent.id), name, activity: agent.status === 'running' ? 'running' : 'idle', since: since.get(String(agent.id)) ?? null })
        }
        // Every child is counted in `running`/`total`; what the reminders and the band judge is `slots`,
        // by the binding table (children with no row are buffer, rows with no child are `stale`).
        const placed = classify(members, binding)
        return {
            running: members.filter((m) => m.activity === 'running').length,
            total: members.length,
            devSlots: limitsNow().devSlots,
            slots: placed.slots,
            stale: placed.stale,
            external: placed.external,
            lanes: placed.members,
        }
    }

    // ---- lines and cards --------------------------------------------------------------------------
    // Everything about them is decided by lines.js, which is loaded again when the pushed line changes
    // it. This file only carries: what git and the live children say goes in, and what comes out is
    // recorded, told and answered.
    let linesSeen = null // the last look: { data, hands, halted, memo, trees, error }
    const lookAtLines = async () => {
        const runner = (args) => gitIn(config.repo, args)
        try {
            const data = await hot.lines.module.loadLines(runner, await hotRef(config.repo))
            if (!data) {
                linesSeen = null
                return
            }
            const seen = await lanesOf(claimed)
            const members = Array.isArray(seen.lanes) ? seen.lanes : []
            const trees = await hot.lines.module.readTrees(runner)
            const hands = hot.lines.module.handsOf(data.lines, members, trees)
            const refs = await hot.lines.module.readRefs(runner, 'origin', data.handed)
            const running = reading && reading.panel && Array.isArray(reading.panel.running) ? reading.panel.running : []
            const look = hot.lines.module.haltedLines(data.lines, hands, refs, running.map((one) => one.branch), linesSeen ? linesSeen.memo : {}, Date.now())
            linesSeen = { data, hands, members, trees, refs, ...look, strays: hot.lines.module.strays(data.lines, hands, members), error: null }
        } catch (error) {
            // A file that does not read keeps the last look in force and is said; it never turns the
            // rules off.
            linesSeen = { ...(linesSeen || { data: null, memo: {} }), error: String(error && error.message) }
        }
    }
    const gate = (verb, subject, judged) => {
        if (judged.verdict === 'pass') return judged
        const entry = { kind: 'gate', at: Date.now(), verb, subject, ...judged }
        gates.push(entry)
        if (gates.length > 200) gates.splice(0, gates.length - 200)
        record(entry)
        const said = { refused: '已拒绝', forced: '强行通过', 'would-refuse': '试运行，本该拒绝' }[judged.verdict]
        const told = { kind: 'tell', at: Date.now(), urgent: judged.verdict === 'forced', text: `[线与卡] ${verb} ${subject}：${said}。${judged.why}`, session: claimed }
        tells.push(told)
        if (tells.length > 200) tells.splice(0, tells.length - 200)
        record(told)
        emit(told)
        return judged
    }
    const linesState = () => {
        if (!linesSeen) return null
        if (!linesSeen.data) return { error: linesSeen.error }
        const { data, hands, refs, halted, trees } = linesSeen
        const view = (line) => hot.lines.module.viewOf(data, line, refs, hands, halted, gates)
        return {
            mode: data.mode,
            error: linesSeen.error,
            report: hot.lines.module.report(data.lines, view, Date.now()),
            hands,
            halted: [...halted],
            strays: linesSeen.strays,
            trees: Object.fromEntries(trees),
            gates: gates.slice(-40),
        }
    }
    // A child is known by its id or its name; the table and the rules are asked by its id.
    const idOf = (agent) => {
        const key = String(agent).trim()
        const found = ((linesSeen && linesSeen.members) || []).find((one) => one.id === key || one.name === key)
        return found ? found.id : key
    }

    // The one way a row enters the table, for the model's tool and the channel's route.
    const bindRow = async ({ agent, slot, lane, worktree, card, blocks, force }) => {
        if (slot !== EXTERNAL_SLOT) await lookAtLines()
        card = card ? String(card).trim() : null
        // Not a judgement the lines may only watch: a path is no card's id, and a row that holds one names nothing.
        if (card && /[\\/]|\.toml$/.test(card)) return { error: `'${card}' is a file, not a card: give the card's id, such as C-1216-542` }
        if (slot !== EXTERNAL_SLOT) {
            if (!linesSeen || !linesSeen.data) return { error: 'the pushed line carries no lines and cards, so a binding cannot be checked against a card' }
            // A branch is named after its card, so a binding that gives the branch has given the card.
            if (!card && lane) card = hot.lines.module.cardOfBranch(hot.lines.module.cardIds(linesSeen.data.lines), String(lane))
            const asked = { agent: idOf(agent), slot, card, blocks: blocks || '', force: force || '' }
            const judged = gate('绑定', `${agent} → ${asked.card || slot}`, hot.lines.module.judgeBind(linesSeen.data, linesSeen.hands, asked))
            if (judged.verdict === 'refused') return { error: judged.why }
        }
        const entry = { kind: 'bind', at: Date.now(), agent: String(agent).trim(), slot, lane: lane ? String(lane) : null, worktree: worktree ? String(worktree) : null, card }
        applyEntry(binding, entry)
        record(entry)
        return { entry, workdir: await setRowWorkdir(entry) }
    }

    // A row that names a worktree makes it the bound session's working directory at bind and at a
    // rebind; a session not yet live gets it when it is created. Unbinding leaves the directory where
    // it is. A relative path, a missing directory or a session that is not live is reported in the
    // bind answer and the log, not thrown: the row is still written.
    const liveAgentFor = (named) => {
        const key = String(named).trim()
        const byId = ctx.agents.get(idOf(key))
        if (byId) return byId
        const members = [...((linesSeen && linesSeen.members) || []), ...(Array.isArray(lanesNow.lanes) ? lanesNow.lanes : [])]
        const member = members.find((one) => one.id === key || one.name === key)
        if (member && ctx.agents.get(member.id)) return ctx.agents.get(member.id)
        const subagents = subagentService()
        if (subagents && typeof subagents.namesOf === 'function') {
            for (const one of ctx.agents.list()) {
                try {
                    if (subagents.namesOf(one).self === key) return one
                } catch {
                    // an agent whose tree is being torn down keeps its id as its name
                }
            }
        }
        return null
    }
    const applyWorkdir = async (named, worktree, live = null) => {
        const wanted = String(worktree)
        if (!path.isAbsolute(wanted)) return { ok: false, worktree: wanted, error: `worktree is not an absolute path: ${wanted}` }
        const service = ctx.workingDirectory
        if (!service || typeof service.set !== 'function') return { ok: false, worktree: wanted, error: 'the workingDirectory service is not available' }
        const agent = live || liveAgentFor(named)
        if (!agent) return { ok: false, worktree: wanted, error: `agent ${String(named).trim()} is not live` }
        try {
            const cwd = await service.set(agent, wanted)
            return { ok: true, agent: String(agent.id), worktree: wanted, cwd }
        } catch (error) {
            return { ok: false, agent: String(agent.id), worktree: wanted, error: clip(error && error.message ? error.message : error, 300) }
        }
    }
    const setRowWorkdir = async (entry, live = null) => {
        if (!entry.worktree) return null
        const outcome = await applyWorkdir(entry.agent, entry.worktree, live)
        record({ kind: 'workdir', at: Date.now(), agent: entry.agent, worktree: outcome.worktree, ok: outcome.ok, ...(outcome.cwd ? { cwd: outcome.cwd } : {}), ...(outcome.error ? { error: outcome.error } : {}) })
        return outcome
    }
    // The row a newly created session answers to: its id, or its name as the table and the host know it.
    const rowForAgent = (agent) => {
        const key = String(agent.id)
        if (binding.has(key)) return binding.get(key)
        const subagents = subagentService()
        if (subagents && typeof subagents.namesOf === 'function') {
            try {
                const named = binding.get(subagents.namesOf(agent).self)
                if (named) return named
            } catch {
                // an agent whose tree is being torn down keeps its id as its name
            }
        }
        const member = ((linesSeen && linesSeen.members) || []).find((one) => one.id === key)
        if (member && binding.has(member.name)) return binding.get(member.name)
        for (const [rowKey, row] of binding) if (idOf(rowKey) === key) return row
        return null
    }
    ctx.effect(() =>
        ctx.on('agent/created', ({ agent }) => {
            const row = rowForAgent(agent)
            if (!row || !row.worktree) return
            void setRowWorkdir({ agent: row.agent, worktree: row.worktree }, agent).catch((error) => {
                ctx.logger && ctx.logger.warn(`camel-oversight: could not set the working directory of ${row.agent}: ${error.message}`)
            })
        }),
    )

    // ---- the watch ----------------------------------------------------------------------------------
    // Every watchSeconds the plugin measures and runs the rules. An alert becomes a reminder once its
    // condition has held for the rule's `hold` and the same alert was not delivered within its
    // `cooldown` (an alert whose reading changed is new). All reminders due in one beat are delivered
    // as one message, at the loudest level among them.
    // Limits are read afresh at each beat: the rules file's defaults, then the plugin config, then
    // the local config file, so a threshold changes without a restart.
    const limitsNow = () => {
        let local = {}
        try {
            if (existsSync(LOCAL_CONFIG)) local = JSON.parse(readFileSync(LOCAL_CONFIG, 'utf8')).limits || {}
        } catch {
            local = {}
        }
        return { ...hot.rules.module.DEFAULT_LIMITS, ...(config.limits || {}), ...local }
    }
    let reading = null
    let lanesNow = { unreadable: 'not measured yet' }
    const alerts = new Map() // rule id -> {since, key, text, level, lastDelivered, lastKey}
    const reminders = [] // the most recent deliveries, newest last
    let lastRefresh = 0
    let beating = false
    let beatError = null // what the last beat failed on; the same failure is told once

    const unackedOlderThan = (minutes) =>
        [...delivered.values()]
            // A dispatch another one replaced (`supersedes`) is answered by the answer to the replacement.
            .filter((entry) => !acks.has(entry.id) && !superseded.has(entry.id) && Date.now() - entry.at > minutes * 60_000)
            .map((entry) => entry.id)
    // The plugin's own messages never pile up: a reminder or a rules refresh that is still unread when
    // the next one of its kind is sent is replaced by it, since the newer one is computed from fresher
    // readings and says everything the older one did.
    const lastOfKind = new Map() // 'reminder' | 'rules' -> message id still possibly queued
    const sendToTarget = (agent, level, text, kind = 'reminder') => {
        const message = Object.freeze({
            id: randomUUID(),
            role: 'user',
            source: Object.freeze({ kind: 'user' }),
            content: Object.freeze([Object.freeze({ type: 'text', text })]),
        })
        const previous = lastOfKind.get(kind)
        if (previous && stillQueued(agent, previous)) agent.inbox.remove(previous)
        lastOfKind.set(kind, message.id)
        // DSH has three ways in. inject adds to the running turn's context and starts nothing; steer goes
        // in at the running turn's next step and, with no turn running, waits for one; followup is a new
        // message after the current turn and starts one when the session is idle. So only followup wakes
        // an idle session: urgent and wake reminders use it then, steer and inject only while a turn runs.
        if (agent.status !== 'running' && (level === 'urgent' || level === 'wake')) return agent.followup(message), 'followup'
        if (level === 'urgent') return agent.steer(message), 'steer'
        return agent.inject(message), 'inject'
    }

    const deliver = (due, now) => {
        const agent = target()
        const LEVELS = hot.rules.module.LEVELS
        const level = due.reduce((top, alert) => (LEVELS[alert.level] > LEVELS[top] ? alert.level : top), 'quiet')
        const rulesModule = hot.rules.module
        const staleMs = rulesModule.staleAfterMs(config.watchSeconds)
        const text = `[oversight · 提醒]\n${due.map((alert) => `- ${rulesModule.ageReading(alert.text, alert.readAt, Date.now(), staleMs)}`).join('\n')}`
        const mode = agent ? sendToTarget(agent, level, text) : 'held (no claimed session)'
        const entry = { kind: 'reminder', at: now, readAt: reading.at, level, mode, rules: due.map((alert) => alert.id), text }
        record(entry)
        emit(entry)
        reminders.push(entry)
        if (reminders.length > 50) reminders.splice(0, reminders.length - 50)
        if (!agent) return
        for (const alert of due) {
            const state = alerts.get(alert.id)
            state.lastDelivered = now
            state.lastKey = alert.key
        }
    }

    // ---- keeping the standing rules in front of the coordinator --------------------------------------
    // A long-running session forgets what its skill said and drifts: it asks the owner, it runs a long
    // job in the foreground and cannot answer. Three layers, each measurable:
    //   always      the rules text is part of the claimed session's prompt context at every step
    //               (`promptReach` counts which sessions the prompt actually reached);
    //   periodic    every rulesRefreshMinutes, and right after a claim, the rules are injected into the
    //               session's context -- this path does not depend on the prompt reaching it;
    //   on sight    a turn that ends by asking the owner, or a call to a question tool, gets a reminder at
    //               once; a tool call that blocks the session is reported, and cancelled when it lasts.
    let rulesText = ''
    const loadRules = async () => {
        if (!config.repo) return
        // As pushed, not as the checkout's working tree has it mid-merge (see hotRef).
        const pushed = await pushedText(config.repo, config.rulesFile)
        const text = pushed !== null ? pushed : await readFile(path.join(config.repo, config.rulesFile), 'utf8').catch(() => '')
        if (text.trim()) rulesText = standingRules(text, config.rulesFile, config.rulesMaxBytes)
    }
    void loadRules()

    const nudge = (id, level, text, how) => {
        const agent = target()
        const now = Date.now()
        const mode = agent ? (how ? how(agent) : sendToTarget(agent, level, text)) : 'held (no claimed session)'
        const entry = { kind: 'reminder', at: now, level, mode, rules: [id], text }
        record(entry)
        emit(entry)
        reminders.push(entry)
        if (reminders.length > 50) reminders.splice(0, reminders.length - 50)
    }

    const refreshRules = async (now, force = false) => {
        const agent = target()
        if (!agent || !rulesText) return
        if (!force && now - lastRefresh < config.rulesRefreshMinutes * 60_000) return
        const tail = tails.get(String(agent.id)) || []
        const active = tail.length > 0 && now - tail[tail.length - 1].time < 60 * 60_000
        if (!force && !active) return
        lastRefresh = now
        sendToTarget(agent, 'quiet', `[oversight · 铁律复读]\n${rulesText}`, 'rules')
        const entry = { kind: 'reminder', at: now, level: 'quiet', mode: 'inject', rules: ['rules-refresh'], text: '铁律复读' }
        record(entry)
        reminders.push(entry)
    }

    // A turn that ends by asking the owner: the last assistant text ends in a question mark, or asks for
    // a decision in so many words. The owner is not there to answer; the rule is to go on with the default.
    const ASKS = /(请问|要不要|你希望|是否需要|需要我|确认一下|等你|请你决定|你来定|你看呢|行吗|可以吗|你说一声|不说我就|你点头|你同意的话|你若同意|由你定|你定|你否决|Should I|Would you like|Let me know|shall I)/i
    const asksOwner = (text) => {
        const tailText = String(text || '').trim().slice(-400)
        return tailText !== '' && (/[?？]\s*$/.test(tailText) || ASKS.test(tailText))
    }
    let lastAskNudge = 0
    let lastTurn = null
    const QUESTION_TOOLS = new Set(['ask_user_question', 'ask_user'])
    onTargetEvent = (event) => {
        const d = event.data || {}
        const at = event.time || Date.now()
        if (event.type === 'tool/call') {
            pendingCalls.set(String(d.callId), { name: d.name, at, warned: false })
            if (QUESTION_TOOLS.has(d.name) && Date.now() - lastAskNudge > 10 * 60_000) {
                lastAskNudge = Date.now()
                nudge('asked-owner', 'urgent', '[oversight · 纠偏] 你在向负责人提问。铁律 1：不问负责人、不等——按默认做法继续；真有问题就用 oversight_tell 直接问决策者（问句、读数、默认做法）。')
            }
        } else if (event.type === 'tool/result') {
            const callId = d.message && d.message.source ? d.message.source.callId : d.callId
            pendingCalls.delete(String(callId))
        } else if (event.type === 'assistant/message') {
            lastAssistantText = textOf(d.message && d.message.content)
        } else if (event.type === 'turn/start') {
            lastAssistantText = ''
        } else if (event.type === 'turn/end') {
            pendingCalls.clear()
            const aborted = d.reason && d.reason.kind === 'aborted'
            // What the turn ended on, for the rules: a turn that ends on a promise ("I will ... after ...")
            // leaves the work to a message that may never come.
            lastTurn = { at, text: String(lastAssistantText || ''), aborted: Boolean(aborted) }
            if (!aborted && asksOwner(lastAssistantText) && Date.now() - lastAskNudge > 10 * 60_000) {
                lastAskNudge = Date.now()
                nudge('asked-owner', 'wake', '[oversight · 纠偏] 你上一轮以问句结束，在等负责人回答。铁律 1：不问负责人、不等——按默认做法继续干；真有问题就用 oversight_tell 直接问决策者（问句、读数、两三条路各带代价、默认做法）。')
            }
        }
    }

    // A call that does not return blocks the session: dispatches queue behind it, reminders cannot reach
    // it, and nobody can talk to it. Reported at blockWarnMinutes; at blockCancelMinutes the turn is
    // cancelled with its queued messages kept, and the coordinator is told why in the next turn.
    const checkBlocking = () => {
        const agent = target()
        if (!agent) return
        const now = Date.now()
        // A call that only waits on a background job that outlives the turn loses nothing when
        // interrupted: the job keeps running. While such a wait holds dispatches behind it, the turn is
        // ended at once, not after blockCancelMinutes, since the dispatches cannot arrive any other way.
        const held = [...delivered.values()].filter(
            (entry) => entry.messageId && !superseded.has(entry.id) && stillQueued(agent, entry.messageId) &&
                now - entry.at >= (config.heldDispatchMinutes ?? 10) * 60_000,
        )
        for (const [callId, call] of pendingCalls) {
            if ((config.blockExempt || []).includes(call.name)) continue
            if (held.length && (config.waitTools || ['job_output']).includes(call.name)) {
                pendingCalls.delete(callId)
                const text = `[oversight · 纠偏] 你在 ${call.name} 上等后台任务，而 ${held.length} 条派工（${held.map((e) => e.id).join('、')}）排在这一轮之后到不了。插件结束了这一轮，后台任务照常在跑。先读派工，读数好了推送会叫醒你（铁律：你只做判断，不在会话里久等）。`
                nudge('wait-ended', 'urgent', text, (a) => {
                    a.cancel({ kind: 'user' }, { keepInbox: true })
                    a.followup(Object.freeze({
                        id: randomUUID(), role: 'user', source: Object.freeze({ kind: 'user' }),
                        content: Object.freeze([Object.freeze({ type: 'text', text })]),
                    }))
                    return 'cancel+followup'
                })
                continue
            }
            const minutes = (now - call.at) / 60_000
            if (minutes >= config.blockCancelMinutes) {
                pendingCalls.delete(callId)
                nudge('blocked-cancelled', 'urgent',
                    `[oversight · 纠偏] 工具调用 ${call.name} 阻塞会话 ${Math.round(minutes)} 分钟，插件已中断那一轮（排队的消息都保留）。铁律"你只做判断"：会话只做判断；长活交车道或后台运行，不占住会话——否则派工与提醒都进不来。`,
                    (a) => {
                        a.cancel({ kind: 'user' }, { keepInbox: true })
                        a.followup(Object.freeze({
                            id: randomUUID(), role: 'user', source: Object.freeze({ kind: 'user' }),
                            content: Object.freeze([Object.freeze({ type: 'text', text: `[oversight · 纠偏] 工具调用 ${call.name} 阻塞会话 ${Math.round(minutes)} 分钟，插件已中断那一轮（排队的消息都保留）。铁律"你只做判断"：会话只做判断；长活交车道或后台运行，不占住会话。接着干，别重跑那条阻塞命令。` })]),
                        }))
                        return 'cancel+followup'
                    })
            } else if (minutes >= config.blockWarnMinutes && !call.warned) {
                call.warned = true
                nudge('blocking', 'wake', `协调者的工具调用 ${call.name} 已阻塞会话 ${Math.round(minutes)} 分钟；到 ${config.blockCancelMinutes} 分钟插件会中断那一轮。`, () => 'reported')
            }
        }
    }
    // A dispatch is queued for the next turn so that it does not interrupt the running one. A turn that
    // runs on and on (each handback a lane sends continues it) never ends, and the dispatch never
    // arrives. Once the running turn is turnDeliverMinutes old, a dispatch still queued behind it is
    // taken out of the queue and added to the turn's context instead: it is read at the next step, and
    // the turn is neither cancelled nor steered.
    const deliverIntoLongTurns = () => {
        const agent = target()
        if (!agent || agent.status !== 'running') return
        const started = since.get(String(agent.id))
        const now = Date.now()
        if (typeof started !== 'number' || now - started < (config.turnDeliverMinutes ?? 15) * 60_000) return
        for (const entry of delivered.values()) {
            if (entry.kind !== 'say' || !entry.messageId || superseded.has(entry.id) || !stillQueued(agent, entry.messageId)) continue
            if (!agent.inbox.remove(entry.messageId)) continue
            const minutes = Math.round((now - started) / 60_000)
            const message = Object.freeze({
                id: randomUUID(),
                role: 'user',
                source: Object.freeze({ kind: 'user' }),
                content: Object.freeze([Object.freeze({ type: 'text', text: `[${config.sender} · ${entry.id}${entry.about ? ` · ${entry.about}` : ''} · 本轮已跑 ${minutes} 分钟，随这一步送达] ${entry.text}` })]),
            })
            agent.inject(message)
            entry.messageId = message.id
            entry.mode = 'injected'
            record({ kind: 'injected', id: entry.id, at: now, turnMinutes: minutes, messageId: message.id })
        }
    }

    // What waits in a session's queue is in the host's memory only, so a restart of the host drops it
    // while the ledger still says delivered. Once the session is back, the first pass sends again what
    // was lost; every pass writes down which dispatches have left the queue, which is how the next
    // start tells the read ones from the lost ones.
    const accountForQueue = () => {
        const agent = target()
        if (!agent || !agent.inbox) return
        if (!restartChecked) {
            const lost = lostInRestart(delivered, acks, superseded, String(agent.id), arrived, (id) => stillQueued(agent, id), startedAt, REDELIVER_HOURS)
            redeliver(agent, lost, '在宿主重启时可能没有送到')
            restartChecked = true
        }
        for (const entry of delivered.values()) {
            if (!entry.messageId || entry.session !== String(agent.id) || arrived.has(entry.messageId) || stillQueued(agent, entry.messageId)) continue
            arrived.add(entry.messageId)
            record({ kind: 'arrived', id: entry.id, messageId: entry.messageId, at: Date.now() })
        }
        const kept = new Set([...delivered.values()].map((entry) => entry.messageId))
        for (const id of arrived) if (!kept.has(id)) arrived.delete(id)
    }

    // Same rule as the beat below: a check that throws is logged, never left to stop the host.
    ctx.effect(() => ctx.timer.interval(() => {
        try {
            accountForQueue()
        } catch (error) {
            ctx.logger && ctx.logger.warn(`camel-oversight: accounting for the queue failed: ${error && error.message}`)
        }
        try {
            deliverIntoLongTurns()
        } catch (error) {
            ctx.logger && ctx.logger.warn(`camel-oversight: delivering into a long turn failed: ${error && error.message}`)
        }
        try {
            checkBlocking()
        } catch (error) {
            ctx.logger && ctx.logger.warn(`camel-oversight: the blocking check failed: ${error && error.message}`)
        }
    }, 60_000))

    const missingSince = new Map() // a binding row that names no live child, and since when
    const beat = async () => {
        if (beating || !config.repo) return
        beating = true
        try {
            const now = Date.now()
            // A session that is gone keeps nothing here: its tail and its status time were kept for
            // the readings of a live session, and a day of lanes left one of each per session ended.
            const live = new Set(ctx.agents.list().map((agent) => String(agent.id)))
            for (const id of [...tails.keys()]) if (!live.has(id) && id !== claimed) tails.delete(id)
            for (const id of [...since.keys()]) if (!live.has(id) && id !== claimed) since.delete(id)
            for (const id of [...volume.keys()]) if (!live.has(id) && id !== claimed) volume.delete(id)
            const beatRefs = config.fetch !== false ? await refreshPushedRefs(config.repo) : { skipped: true }
            await reloadHot(config.repo, (change) => {
                const entry = { kind: 'hot-reload', at: now, ...change }
                record(entry)
                emit(entry)
            })
            await publishPlugin()
            const limits = limitsNow()
            reading = await within(config.measureSeconds, 'the measurement', hot.measure.module.measure({
                repo: config.repo,
                fetch: config.fetch !== false,
                stateDir: config.stateDir,
                buildHost: config.buildHost,
                buildProbe: config.buildProbe,
                refsRefreshed: beatRefs.skipped ? null : { at: beatRefs.at, error: beatRefs.stale ? beatRefs.error || 'fetch failed' : null },
            }))
            let cleanupAlert = null
            if (config.cleanup !== false) {
                try {
                    cleanupAlert = await bootCleanup.tick({
                        repo: config.repo,
                        host: config.buildHost,
                        script: config.cleanupScript,
                        policy: config.cleanupPolicy,
                        state: config.cleanupState,
                        log: config.cleanupLog,
                        localRoot: config.cleanupLocalRoot,
                    })
                } catch (error) {
                    ctx.logger && ctx.logger.warn(`camel-oversight: the cleanup tick failed: ${error.message}`)
                }
            }
            const agent = target()
            lanesNow = await lanesOf(agent ? String(agent.id) : null)
            // Only a claimed session's own children say which rows name nobody.
            if (agent && Array.isArray(lanesNow.stale)) {
                for (const row of expiredRows(lanesNow.stale, missingSince, now)) {
                    const entry = { kind: 'unbind', at: now, agent: row.agent, why: 'named no live child for a day' }
                    applyEntry(binding, entry)
                    record(entry)
                }
            }
            await lookAtLines()
            const facts = {
                m: reading,
                memory: memoryNow(),
                lanes: lanesNow,
                lines: linesSeen && { halted: linesSeen.halted, strays: linesSeen.strays, memo: linesSeen.memo, error: linesSeen.error },
                limits,
                now,
                unacked: unackedOlderThan(20),
                stuck: agent
                    ? [...delivered.values()]
                          .filter((entry) => entry.messageId && !superseded.has(entry.id) && stillQueued(agent, entry.messageId))
                          .map((entry) => ({ id: entry.id, minutes: Math.floor((now - entry.at) / 60_000) }))
                    : [],
                target: agent ? { status: agent.status, since: since.get(String(agent.id)) ?? null } : null,
                dmLastSeen: dmSeenAt(),
                lastTurn,
                // The sessions whose recent tool calls name one of these files, with the call: who
                // most likely wrote a path into the main checkout, so the reminder points at a lane
                // instead of leaving the coordinator to compare diffs against every worktree.
                mentioning: (paths) => {
                    const names = new Map((lanesNow && Array.isArray(lanesNow.lanes) ? lanesNow.lanes : []).map((one) => [String(one.id), one.name]))
                    const bases = paths.map((p) => String(p).split('/').pop()).filter((b) => b.length > 3)
                    const found = []
                    for (const [id, tail] of tails) {
                        if (agent && id === String(agent.id)) continue
                        for (let i = tail.length - 1; i >= 0; i--) {
                            const entry = tail[i]
                            if (!entry.line.startsWith('call ') || now - entry.time > 60 * 60_000) continue
                            if (bases.some((b) => entry.line.includes(b))) {
                                found.push({ who: names.get(id) || id, line: entry.line.slice(0, 160) })
                                break
                            }
                        }
                    }
                    return found
                },
            }
            if (cleanupAlert) {
                const entry = {
                    kind: 'tell',
                    at: now,
                    urgent: true,
                    text: cleanupAlert.text,
                    session: claimed,
                    rule: 'cleanup-low-disk',
                    tellKey: 'cleanup-low-disk:low',
                }
                tells.push(entry)
                if (tells.length > 200) tells.splice(0, tells.length - 200)
                record(entry)
                emit(entry)
            }
            const due = []
            for (const rule of hot.rules.module.RULES) {
                let found = null
                try {
                    found = rule.check(facts)
                } catch (error) {
                    found = null
                    ctx.logger && ctx.logger.warn(`camel-oversight: rule ${rule.id} failed: ${error.message}`)
                }
                // An alert that carries `tells` also writes the entry oversight_tell writes (kind tell,
                // urgent), so it reaches the tell stream. Once per key, whether or not a session is
                // claimed.
                if (found && Array.isArray(found.tells)) {
                    for (const item of found.tells) {
                        const tellKey = `${rule.id}:${item.key}`
                        if (told.has(tellKey)) continue
                        told.add(tellKey)
                        const entry = { kind: 'tell', at: now, urgent: true, text: hot.rules.module.stampReading(item.text, reading.at), session: claimed, rule: rule.id, tellKey }
                        tells.push(entry)
                        if (tells.length > 200) tells.splice(0, tells.length - 200)
                        record(entry)
                        emit(entry)
                    }
                }
                if (rule.id === 'coordinator-idle' && found && facts.target && facts.target.since !== null) {
                    // The idle rule's hold runs from when the session went idle, not from when the
                    // watch first noticed it.
                    if (now - facts.target.since < rule.hold * 60_000) found = null
                }
                if (!found) {
                    alerts.delete(rule.id)
                    continue
                }
                found = { ...found, text: hot.rules.module.stampReading(found.text, reading.at) }
                const state = alerts.get(rule.id) || { since: now, lastDelivered: null, lastKey: null }
                Object.assign(state, { key: found.key, text: found.text, level: rule.level, readAt: reading.at })
                alerts.set(rule.id, state)
                const held = rule.id === 'coordinator-idle' || now - state.since >= rule.hold * 60_000
                const cooled = state.lastDelivered === null || now - state.lastDelivered >= rule.cooldown * 60_000 || state.lastKey !== found.key
                if (held && cooled) due.push({ id: rule.id, level: rule.level, key: found.key, text: found.text, readAt: reading.at })
            }
            if (due.length > 0) deliver(due, now)
            await loadRules()
            await refreshRules(now)
            beatError = null
            emit({ kind: 'beat', at: now, alerts: [...alerts.keys()] })
        } catch (error) {
            // A beat that throws is one missed reading, not the host's end: an error left to escape
            // becomes an unhandled rejection, and the host process stops with every session in it.
            // The common one is a beat still awaiting git when the plugin's context is disposed (a
            // reload, a failed start of another bundle): the services it then asks for are gone.
            const why = String(error && error.message)
            ctx.logger && ctx.logger.warn(`camel-oversight: a beat failed: ${why}`)
            // While beats fail no rule is judged, so nothing else would say that the watch stands still.
            if (why !== beatError) {
                beatError = why
                const entry = { kind: 'tell', at: Date.now(), urgent: false, text: `[看护] 这一拍没测成，提醒与常驻线检查都停在上一次读数：${why}`, session: claimed }
                tells.push(entry)
                record(entry)
                emit(entry)
            }
        } finally {
            beating = false
        }
    }
    ctx.effect(() => ctx.timer.interval(() => void beat(), Math.max(60, config.watchSeconds) * 1000))
    ctx.effect(() => ctx.timer.timeout(() => void beat(), 20_000))

    // The host's heap, against the limit its process was started with (node's default is about 4 GB
    // whatever the machine has): the host stops with every session in it when the heap reaches the
    // limit, so the reading is what lets a restart be chosen instead of suffered. Beside it, what
    // this plugin itself holds, so that it can be ruled in or out at a glance, and the sessions with
    // the most events.
    const memoryNow = () => {
        const usage = process.memoryUsage()
        let buffered = 0
        for (const res of streams) buffered += res.writableLength || 0
        let tailEntries = 0
        for (const tail of tails.values()) tailEntries += tail.length
        return {
            heapUsed: usage.heapUsed,
            heapLimit: v8.getHeapStatistics().heap_size_limit,
            rss: usage.rss,
            plugin: { tailEntries, delivered: delivered.size, replayable: replayable.length, streams: streams.size, buffered },
            sessions: [...volume.entries()].sort((a, b) => b[1] - a[1]).slice(0, 5).map(([id, events]) => ({ id, events })),
            live: volume.size,
        }
    }
    const readingSummary = () => {
        if (!reading) return null
        const value = (v) => (v && v.unreadable ? { unreadable: v.unreadable } : v)
        return {
            at: reading.at,
            readStamp: `读于 ${hot.rules.module.readingClock(reading.at)} UTC`,
            stale: Date.now() - reading.at > hot.rules.module.staleAfterMs(config.watchSeconds),
            fetched: reading.fetched,
            refsStale: refsFetch.stale ? { error: refsFetch.error, at: refsFetch.at } : false,
            develop: value(reading.develop),
            fshDev: value(reading.fshDev),
            checkout: value(reading.checkout),
            worktrees: value(reading.worktrees),
            branches: reading.branches && !reading.branches.unreadable
                ? { unmerged: reading.branches.unmerged, maxBehind: reading.branches.maxBehind, oldest: reading.branches.oldest }
                : value(reading.branches),
            merged: reading.merged && !reading.merged.unreadable
                ? { local: reading.merged.mergedLocal.length, remote: reading.merged.mergedRemote.length }
                : value(reading.merged),
            panel: value(reading.panel),
            host: value(reading.host),
            // Where the time of the measurement went, in milliseconds.
            took: { all: reading.tookMs, ...reading.took },
        }
    }
    const alertsNow = () =>
        [...alerts.entries()].map(([id, state]) => ({
            id,
            level: state.level,
            text: hot.rules.module.ageReading(state.text, state.readAt, Date.now(), hot.rules.module.staleAfterMs(config.watchSeconds)),
            since: state.since,
            lastDelivered: state.lastDelivered,
        }))

    route('/oversee/state', 'GET', async (req, res) => {
        const agent = target()
        const id = agent ? String(agent.id) : null
        answer(res, 200, {
            at: Date.now(),
            target: agent ? { id, cwd: headerOf(agent).cwd ?? null, status: agent.status, since: since.get(id) ?? null } : null,
            lanes: id ? await lanesOf(id) : lanesNow,
            lines: linesState(),
            alerts: alertsNow(),
            reminders: reminders.slice(-10).map((entry) => (entry.readAt
                ? { ...entry, text: hot.rules.module.ageReading(entry.text, entry.readAt, Date.now(), hot.rules.module.staleAfterMs(config.watchSeconds)) }
                : entry)),
            reading: readingSummary(),
            memory: memoryNow(),
            sessions: sessionsNow(),
            recentTurns: id ? recentTurns(id, config.turnsInState) : [],
            unacknowledged: pending(),
            queuedDispatches: agent ? queuedDispatches(agent) : [],
            decisionMaker: { lastSeen: dmSeenAt() },
            promptReach,
            blocking: [...pendingCalls.values()].map((call) => ({ name: call.name, minutes: Math.round((Date.now() - call.at) / 60_000) })),
            watch: config.repo ? { repo: config.repo, everySeconds: config.watchSeconds } : { off: 'no repo in config' },
            hotLoaded: Object.fromEntries(Object.entries(hot).map(([name, slot]) => [name, { blob: slot.blob && slot.blob.slice(0, 12), error: slot.error }])),
            plugin: pluginState(),
        })
    })

    route('/oversee/tail', 'GET', (req, res, url) => {
        const agent = target()
        const id = url.searchParams.get('session') || (agent ? String(agent.id) : '')
        const n = Math.min(Math.max(Number(url.searchParams.get('n')) || 50, 1), config.tailLimit)
        answer(res, 200, { session: id, events: (tails.get(id) || []).slice(-n) })
    })

    route('/oversee/acks', 'GET', (req, res) => {
        answer(res, 200, { acks: [...acks.values()], tells: tells.slice(-50), unacknowledged: pending() })
    })

    route('/oversee/events', 'GET', (req, res, url) => {
        res.writeHead(200, {
            'content-type': 'text/event-stream; charset=utf-8',
            'cache-control': 'no-store',
            connection: 'keep-alive',
        })
        res.write(`: open, target ${claimed ?? 'none'}\n\n`)
        const after = Number(url.searchParams.get('since'))
        if (Number.isFinite(after) && after > 0) {
            const missed = replayable.filter((event) => event.at > after)
            if (missed.length > 5) {
                // A reader back from a long absence gets one summary, not a flood it would work through
                // one by one; the details are a read of /oversee/acks away.
                const kinds = {}
                for (const event of missed) kinds[event.kind] = (kinds[event.kind] || 0) + 1
                res.write(`data: ${JSON.stringify({ kind: 'missed', at: missed[missed.length - 1].at, count: missed.length, kinds, read: '/oversee/acks' })}\n\n`)
            } else {
                for (const event of missed) res.write(`data: ${JSON.stringify({ ...event, replayed: true })}\n\n`)
            }
        }
        streams.add(res)
        const fromDm = url.searchParams.get('client') === 'dm'
        if (fromDm) dmStreams.add(res)
        const beat = setInterval(() => res.write(': ping\n\n'), 25_000)
        req.on('close', () => {
            clearInterval(beat)
            streams.delete(res)
            if (dmStreams.delete(res)) dmLastSeen = Date.now()
        })
    })

    route('/oversee/say', 'POST', async (req, res) => {
        const raw = await readBody(req)
        const body = raw === '' ? {} : JSON.parse(raw)
        const id = typeof body.id === 'string' ? body.id.trim() : ''
        const text = typeof body.text === 'string' ? body.text.trim() : ''
        const mode = body.mode === 'steer' ? 'steer' : 'queue'
        if (!id || !text) return answer(res, 400, { error: 'body must be {"id": "...", "text": "...", "about"?: "<card or line>", "mode"?: "queue"|"steer"}' })
        const field = (name) => (typeof body[name] === 'string' ? body[name].trim() : '')
        const about = field('about')
        let byLines = Boolean(linesSeen && linesSeen.data)
        if (!byLines) {
            await lookAtLines()
            byLines = Boolean(linesSeen && linesSeen.data)
        }
        if (!byLines) return answer(res, 409, { error: 'the pushed line carries no lines and cards, so a dispatch cannot be filed: name a card or line (`about`)', about })
        if (delivered.has(id)) return answer(res, 200, { id, duplicate: true, deliveredAt: delivered.get(id).at })
        const agent = target(typeof body.session === 'string' ? body.session : '')
        if (!agent) return answer(res, 409, { error: 'no session has claimed the channel (oversight_claim), and the request names none', sessions: sessionsNow() })
        // A newer dispatch may replace older ones the coordinator has not read yet: they are taken out of
        // its queue before it reaches them, so it acts on the reorganized message, not on a backlog of
        // stale ones. One already read cannot be taken back; it stays and is reported as such. Nothing
        // is taken out until this dispatch has passed every check below: a refused one replaces nothing.
        const supersedes = Array.isArray(body.supersedes) ? body.supersedes.filter((x) => typeof x === 'string') : []
        const judged = gate('派工', `${id}（${about || '没写卡或线'}）`, hot.lines.module.judgeSay(linesSeen.data, linesSeen.halted, { about, reply: field('reply'), blocks: field('blocks'), force: field('force') }))
        if (judged.verdict === 'refused') return answer(res, 409, { refused: judged.why, about })
        // Back-pressure: past queueLimit unread dispatches the coordinator would work through a backlog
        // in order, behind which anything newer or more urgent waits. The sender is told to reorganize
        // them into one message (with `supersedes`), not to keep adding.
        const queued = queuedDispatches(agent).filter((old) => !supersedes.includes(old))
        if (mode !== 'steer' && queued.length >= config.queueLimit) {
            return answer(res, 429, {
                error: `the coordinator has ${queued.length} unread dispatches queued (limit ${config.queueLimit}); reorganize them into one message and send it with "supersedes"`,
                queued,
            })
        }
        const withdrawn = []
        const alreadyRead = []
        for (const old of supersedes) {
            const entry = delivered.get(old)
            if (!entry || superseded.has(old)) continue
            if (entry.messageId && stillQueued(agent, entry.messageId) && agent.inbox.remove(entry.messageId)) {
                superseded.set(old, id)
                record({ kind: 'superseded', id: old, by: id, at: Date.now() })
                withdrawn.push(old)
            } else {
                alreadyRead.push(old)
            }
        }
        const subject = [about, field('reply') && `答复 ${field('reply')}`, field('blocks') && `挡住 ${field('blocks')}`].filter(Boolean).join(' · ')
        const message = Object.freeze({
            id: randomUUID(),
            role: 'user',
            source: Object.freeze({ kind: 'user' }),
            content: Object.freeze([Object.freeze({ type: 'text', text: `[${config.sender} · ${id}${subject ? ` · ${subject}` : ''}] ${text}` })]),
        })
        if (mode === 'steer') agent.steer(message)
        else agent.followup(message)
        const from = req.headers['tailscale-user-login'] || null
        const entry = { kind: 'say', id, at: Date.now(), mode, text, session: String(agent.id), from, messageId: message.id, supersedes: withdrawn, about: about || null, reply: field('reply') || null }
        delivered.set(id, entry)
        trimLedger(delivered, 500)
        keepAcksOfDelivered()
        record(entry)
        answer(res, 202, { id, mode, about: about || null, session: String(agent.id), status: agent.status, withdrawn, alreadyRead, queued: queued.length + 1 })
    })

    // ---- reloading the plugin itself ---------------------------------------------------------------
    //
    // The plugin's files get to the live directory by themselves: a beat that finds the pushed plugin
    // directory changed runs `sync-oversight-live.mjs`, which refuses a tree whose `.js` fails
    // `node --check` or whose `index.js` or `client.js` fails to import, and leaves the live directory
    // untouched when it refuses. Running the new files is a restart made on purpose, in the plugin
    // manager or of DSH: reconciling the running plugin in place (`ctx.hmr.reconcileProfile`) took the
    // whole DSH process down. Until then the band says a newer version waits.
    const repoRoot = () => config.repo || 'D:\\Projects\\Camel'
    const syncRecord = () => {
        try {
            return JSON.parse(readFileSync(`${config.liveDir}.sync.json`, 'utf8'))
        } catch {
            return null
        }
    }
    // The version this process is running, read once: after a reload the new instance reads it again.
    const loadedRecord = syncRecord() || {}
    let refusedSync = null // the pushed tree the last sync refused, and why
    const pluginState = () => {
        const record = syncRecord()
        return {
            loaded: loadedRecord.sha || null,
            synced: record ? record.sha || null : null,
            // By the directory's content, not by the commit: a push that leaves the plugin alone is
            // no newer version.
            pending: Boolean(record && record.tree && record.tree !== loadedRecord.tree),
            refused: refusedSync,
            target: config.liveDir,
            loading: LOADED_FROM,
            fromLive: path.resolve(LOADED_FROM).toLowerCase() === path.resolve(config.liveDir).toLowerCase(),
            at: record ? record.at || null : null,
        }
    }

    // The sync script as the pushed line has it, written next to the hot-reloaded copies.
    const syncScriptPath = async (ref) => {
        if (config.syncScript) return config.syncScript
        const spec = 'internal/tools/sync-oversight-live.mjs'
        const blob = (await gitIn(repoRoot(), ['rev-parse', `${ref}:${spec}`])).trim()
        mkdirSync(HOT_DIR, { recursive: true })
        const copy = path.join(HOT_DIR, `sync-oversight-live-${blob.slice(0, 12)}.mjs`)
        if (!existsSync(copy)) writeFileSync(copy, await gitIn(repoRoot(), ['show', `${ref}:${spec}`]))
        return copy
    }

    const runSync = async () => {
        const ref = config.syncRef || (await hotRef(repoRoot()))
        let script
        try {
            script = await syncScriptPath(ref)
        } catch (error) {
            return { ok: false, stage: 'spawn', message: clip(`the sync script at ${ref}: ${error.message}`, 300) }
        }
        return new Promise((resolve) => {
            execFile(
                process.execPath,
                [
                    script,
                    '--repo', repoRoot(),
                    '--ref', ref,
                    '--target', config.liveDir,
                    '--json',
                ],
                { timeout: 180_000, windowsHide: true, maxBuffer: 8 * 1024 * 1024 },
                (error, stdout, stderr) => {
                    // The script's last line is its JSON outcome; anything before it is progress.
                    const line = String(stdout || '').trim().split(/\r?\n/).pop()
                    try {
                        resolve(JSON.parse(line))
                    } catch {
                        resolve({
                            ok: false,
                            stage: 'spawn',
                            message: clip((error && error.message) || stderr || 'the sync script printed no outcome', 300),
                        })
                    }
                },
            )
        })
    }

    // A tree is tried once: one the sync refused is not tried again until the directory changes. A
    // process that was not loaded from the live directory leaves that directory alone.
    const PLUGIN_DIR = 'internal/tools/camel-oversight'
    const publishPlugin = async () => {
        if (!pluginState().fromLive) return
        try {
            const ref = config.syncRef || (await hotRef(repoRoot()))
            const tree = (await gitIn(repoRoot(), ['rev-parse', `${ref}:${PLUGIN_DIR}`])).trim()
            if (tree === (syncRecord() || {}).tree || (refusedSync && tree === refusedSync.tree)) return
            const outcome = await runSync()
            refusedSync = outcome.ok
                ? null
                : {
                      // Only a tree that failed its checks is bad; a sync that could not run is tried again.
                      tree: outcome.liveUnchanged === true ? tree : null,
                      file: outcome.file || null,
                      line: outcome.line || null,
                      message: outcome.message,
                  }
            record({ kind: 'plugin-sync', at: Date.now(), ok: outcome.ok, sha: outcome.sha || null, refused: refusedSync })
        } catch (error) {
            refusedSync = { tree: null, file: null, line: null, message: clip(error && error.message ? error.message : error, 300) }
        }
    }

    // The other side's helpers register themselves here, so a card's helpers can be read.
    // They are not the coordinator's children and fill no development slot.
    route('/oversee/bind', 'POST', async (req, res) => {
        const raw = await readBody(req)
        const body = raw === '' ? {} : JSON.parse(raw)
        const agent = typeof body.agent === 'string' ? body.agent.trim() : ''
        if (!agent) return answer(res, 400, { error: 'body must be {"agent": "...", "card"?: "...", "lane"?: "...", "worktree"?: "..."}' })
        const bound = await bindRow({ agent, slot: EXTERNAL_SLOT, lane: body.lane, worktree: body.worktree, card: body.card })
        if (bound.error) return answer(res, 400, { error: bound.error })
        answer(res, 200, { bound: bound.entry, workdir: bound.workdir })
    })
    route('/oversee/unbind', 'POST', async (req, res) => {
        const raw = await readBody(req)
        const body = raw === '' ? {} : JSON.parse(raw)
        const agent = typeof body.agent === 'string' ? body.agent.trim() : ''
        const row = binding.get(agent)
        if (!agent || !row || row.slot !== EXTERNAL_SLOT) return answer(res, 404, { error: `no ${EXTERNAL_SLOT} row for '${agent}'` })
        const entry = { kind: 'unbind', at: Date.now(), agent }
        applyEntry(binding, entry)
        record(entry)
        answer(res, 200, { unbound: agent })
    })

    // A restarted coordinator claims the channel from a new session, and what was queued for the old
    // one is gone with it: the ledger still says delivered, so a resend is answered "duplicate", and
    // the new session sees ids owed an answer with no text behind them. On a claim by another session
    // the dispatches of the last hours that nobody answered and nothing replaced are delivered again,
    // in one message so the queue limit is not spent on a backlog, and each is filed under the new
    // session and message so the queue and the owed list read them where they now are.
    const REDELIVER_HOURS = 6
    const redeliverUnanswered = (agent) =>
        redeliver(agent, unansweredDispatches(delivered, acks, superseded, String(agent.id), Date.now(), REDELIVER_HOURS), '发给了上一个会话')
    const redeliver = (agent, owed, why) => {
        const session = String(agent.id)
        if (owed.length === 0) return 0
        const body = owed.map((entry) => `[${config.sender} · ${entry.id}${entry.about ? ` · ${entry.about}` : ''}] ${entry.text}`).join('\n\n')
        const message = Object.freeze({
            id: randomUUID(),
            role: 'user',
            source: Object.freeze({ kind: 'user' }),
            content: Object.freeze([
                Object.freeze({ type: 'text', text: `以下 ${owed.length} 条派工${why}、没有回执，原文重发（逐条回执）：\n\n${body}` }),
            ]),
        })
        agent.followup(message)
        const now = Date.now()
        for (const entry of owed) {
            const moved = { ...entry, session, messageId: message.id, redeliveredAt: now }
            delivered.set(entry.id, moved)
            record(moved)
        }
        return owed.length
    }

    // ---- the model's side ------------------------------------------------------------------------
    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_claim',
            description:
                'Make this session the one the oversight channel delivers to and reports on. Call it once at the start of a coordinating session; a later claim by another session takes over.',
            parameters: { type: 'object', properties: {}, additionalProperties: false },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute() {
                const agent = ctx.agents.currentInitiator()
                if (!agent) return { result: 'no initiating session; nothing claimed' }
                // Only a root session can be the coordinator. A lane is a subagent of it, and a lane
                // that claimed would take the channel, the reminders and the rules away from it.
                if (!isRoot(agent)) {
                    return { result: 'refused: this session is a subagent; only the coordinator\'s own (root) session claims the channel' }
                }
                const previous = claimed
                claimed = String(agent.id)
                pendingCalls.clear()
                void refreshRules(Date.now(), true)
                record({ kind: 'claim', session: claimed, at: Date.now() })
                // A claim by another session sends again what the old one was owed; there is no queue of
                // its own a restart could have emptied.
                if (previous !== claimed) restartChecked = true
                const carried = previous && previous !== claimed ? redeliverUnanswered(agent) : 0
                return {
                    result: `the oversight channel now targets session ${claimed}${carried ? `; ${carried} dispatches the previous session left unanswered were delivered again, in one message` : ''}`,
                }
            },
        }),
    )

    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_ack',
            description:
                `Acknowledge a message that arrived prefixed "[${config.sender} · <id>]". Say whether you took it, declined it (give the reason), or finished it.`,
            parameters: {
                type: 'object',
                properties: {
                    id: { type: 'string', description: 'The id in the message prefix.' },
                    status: { type: 'string', enum: ['taken', 'declined', 'done'] },
                    note: { type: 'string', description: 'One or two sentences: what you will do, why not, or what was done.' },
                },
                required: ['id', 'status'],
                additionalProperties: false,
            },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute({ id, status, note }) {
                const entry = { kind: 'ack', id, at: Date.now(), status, note: note || '', about: (delivered.get(id) || {}).about || null }
                acks.set(id, entry)
                record(entry)
                emit(entry)
                return { result: `${id}: ${status}` }
            },
        }),
    )

    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_bind',
            description:
                'Bind one of your children to a slot, a lane and the card it works on. This table is the one place a lane is bound: call it when you start a lane, and again to change it (the same agent replaces its row). A child with no row counts as buffer. Slots: merge (merge seats), dev (the standing development slots; the reminders judge "full" against these), misc (the standing chores lane), buffer (not kept full). A dev or misc row must name its card (or a branch named after it).',
            parameters: {
                type: 'object',
                properties: {
                    agent: { type: 'string', description: "The child's session id. Leave it out when a lane binds itself: the session that calls the tool is bound (the way a teammate registers its own slot, since only the calling session's id is certain)." },
                    slot: { type: 'string', enum: SLOTS },
                    lane: { type: 'string', description: 'The lane branch, e.g. lane/arrangeable. Required for dev and misc; optional for merge and buffer.' },
                    worktree: { type: 'string', description: "The lane's worktree path. Optional. When given, the bound session's working directory becomes this path." },
                    card: { type: 'string', description: 'The id of the card the lane works on, such as C-1216-542: the `id` of a [[card]] row, not the file it is in. Required for dev and misc, unless the branch is named after it.' },
                    blocks: { type: 'string', description: 'What a defect card holds up (a publication, a merge). It may then pass the seats of the defect line.' },
                    force: { type: 'string', description: 'Why a refused binding goes through all the same. It is recorded and told to the decision-maker at once.' },
                },
                required: ['slot'],
                additionalProperties: false,
            },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute({ agent, slot, lane, worktree, card, blocks, force }) {
                if (!SLOTS.includes(slot)) return { result: `slot must be one of ${SLOTS.join(', ')}` }
                if (!agent || !String(agent).trim()) {
                    // The caller binds itself: the plugin sees its children by session id, which a name
                    // given by the parent does not always match, while the calling session is known here.
                    const caller = typeof ctx.agents.currentInitiator === 'function' ? ctx.agents.currentInitiator() : null
                    if (!caller) return { result: 'no agent given and the calling session is not known: pass agent (the session id)' }
                    agent = String(caller.id)
                }
                if ((slot === 'dev' || slot === 'misc') && !lane) return { result: `a ${slot} slot needs the lane (its branch)` }
                const bound = await bindRow({ agent, slot, lane, worktree, card, blocks, force })
                if (bound.error) return { result: bound.error }
                const entry = bound.entry
                const seen = await lanesOf(claimed)
                const live = Array.isArray(seen.lanes) && seen.lanes.some((m) => m.id === entry.agent || m.name === entry.agent)
                const moved = bound.workdir ? (bound.workdir.ok ? `; working directory set to ${bound.workdir.cwd}` : `; the working directory was not changed: ${bound.workdir.error}`) : ''
                return { result: `bound ${entry.agent} to ${slot}${entry.lane ? ` (${entry.lane})` : ''}${entry.card ? ` on card ${entry.card}` : ''}${live ? '' : '; no live child has that id or name, so the row shows as stale until one does'}${moved}` }
            },
        }),
    )

    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_unbind',
            description: "Remove a child's row from the binding table (after a merge, when its lane is done). A child still alive then counts as buffer.",
            parameters: {
                type: 'object',
                properties: {
                    agent: { type: 'string', description: "The child's id or name, as it was bound." },
                    force: { type: 'string', description: 'Why a refused release goes through all the same. It is recorded and told to the decision-maker at once.' },
                },
                required: ['agent'],
                additionalProperties: false,
            },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute({ agent, force }) {
                const key = String(agent || '').trim()
                if (!binding.has(key)) return { result: `no row for ${key}` }
                await lookAtLines()
                // A child that is gone holds no seat, so its row is only tidied away.
                if (linesSeen && linesSeen.data && linesSeen.members.some((one) => one.id === idOf(key))) {
                    const judged = gate('解绑', key, hot.lines.module.judgeBind(linesSeen.data, linesSeen.hands, { agent: idOf(key), slot: null, card: null, force: force || '' }))
                    if (judged.verdict === 'refused') return { result: judged.why }
                }
                const entry = { kind: 'unbind', at: Date.now(), agent: key }
                applyEntry(binding, entry)
                record(entry)
                return { result: `unbound ${key}` }
            },
        }),
    )

    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_tell',
            description:
                'Send the decision-maker a message of your own, pushed to it at once: a blocker, a reading it must see now, a result that changes what it would dispatch next. Not for acknowledging its messages (use oversight_ack) and not for questions of principle (write it as a page and tell it where the page is).',
            parameters: {
                type: 'object',
                properties: {
                    text: { type: 'string', description: 'What to tell it, self-contained.' },
                    urgent: { type: 'boolean', description: 'True only when it should act before its next scheduled check.' },
                },
                required: ['text'],
                additionalProperties: false,
            },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute({ text, urgent }) {
                const entry = { kind: 'tell', at: Date.now(), urgent: urgent === true, text: String(text), session: claimed }
                tells.push(entry)
                if (tells.length > 200) tells.splice(0, tells.length - 200)
                record(entry)
                emit(entry)
                return { result: streams.size > 0 ? 'pushed to the decision-maker' : 'logged; the decision-maker reads it at its next check' }
            },
        }),
    )

    ctx.effect(() =>
        ctx.systemPrompt.context({
            name: 'camel-oversight',
            order: 950,
            text: () => {
                // Only the claimed session gets the rules and the channel's state; another session in
                // this process has nothing to do with them. With no claim, a session working in the
                // repository is reminded that the coordinator claims first.
                const aimed = target()
                const initiator = ctx.agents.currentInitiator()
                if (!initiator) promptReach.none += 1
                else if (aimed && initiator === aimed) promptReach.target += 1
                else promptReach.other += 1
                if (!aimed) {
                    const cwd = String((headerOf(initiator) || {}).cwd || '').toLowerCase().replace(/\//g, '\\')
                    const repo = String(config.repo || '').toLowerCase().replace(/\//g, '\\')
                    // A root session working in the repository itself; a lane's worktree beside it
                    // (`Camel-wt\…`) shares the prefix but is not "in" the repository, and a subagent
                    // is never the coordinator.
                    return initiator && repo && isRoot(initiator) && (cwd === repo || cwd.startsWith(repo.replace(/\\+$/, '') + '\\'))
                        ? '没有会话认领 camel-oversight 通道。若你是 Camel 的协调者，第一件事调 oversight_claim，然后按 internal/collab/SKILL.md 与 coordinator.md 工作。'
                        : ''
                }
                if (initiator !== aimed) return ''
                // Only stable text goes here: the rules (they change when rules.md does) and how the
                // channel works. This is assembled into every request ahead of the conversation, so text
                // that changed with each measurement -- unanswered ids, open alerts -- broke the prompt
                // cache for the whole conversation behind it. Those reach the session as messages (a
                // newer one of the same kind replaces an unread older one) and on the band.
                const head =
                    `Messages prefixed "[${config.sender} · <id>]" come from the decision-maker through the oversight channel. ` +
                    'Each is a dispatch: acknowledge it with oversight_ack in the same turn (taken; declined with a reason; or done with the commit). The acknowledgement is the record of the dispatch: it is kept by the channel, so a dispatch takes no row and no commit of its own. The work is the lines and cards under internal/work/lines; a card is read from git and the binding table, so keep the card and its history current. ' +
                    'Messages prefixed "[oversight · …]" are the plugin\'s own reminders from its measurements; act on them, no acknowledgement needed. oversight_readings gives the measurements on demand.'
                return (rulesText ? [rulesText, head] : [head]).join(' ')
            },
        }),
    )

    ctx.effect(() =>
        ctx.tools.register({
            name: 'oversight_readings',
            description:
                'The latest measurements of the repository, lines and cards, lanes and build host, and the open alerts, in one call. Use it instead of running git and shell commands to count lanes, branches or cards.',
            parameters: { type: 'object', properties: {}, additionalProperties: false },
            output: {
                schema: { type: 'object', properties: { result: { type: 'string' } }, required: ['result'], additionalProperties: false },
                render: (_args, value) => [{ type: 'text', text: value.result }],
            },
            async execute() {
                return { result: JSON.stringify({ reading: readingSummary(), lanes: lanesNow, lines: linesState(), alerts: alertsNow(), unacknowledged: pending() }, null, 2) }
            },
        }),
    )
}
