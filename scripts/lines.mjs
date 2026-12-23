// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The command line of lines and cards (`internal/work/lines/<line>/`).
 *
 *   node scripts/lines.mjs                       the report: one row a line
 *   node scripts/lines.mjs cards [<line>]        every open card with its computed state
 *   node scripts/lines.mjs check                 exits 1 when a file breaks a rule of writing
 *   node scripts/lines.mjs add <line> <card> --do "<text>" --done "<text>" [--after <card>,<card>]
 *   node scripts/lines.mjs close <card> --commit <commit> --result "<text>"
 *   node scripts/lines.mjs close <card> --drop "<why>"
 *
 * Options: `--root <dir>` another checkout; `--remote <name>` the remote-tracking refs to read (default
 * `gh` when it is there, else `origin`; nothing is fetched here); `--state <file>` the channel's state
 * (`coord.sh state`), without which nobody is counted as working on a card; `--now <ISO time>`.
 *
 * What the files mean and what is refused is decided by internal/tools/camel-oversight/lines.js.
 */
import fs from 'node:fs'
import path from 'node:path'
import { parseArgs } from 'node:util'
import { fileURLToPath } from 'node:url'
import { spawnSync } from './lib/child-process.mjs'
import {
    HOUR, cardOfBranch, cardState, closings, findCard, handbacks, problems, readLine, report, stopped, writeCards,
} from '../internal/tools/camel-oversight/lines.js'

const fail = (message) => {
    console.error(`lines: ${message}`)
    process.exit(2)
}

let parsed
try {
    const text = { type: 'string' }
    parsed = parseArgs({
        allowPositionals: true,
        options: { root: text, remote: text, state: text, now: text, do: text, done: text, after: text, commit: text, result: text, drop: text },
    })
} catch (error) {
    fail(error.message)
}
const { values: opt, positionals } = parsed
const root = path.resolve(opt.root ?? path.join(path.dirname(fileURLToPath(import.meta.url)), '..'))
const dir = path.join(root, 'internal/work/lines')
const now = opt.now ? Date.parse(opt.now) : Date.now()
if (Number.isNaN(now)) fail(`cannot read --now '${opt.now}'`)

const run = (args) => spawnSync('git', ['-C', root, ...args], { encoding: 'utf8', maxBuffer: 1 << 26 })
const git = (args) => {
    const out = run(args)
    if (out.status !== 0) fail(`git ${args[0]}: ${(out.stderr ?? '').trim() || out.status}`)
    return out.stdout.trim()
}
const read = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '')

function load() {
    if (!fs.existsSync(dir)) fail('internal/work/lines is not there')
    const lines = []
    const closed = new Map()
    const handed = new Map()
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        if (!entry.isDirectory()) continue
        const at = path.join(dir, entry.name)
        try {
            lines.push(readLine(entry.name, fs.readFileSync(path.join(at, 'line.toml'), 'utf8'), read(path.join(at, 'cards.toml'))))
        } catch (error) {
            console.error(`lines: ${error.message}`)
            process.exit(1)
        }
        const log = read(path.join(at, 'log.md'))
        for (const one of closings(log)) closed.set(one.id, { ...one, line: entry.name })
        for (const [branch, sha] of handbacks(log)) handed.set(branch, sha)
    }
    return { lines, closed, handed }
}

// The refs, once: which remote holds them, every lane branch not on integration yet, and the branches
// integration's first-parent merges name.
function readGit(handed) {
    const remote = opt.remote ?? (run(['rev-parse', '-q', '--verify', 'refs/remotes/gh/integration']).status === 0 ? 'gh' : 'origin')
    const integration = `refs/remotes/${remote}/integration`
    const rows = git(['for-each-ref', `--no-merged=${integration}`, '--format=%(refname:lstrip=3) %(objectname) %(committerdate:unix)', `refs/remotes/${remote}/lane`, `refs/remotes/${remote}/dm`])
    const open = rows.split('\n').filter(Boolean).map((row) => {
        const [name, sha, at] = row.split(' ')
        return { name, sha, at: Number(at) * 1000, handedBack: Boolean(handed.get(name)) && sha.startsWith(handed.get(name)) }
    })
    const landed = new Set()
    for (const subject of git(['log', '--first-parent', '--merges', '--since=30 days ago', '--format=%s', integration]).split('\n')) {
        const m = /^Merge ((?:lane|dm)\/\S+)/.exec(subject)
        if (m) landed.add(m[1])
    }
    return { integration, open, landed }
}

// The children of the coordinator with the card each is bound to: a row names its card, or its branch
// does.
function readHands(ids) {
    if (!opt.state) return null
    let state
    try {
        state = JSON.parse(fs.readFileSync(opt.state, 'utf8'))
    } catch (error) {
        fail(`cannot read --state ${opt.state}: ${error.message}`)
    }
    if (!Array.isArray(state.lanes?.lanes)) fail(`--state ${opt.state} lists no lanes`)
    return state.lanes.lanes.map((row) => ({ agent: row.name ?? row.id, card: row.card ?? cardOfBranch(ids, row.lane ?? '') }))
}

