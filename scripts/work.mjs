// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading tool for work items (`internal/work/<id>/`: `item.toml` and the history file).
 *
 *   node scripts/work.mjs                      one line per open item, stalled ones marked `!`
 *   node scripts/work.mjs show <id>            item.toml, the computed branch states, the history
 *   node scripts/work.mjs new <id> "<title>" --owner <party> [--stage <stage>]
 *   node scripts/work.mjs --check              asks whether every item.toml reads, whether every path it
 *                                              links to is in the tree, and whether every branch it names
 *                                              is a local ref; exits 1 when one is not (the gate's
 *                                              question; it prints no table)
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
const { STAGES, HOUR, readAll, readItem, fsSource, gitSource, attachHands, bindingRows, handsFrom, span } = await import(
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

// A link is one of three things, and only the first is judged. A path: the whole link names a location
// in this repository (a page under `docs/`, the directory `docs/design/graph-model/`), written with
// or without backticks. A path in the archived submission repositories (the roots named by
// `OTHER_REPOSITORIES` below): those are outside this tree, so asking whether they exist here asks
// the wrong question -- the one exemption this gate has, and the count is printed. Anything else is
// prose -- a sentence that may mention a path but is not one -- and it is counted and printed too,
// never dropped in silence: a gate that ignored a link without saying so could not be told from one
// that judged it.
const PATH_LINK = /^[A-Za-z0-9_.\-]+(?:\/[A-Za-z0-9_.\-]+)+\/?$/
const OTHER_REPOSITORIES = ['CC2027', 'ECOOP2027']

// The line a link sits on, found in the item file's own text: the reader keeps the file, so the refusal
// can point at the line a person has to edit. `null` when the text is not there verbatim (an escaped
// string, say), and then the file is named without a line.
function lineOf(raw, needle) {
    const at = needle ? raw.indexOf(needle) : -1
    return at < 0 ? null : raw.slice(0, at).split('\n').length
}

// `--check` is the one question a gate asks of this directory: does every item file read, does every path
// it links to exist, and is every branch it names real? It prints no table -- a file that reads is not
// news -- and names each refusal as `file:line: what`, so it says where to look. The exit is 1 when one
// is refused and 0 otherwise. The channel's log is not read here, because a torn log is not a broken item
// file, and neither integration nor develop is asked: those questions made this gate a wait of minutes,
// while a local `refs/heads` and the tree in front of us answer in one pass.
async function runCheck(options) {
    const sync = gitRunner(options.root)
    if (options.fetch) refreshRemote(sync)
    const git = async (args) => sync(args)
    const source = options.ref ? gitSource(git, options.ref) : fsSource(options.root)
    const ids = await source.ids()
    const broken = []
    const wrong = []
    const links = { path: 0, external: 0, prose: 0 }
    let names = 0
    // Whether a path is in the tree the items were read from: a file or a directory, either way (`exists`
    // of `docs/design/graph-model/` is a yes). A link may be written from the repository root or from the
    // item's own directory -- the `history` page beside `item.toml`, `core-editblocks/history` beside the
    // other items -- so the three places it can stand are tried in that order.
    const exists = options.ref
        ? async (p) => (await git(['ls-tree', '--name-only', options.ref, '--', p])).trim() !== ''
        : async (p) => fs.existsSync(path.join(options.root, p))
    // The names `refs/heads/<name>` resolves to, read in one pass: the same question
    // `git rev-parse --verify refs/heads/<name>` asks, asked once for all of them.
    let local = new Set()
    try {
        const out = await git(['for-each-ref', '--format=%(refname:short)', 'refs/heads'])
        local = new Set(out.split('\n').map((one) => one.trim()).filter(Boolean))
    } catch {
        // Not a repository, or no refs: every name is then missing, which is said rather than hidden.
    }
    for (const id of ids) {
        let item
        try {
            item = await readItem(source, id)
        } catch (error) {
            broken.push({
                file: `internal/work/${id}/item.toml`,
                line: error && error.line ? error.line : null,
                column: error && error.column ? error.column : null,
                problem: String((error && error.message) || error),
            })
            continue
        }
        if (!item) continue
        const file = `internal/work/${id}/item.toml`
        for (const link of item.links ?? []) {
            const text = String(link)
            const bare = text.replace(/`/g, '').trim()
            const first = bare.split('/')[0]
            if (OTHER_REPOSITORIES.includes(first)) {
                links.external++
                continue
            }
            if (!PATH_LINK.test(bare)) {
                links.prose++
                continue
            }
            links.path++
            const clean = bare.replace(/\/+$/, '')
            const besideItem = ['internal', 'work', id, ...clean.split('/')].join('/')
            const besideItems = ['internal', 'work', ...clean.split('/')].join('/')
            if ((await exists(clean)) || (await exists(besideItem)) || (await exists(besideItems))) continue
            wrong.push({ at: `${file}:${lineOf(item.raw, text) ?? ''}`, problem: `${clean} -- no such path` })
        }
        const seen = new Set()
        for (const name of item.branches ?? []) {
            names++
            if (seen.has(name)) wrong.push({ at: `${file}:${lineOf(item.raw, `"${name}"`) ?? ''}`, problem: `${name} -- named twice` })
            seen.add(name)
            if (!local.has(name)) wrong.push({ at: `${file}:${lineOf(item.raw, `"${name}"`) ?? ''}`, problem: `${name} -- no such branch` })
        }
    }
    for (const one of broken) {
        const at = one.line ? `${one.file}:${one.line}:${one.column}` : one.file
        console.log(`${at}: ${one.problem}`)
    }
    for (const one of wrong) console.log(`${one.at}: ${one.problem}`)
    // What was read and what was left alone, always printed: the counts are the difference between a
    // reading that judged a link and one that passed over it.
    console.log(`links: ${links.path} path-shaped, judged`)
    console.log(`external: ${links.external}`)
    console.log(`prose: ${links.prose} (not a path), not judged`)
    console.log(`branches: ${names} named`)
    if (broken.length > 0 || wrong.length > 0) {
        process.exitCode = 1
        return
    }
    console.log(`work: ${ids.length} item(s) read`)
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
    if (options.json) {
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
        console.log(`${flag} ${row.id.padEnd(width)}  ${row.stage}  ${OWNERS[row.owner] ?? '?'}${hands}  ${stay}  ${branches}${over}`)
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
    if (options.json) {
        console.log(JSON.stringify({ ...view, itemToml: item.raw, history: item.history }, null, 2))
        return
    }
    console.log('== item.toml ==')
    console.log(item.raw.trimEnd())
    console.log('\n== 分支状态 ==')
    if (options.state) console.log(`经手人：${view.hands.length ? view.hands.join('、') : '无'}（${options.state}）`)
    else if (channel.file) console.log(`经手人：${view.hands.length ? view.hands.join('、') : '无'}（${channel.file}）`)
    else console.log('经手人：没有通道日志')
    if (view.overrun.length) console.log(`!! ${view.overrun.join('；')}`)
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
