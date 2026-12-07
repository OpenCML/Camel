// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading tool for work items (`internal/work/<id>/`: `item.toml` and the history file).
 *
 *   node scripts/work.mjs                      one line per open item, stalled ones marked `!`
 *   node scripts/work.mjs show <id>            item.toml, the computed branch states, the history
 *   node scripts/work.mjs new <id> "<title>" --owner <party> [--stage <stage>]
 *   node scripts/work.mjs --check              asks only whether every item.toml reads, and exits 1 if one
 *                                              does not (the gate's question; it prints no table)
 *
 * Options: `--json` prints the same content as structured data; `--no-fetch` skips refreshing
 * `gh/integration` and `gh/develop`; `--root <dir>` reads another checkout; `--ref <ref>` reads the
 * items from a git ref instead of the working tree; `--state <file>` is the channel's state (the
 * output of `coord.sh state`), from which the people on each item are read; `--log <file>` is the
 * channel's own log (default `~/.camel-oversight/log.jsonl` when it exists, `none` to read no
 * channel), from which the people bound to each item are read and from which a dispatch its item's
 * history does not record is named; `--now <ISO time>` replaces the clock (the self-check pins it).
 *
 * This file is only the command line. Reading items, the branch states and the stage limits are
 * computed by `internal/tools/camel-oversight/items.js`, which the oversight plugin uses as well.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ITEMS = path.resolve(HERE, '../internal/tools/camel-oversight/items.js')
const { STAGES, HOUR, readAll, readItem, fsSource, gitSource, attachHands, bindingRows, handsFrom, unrecordedDispatches, span } = await import(
    pathToFileURL(ITEMS).href
)

const OWNERS = { coordinator: 'C', 'decision-maker': 'D' }
const WHO = { coordinator: '协调者', 'decision-maker': '决策者' }
const FETCH_REMOTE = 'git@github.com:OpenCML/Camel.git'
const LINES = { integration: 'gh/integration', develop: 'gh/develop' }
// Where the channel keeps its log on the machine that runs the plugin. Read when it is there: it is
// the one record of which lane is bound to which item, and of which dispatch was sent for which.
const CHANNEL_LOG = path.join(os.homedir(), '.camel-oversight', 'log.jsonl')

function parseArgs(argv) {
    const options = { json: false, fetch: true, root: path.resolve(HERE, '..'), now: null, owner: null, stage: null, ref: null, state: null, log: null, check: false }
    const positional = []
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--json') options.json = true
        else if (arg === '--check') options.check = true
        else if (arg === '--no-fetch') options.fetch = false
        else if (arg === '--root') options.root = path.resolve(argv[++i] ?? '')
        else if (arg === '--now') options.now = argv[++i]
        else if (arg === '--owner') options.owner = argv[++i]
        else if (arg === '--stage') options.stage = argv[++i]
        else if (arg === '--ref') options.ref = argv[++i]
        else if (arg === '--state') options.state = argv[++i]
        else if (arg === '--log') options.log = argv[++i]
        else if (arg.startsWith('--')) fail(`unknown option ${arg}`)
        else positional.push(arg)
    }
    return { options, positional }
}

function fail(message) {
    console.error(`work: ${message}`)
    process.exit(2)
}

// The runner items.js expects, over a synchronous spawn: the trimmed output, or a throw on non-zero.
function gitRunner(root) {
    return (args) => {
        const run = spawnSync('git', ['-C', root, ...args], { encoding: 'utf8', maxBuffer: 1 << 26 })
        if (run.status !== 0) throw new Error((run.stderr ?? '').trim() || `git ${args[0]} exited ${run.status}`)
        return (run.stdout ?? '').trim()
    }
}

function clock(options) {
    if (!options.now) return Date.now()
    const parsed = Date.parse(options.now)
    if (Number.isNaN(parsed)) fail(`cannot read --now '${options.now}'`)
    return parsed
}

// Shanghai wall time in the format the item files use: 2026-11-30T14:07+08:00.
function shanghaiStamp(ms) {
    return `${new Date(ms + 8 * HOUR).toISOString().slice(0, 16)}+08:00`
}

function refreshRemote(git) {
    try {
        git(['fetch', '-q', FETCH_REMOTE, `integration:refs/remotes/${LINES.integration}`, `develop:refs/remotes/${LINES.develop}`])
    } catch (error) {
        console.error(`work: fetch failed, using the refs already here (${String(error.message).split('\n')[0]})`)
    }
}

