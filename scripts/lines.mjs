// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The command line of lines and cards (`internal/work/lines/<line>/`).
 *
 *   node scripts/lines.mjs                       the report: one row a line
 *   node scripts/lines.mjs cards [<line>]        every open card with its computed state
 *   node scripts/lines.mjs check                 exits 1 when a file breaks a rule of writing
 *   node scripts/lines.mjs read <commit>         exits 1 when a line of that commit cannot be read
 *   node scripts/lines.mjs add <line> <card> --do "<text>" --done "<text>" [--after <card>,<card>]
 *   node scripts/lines.mjs move <card> <line> [--do "<text>"] [--done "<text>"]
 *   node scripts/lines.mjs close <card> --commit <commit> --result "<text>"
 *   node scripts/lines.mjs close <card> --drop "<why>"
 *   node scripts/lines.mjs merge <base> <ours> <theirs>
 *
 * `merge` is git's merge driver for a cards.toml (.gitattributes, `merge=cards`): it merges card by card
 * and writes <ours>, so two branches that each open or close a card do not conflict. One card changed two
 * ways is a conflict: the file is left as git's own text merge writes it, and the exit code is 1.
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
    HOUR, addLine, findCard, handsOf, haltedLines, mergeCards, problems, readLine, readRefs, readTrees, report, viewOf, writeCards,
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

/** Whether every line of a commit can be read: the question a push is asked, about what it sends and not about this tree. */
function readCommit(commit) {
    const show = (file) => {
        const out = run(['show', `${commit}:${file}`])
        return out.status === 0 ? out.stdout : ''
    }
    let broken = 0
    const files = git(['ls-tree', '-r', '--name-only', commit, '--', 'internal/work/lines']).split('\n').filter((file) => file.endsWith('/line.toml'))
    for (const file of files) {
        const at = path.posix.dirname(file)
        try {
            readLine(path.posix.basename(at), show(file), show(`${at}/cards.toml`))
        } catch (error) {
            console.error(`lines: ${error.message}`)
            broken += 1
        }
    }
    process.exit(broken ? 1 : 0)
}
if (positionals[0] === 'read') readCommit(positionals[1] ?? fail('read needs a commit'))

function load() {
    if (!fs.existsSync(dir)) fail('internal/work/lines is not there')
    const data = { mode: 'watch', lines: [], closed: new Map(), handed: new Map() }
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        if (!entry.isDirectory()) continue
        const at = path.join(dir, entry.name)
        try {
            addLine(data, readLine(entry.name, fs.readFileSync(path.join(at, 'line.toml'), 'utf8'), read(path.join(at, 'cards.toml'))), read(path.join(at, 'history.md')))
        } catch (error) {
            console.error(`lines: ${error.message}`)
            process.exit(1)
        }
    }
    return data
}

const remote = opt.remote ?? (run(['rev-parse', '-q', '--verify', 'refs/remotes/gh/integration']).status === 0 ? 'gh' : 'origin')

// The channel's state: its live children, the branch each has checked out where the plugin reported it,
// and what the plugin itself said about the lines.
function readState() {
    if (!opt.state) return null
    let state
    try {
        state = JSON.parse(fs.readFileSync(opt.state, 'utf8'))
    } catch (error) {
        fail(`cannot read --state ${opt.state}: ${error.message}`)
    }
    if (!Array.isArray(state.lanes?.lanes)) fail(`--state ${opt.state} lists no lanes`)
    return state
}

async function views(data) {
    const refs = await readRefs(git, remote, data.handed)
    const state = readState()
    const trees = state ? new Map([...(await readTrees(git)), ...Object.entries(state.lines?.trees ?? {})]) : new Map()
    const hands = state ? handsOf(data.lines, state.lanes.lanes, trees) : []
    const busy = (state?.reading?.panel?.running ?? []).map((one) => one.branch)
    const halted = state ? new Map(state.lines?.halted ?? haltedLines(data.lines, hands, refs, busy, {}, now).halted) : new Map()
    return new Map(data.lines.map((line) => [line.id, viewOf(data, line, refs, hands, halted, state?.lines?.gates ?? [])]))
}

function refuseBroken(lines, closed) {
    const found = problems(lines, new Set(closed.keys()))
    for (const one of found) console.error(`lines: ${one}`)
    if (found.length) process.exit(1)
}

const stamp = () => `${new Date(now + 8 * HOUR).toISOString().slice(0, 16)}+08:00`
const save = (line) => fs.writeFileSync(path.join(dir, line.id, 'cards.toml'), writeCards(line.cards))

const [command = 'report', ...rest] = positionals
if (command === 'merge') {
    const [base, ours, theirs] = rest
    if (!theirs) fail('merge needs <base> <ours> <theirs>')
    let merged = null
    try {
        merged = mergeCards(...rest.map((file) => readLine('merge', '', fs.readFileSync(file, 'utf8')).cards))
    } catch (error) {
        console.error(`lines: ${error.message}`)
    }
    if (merged) fs.writeFileSync(ours, writeCards(merged))
    else spawnSync('git', ['merge-file', ours, base, theirs])
    process.exit(merged ? 0 : 1)
}
const all = load()
if (command === 'report') {
    if (!opt.state) console.log('没有给 --state：谁在做没有读，「在做」与「停着」不可信')
    const view = await views(all)
    for (const row of report(all.lines, (line) => view.get(line.id), now)) console.log(row)
} else if (command === 'cards') {
    if (rest[0] && !all.lines.some((line) => line.id === rest[0])) fail(`no line '${rest[0]}'`)
    const view = await views(all)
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
} else if (command === 'move') {
    const at = findCard(all.lines, rest[0])
    if (!at) fail(`no open card '${rest[0] ?? ''}'`)
    const to = all.lines.find((one) => one.id === rest[1])
    if (!to) fail(`no line '${rest[1] ?? ''}'`)
    at.line.cards = at.line.cards.filter((card) => card !== at.card)
    to.cards.push({ ...at.card, do: opt.do ?? at.card.do, done: opt.done ?? at.card.done })
    refuseBroken(all.lines, all.closed)
    save(to)
    save(at.line)
    console.log(`moved ${rest[0]} from ${at.line.id} to ${to.id}`)
} else if (command === 'close') {
    const at = findCard(all.lines, rest[0])
    if (!at) fail(`no open card '${rest[0] ?? ''}'`)
    // One line whatever was typed: a carriage return a shell made of `\r` would cut the heading in two,
    // and the card would no longer read as closed.
    const row = (text) => text.replace(/[\s\p{Cc}]+/gu, ' ').trim()
    let entry
    if (opt.drop?.trim()) entry = `不做 ${rest[0]}：${row(opt.drop)}`
    else {
        if (!opt.commit || !opt.result?.trim()) fail('close needs --commit and --result, or --drop')
        const integration = `refs/remotes/${remote}/integration`
        const sha = run(['rev-parse', '-q', '--verify', `${opt.commit}^{commit}`]).stdout.trim()
        if (!sha) fail(`no commit '${opt.commit}' here`)
        if (run(['merge-base', '--is-ancestor', sha, integration]).status !== 0) fail(`${opt.commit} is not on ${integration}`)
        entry = `关卡 ${rest[0]}（${sha.slice(0, 10)}）：${row(opt.result)}`
    }
    at.line.cards = at.line.cards.filter((card) => card !== at.card)
    fs.appendFileSync(path.join(dir, at.line.id, 'history.md'), `\n## ${stamp()} ${entry}\n`)
    save(at.line)
    console.log(`closed ${rest[0]} on ${at.line.id}`)
} else fail(`unknown command '${command}'`)