function states({ lines, closed, handed }) {
    const ids = lines.flatMap((line) => line.cards.map((card) => card.id))
    const refs = readGit(handed)
    const hands = readHands(ids)
    const isOpen = (id) => ids.includes(id)
    const of = (branches, id) => branches.filter((b) => cardOfBranch(ids, b.name ?? b) === id)
    const view = new Map()
    for (const line of lines) {
        const cards = line.cards.map((card) => {
            const open = of(refs.open, card.id)
            const facts = { hands: hands?.filter((row) => row.card === card.id).length ?? 0, open, landed: of([...refs.landed], card.id).length > 0 }
            return { card, state: cardState(card, facts, isOpen), hands: facts.hands, movedAt: Math.max(0, ...open.map((b) => b.at)) }
        })
        const results = [...closed.values()].filter((one) => one.line === line.id && !one.dropped).sort((a, b) => b.at - a.at)
        const seen = {
            hands: cards.reduce((sum, one) => sum + one.hands, 0),
            shortSince: null,
            movedAt: Math.max(0, ...cards.map((one) => one.movedAt)) || null,
            busy: false,
        }
        view.set(line.id, { cards, states: cards.map((one) => one.state), stopped: hands ? stopped(line, seen, now) : null, result: results[0] ?? null, forced: 0 })
    }
    return view
}

function refuseBroken(lines, closed) {
    const found = problems(lines, new Set(closed.keys()))
    for (const one of found) console.error(`lines: ${one}`)
    if (found.length) process.exit(1)
}

const stamp = () => `${new Date(now + 8 * HOUR).toISOString().slice(0, 16)}+08:00`
const save = (line) => fs.writeFileSync(path.join(dir, line.id, 'cards.toml'), writeCards(line.cards))

const [command = 'report', ...rest] = positionals
const all = load()
if (command === 'report') {
    if (!opt.state) console.log('没有给 --state：谁在做没有读，「在做」与「停着」不可信')
    const view = states(all)
    for (const row of report(all.lines, (line) => view.get(line.id), now)) console.log(row)
} else if (command === 'cards') {
    if (rest[0] && !all.lines.some((line) => line.id === rest[0])) fail(`no line '${rest[0]}'`)
    const view = states(all)
    for (const line of all.lines) {
        if (rest[0] && rest[0] !== line.id) continue
        for (const { card, state } of view.get(line.id).cards) console.log(`${line.id}  ${card.id}  ${state}  ${card.do}${card.hold ? `（${card.hold}）` : ''}`)
    }
} else if (command === 'check') {
    refuseBroken(all.lines, all.closed)
    console.log(`lines: ${all.lines.length} line(s), ${all.lines.reduce((n, line) => n + line.cards.length, 0)} open card(s), ${all.closed.size} closed`)
} else if (command === 'add') {
    const line = all.lines.find((one) => one.id === rest[0])
    if (!line) fail(`no line '${rest[0] ?? ''}'`)
    line.cards.push({ id: rest[1] ?? '', do: opt.do ?? '', done: opt.done ?? '', after: opt.after ? opt.after.split(',') : [], hold: '', page: '' })
    refuseBroken(all.lines, all.closed)
    save(line)
    console.log(`added ${rest[1]} to ${line.id}`)
} else if (command === 'close') {
    const at = findCard(all.lines, rest[0])
    if (!at) fail(`no open card '${rest[0] ?? ''}'`)
    const row = (text) => text.trim().replace(/\s*\n\s*/g, ' ')
    let entry
    if (opt.drop?.trim()) entry = `不做 ${rest[0]}：${row(opt.drop)}`
    else {
        if (!opt.commit || !opt.result?.trim()) fail('close needs --commit and --result, or --drop')
        const { integration } = readGit(all.handed)
        const sha = run(['rev-parse', '-q', '--verify', `${opt.commit}^{commit}`]).stdout.trim()
        if (!sha) fail(`no commit '${opt.commit}' here`)
        if (run(['merge-base', '--is-ancestor', sha, integration]).status !== 0) fail(`${opt.commit} is not on ${integration}`)
        entry = `关卡 ${rest[0]}（${sha.slice(0, 10)}）：${row(opt.result)}`
    }
    at.line.cards = at.line.cards.filter((card) => card !== at.card)
    fs.appendFileSync(path.join(dir, at.line.id, 'log.md'), `\n## ${stamp()} ${entry}\n`)
    save(at.line)
    console.log(`closed ${rest[0]} on ${at.line.id}`)
} else fail(`unknown command '${command}'`)