// The people on each item, from the channel's state: its children carry the item they are bound to.
function holdersFrom(file) {
    let state
    try {
        state = JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch (error) {
        fail(`cannot read --state ${file}: ${error.message}`)
    }
    const rows = [...(state.lanes?.lanes ?? []), ...(state.lanes?.external ?? [])]
    return rows.filter((row) => row.item).map((row) => ({ item: row.item, who: row.name ?? row.agent ?? row.id }))
}

// The channel's log as rows: `bind`/`unbind` say who holds which item, `say` entries are the
// dispatches. `--log none` reads no channel, and a log that is not there is said, not guessed at.
function channelRows(options) {
    const file = options.log === 'none' ? null : options.log ?? (fs.existsSync(CHANNEL_LOG) ? CHANNEL_LOG : null)
    if (!file) return { file: null, entries: [] }
    let text
    try {
        text = fs.readFileSync(file, 'utf8')
    } catch (error) {
        fail(`cannot read --log ${file}: ${error.message}`)
    }
    const entries = []
    for (const line of text.split(/\r?\n/)) {
        if (!line.trim()) continue
        try {
            entries.push(JSON.parse(line))
        } catch {
            // a torn last line from a crash is skipped; the rest of the log still holds
        }
    }
    return { file, entries }
}

// Who is on each item, and which dispatches were sent for it: the binding rows replayed the way the
// plugin replays them, so this reading and the live table cannot disagree.
function channelReading(channel, ids) {
    return { hands: handsFrom(bindingRows(channel.entries), ids), dispatches: (channel.entries || []).filter((entry) => entry && entry.kind === 'say' && entry.id && entry.item) }
}

async function load(options) {
    const sync = gitRunner(options.root)
    if (options.fetch) refreshRemote(sync)
    const git = async (args) => sync(args)
    const source = options.ref ? gitSource(git, options.ref) : fsSource(options.root)
    return { git, source, now: clock(options), channel: channelRows(options) }
}

// `--check` is the one question a gate asks of this directory: can every item file be read? It prints no
// table -- a file that reads is not news -- and names each file that does not as `file:line:column`, the
// shape the reader's error carries, so a refusal says where to look. The exit is 1 when any file cannot be
// read and 0 otherwise. The channel's log is not read here, because a torn log is not a broken item file.
async function runCheck(options) {
    const sync = gitRunner(options.root)
    if (options.fetch) refreshRemote(sync)
    const git = async (args) => sync(args)
    const source = options.ref ? gitSource(git, options.ref) : fsSource(options.root)
    // Only the files are parsed: whether an item's branches exist, lag or landed is the table's question,
    // not this one, and asking it of every branch of every item made this gate a wait of minutes.
    const ids = await source.ids()
    const broken = []
    for (const id of ids) {
        try {
            await readItem(source, id)
        } catch (error) {
            broken.push({
                file: `internal/work/${id}/item.toml`,
                line: error && error.line ? error.line : null,
                column: error && error.column ? error.column : null,
                problem: String((error && error.message) || error),
            })
        }
    }
    for (const one of broken) {
        const at = one.line ? `${one.file}:${one.line}:${one.column}` : one.file
        console.log(`${at}: ${one.problem}`)
    }
    if (broken.length > 0) {
        process.exitCode = 1
        return
    }
    console.log(`work: ${ids.length} item(s) read`)
}

// The `{ item, id }` dispatches whose item's history does not name them, one line each.
function unrecordedLines(item, dispatches) {
    const missing = unrecordedDispatches(item.history, dispatches.filter((entry) => entry.item === item.id))
    return missing.map((one) => `${one.id}（事项 ${one.item}）`)
}

async function runList(options) {
    const { git, source, now, channel } = await load(options)
    let { rows, ids, broken } = await readAll(git, source, LINES, now)
    const reading = channelReading(channel, ids)
    if (options.state) {
        rows = attachHands(rows, holdersFrom(options.state))
    } else if (channel.file) {
        rows = attachHands(rows, reading.hands)
    }
    const handsOn = Boolean(options.state) || Boolean(channel.file)
    // A dispatch filed under a number internal/work does not have at all is said apart: it is the one
    // case where no item can be read. An item that exists is legal whether it is open or closed -- a
    // closed item's dispatches are its history, and a just-opened one is legal the moment its item.toml
    // is there -- so this asks the item list, not the rows.
    const known = new Set(ids)
    const outside = [...new Set(reading.dispatches.map((entry) => entry.item))].filter((item) => !known.has(item))
    const ledger = new Map()
    for (const row of rows) {
        const item = await readItem(source, row.id)
        if (!item) continue
        ledger.set(row.id, unrecordedLines(item, reading.dispatches))
    }
    if (options.json) {
        for (const row of rows) if (ledger.has(row.id)) row.unrecorded = ledger.get(row.id)
        console.log(JSON.stringify({ handsFrom: options.state ? options.state : channel.file, rows, dispatchesOutsideOpen: outside }, null, 2))
        return
    }
    if (options.state) console.log(`经手人：${options.state}`)
    else if (channel.file) console.log(`经手人：${channel.file}`)
    else console.log('经手人：没有通道日志（--log 指一个，--state 读通道状态，或 --log none 明说不读）')
    const width = Math.max(0, ...rows.map((r) => r.id.length))
    for (const row of rows) {
        const flag = row.overrun.length ? '!' : ' '
        const hands = handsOn ? `  ${row.hands.length ? row.hands.join(',') : '-'}` : ''
        const stay = row.stayMs === null ? '?' : span(row.stayMs)
        const branches = row.branchTexts.length ? row.branchTexts.join(' | ') : '无分支'
        const over = row.overrun.length ? `  !! ${row.overrun.join('；')}` : ''
        const lost = ledger.get(row.id) ?? []
        const unrecorded = lost.length ? `  !! 派工未落账：${lost.join('、')}` : ''
        console.log(`${flag} ${row.id.padEnd(width)}  ${row.stage}  ${OWNERS[row.owner] ?? '?'}${hands}  ${stay}  ${branches}${over}${unrecorded}`)
    }
    if (outside.length > 0) console.log(`派工落在 internal/work 里没有的编号上：${outside.sort().join('、')}`)
    // A file that does not parse is named where it stands -- file, line, column, and the start of the
    // line -- and the rest of the table is still a reading. The exit says the reading is not clean, so a
    // gate or a person sees it without reading the whole table.
    for (const one of broken || []) {
        const at = one.line ? `${one.file}:${one.line}:${one.column}` : one.file
        console.log(`!! ${at} 读不通：${one.excerpt}…（${one.problem}）—— 那个事项不列，其余照常；先修文件`)
    }
    if ((broken || []).length > 0) process.exitCode = 1
}

async function runShow(options, id) {
    if (!id) fail('show needs an item id')
    const { git, source, now, channel } = await load(options)
    let item
    try {
        item = await readItem(source, id)
    } catch (error) {
        fail(`internal/work/${id}/item.toml does not parse${error.line ? ` at ${error.line}:${error.column}` : ''}: ${(error && error.message) || error}`)
    }
    if (!item) fail(`no item '${id}' under internal/work`)
    // The same table the list prints, so an item and its row cannot disagree; a closed item has no row.
    const { rows, ids } = await readAll(git, { ids: async () => [id], read: (i, f) => source.read(i, f) }, LINES, now)
    let view = rows[0] ?? { id, stage: item.stage, overrun: [], branches: [], branchTexts: [], hands: [] }
    const reading = channelReading(channel, ids)
    if (options.state) view = attachHands([view], holdersFrom(options.state))[0]
    else if (channel.file) view = attachHands([view], reading.hands)[0]
    const lost = unrecordedLines(item, reading.dispatches)
    if (options.json) {
        console.log(JSON.stringify({ ...view, itemToml: item.raw, history: item.history, unrecorded: lost }, null, 2))
        return
    }
    console.log('== item.toml ==')
    console.log(item.raw.trimEnd())
    console.log('\n== 分支状态 ==')
    if (options.state) console.log(`经手人：${view.hands.length ? view.hands.join('、') : '无'}（${options.state}）`)
    else if (channel.file) console.log(`经手人：${view.hands.length ? view.hands.join('、') : '无'}（${channel.file}）`)
    else console.log('经手人：没有通道日志')
    if (view.overrun.length) console.log(`!! ${view.overrun.join('；')}`)
    if (lost.length > 0) console.log(`!! 派工未落账：${lost.join('、')} —— 把它写进 history.md`)
    if (!view.branchTexts.length) console.log('（无分支）')
    for (const text of view.branchTexts) console.log(text)
    console.log('\n== history.md ==')
    console.log(item.history.trimEnd())
}

function tomlString(text) {
    return `"${text.replace(/\\/g, '\\\\').replace(/"/g, '\\"')}"`
}

function runNew(options, id, title) {
    if (!id || !title) fail('usage: new <id> "<title>" --owner coordinator|decision-maker [--stage <stage>]')
    if (!/^[a-z0-9]+(-[a-z0-9]+)*$/.test(id)) fail(`id '${id}' may only hold lowercase letters, digits and single hyphens`)
    if (!options.owner || !(options.owner in OWNERS)) fail('--owner must be coordinator or decision-maker')
    const stage = options.stage ?? '讨论'
    if (!STAGES.includes(stage)) fail(`--stage must be one of ${STAGES.join(' ')}`)
    const dir = path.join(options.root, 'internal', 'work', id)
    if (fs.existsSync(dir)) fail(`item '${id}' already exists`)
    const stamp = shanghaiStamp(clock(options))
    const toml = [
        `title = ${tomlString(title)}`,
        `owner = "${options.owner}"`,
        `stage = "${stage}"`,
        `since = "${stamp}"`,
        'branches = []',
        'criteria = []',
        'links = []',
        '',
    ].join('\n')
    const history = `# ${title}\n\n## ${stamp} ${WHO[options.owner]}：阶段\n\n立项，当前阶段：${stage}。\n`
    fs.mkdirSync(dir, { recursive: true })
    fs.writeFileSync(path.join(dir, 'item.toml'), toml)
    fs.writeFileSync(path.join(dir, 'history.md'), history)
    if (options.json) console.log(JSON.stringify({ id, title, owner: options.owner, stage, since: stamp }, null, 2))
    else console.log(`created internal/work/${id}`)
}

const { options, positional } = parseArgs(process.argv.slice(2))
const [command, ...rest] = positional
if (options.check) await runCheck(options)
else if (!command) await runList(options)
else if (command === 'show') await runShow(options, rest[0])
else if (command === 'new') runNew(options, rest[0], rest[1])
else fail(`unknown command '${command}'`)
