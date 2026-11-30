// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The reading tool for work items (`internal/work/<id>/`: `item.toml` and `history.md`).
 *
 *   node scripts/work.mjs                      one line per open item, stalled ones marked `!`
 *   node scripts/work.mjs show <id>            item.toml, the computed branch states, history.md
 *   node scripts/work.mjs new <id> "<title>" --owner coordinator|decision-maker [--stage <stage>]
 *
 * Options: `--json` prints the same content as structured data; `--no-fetch` skips refreshing
 * `gh/integration` and `gh/develop`; `--root <dir>` reads another checkout; `--ref <ref>` reads the
 * items from a git ref instead of the working tree; `--state <file>` is the channel's state (the
 * output of `coord.sh state`), from which the people on each item are read; `--now <ISO time>`
 * replaces the clock (the self-check pins it).
 *
 * This file is only the command line. Reading items, the branch states and the stage limits are
 * computed by `internal/tools/camel-oversight/items.js`, which the oversight plugin uses as well.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { fileURLToPath, pathToFileURL } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ITEMS = path.resolve(HERE, '../internal/tools/camel-oversight/items.js')
const { STAGES, HOUR, readAll, readItem, fsSource, gitSource, attachHands, span } = await import(pathToFileURL(ITEMS).href)

const OWNERS = { coordinator: 'C', 'decision-maker': 'D' }
const WHO = { coordinator: '协调者', 'decision-maker': '决策者' }
const FETCH_REMOTE = 'git@github.com:OpenCML/Camel.git'
const LINES = { integration: 'gh/integration', develop: 'gh/develop' }
const NO_HANDS = '经手人：看通道'

function parseArgs(argv) {
    const options = { json: false, fetch: true, root: path.resolve(HERE, '..'), now: null, owner: null, stage: null, ref: null, state: null }
    const positional = []
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        if (arg === '--json') options.json = true
        else if (arg === '--no-fetch') options.fetch = false
        else if (arg === '--root') options.root = path.resolve(argv[++i] ?? '')
        else if (arg === '--now') options.now = argv[++i]
        else if (arg === '--owner') options.owner = argv[++i]
        else if (arg === '--stage') options.stage = argv[++i]
        else if (arg === '--ref') options.ref = argv[++i]
        else if (arg === '--state') options.state = argv[++i]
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

async function load(options) {
    const sync = gitRunner(options.root)
    if (options.fetch) refreshRemote(sync)
    const git = async (args) => sync(args)
    const source = options.ref ? gitSource(git, options.ref) : fsSource(options.root)
    return { git, source, now: clock(options) }
}

async function runList(options) {
    const { git, source, now } = await load(options)
    let { rows } = await readAll(git, source, LINES, now)
    if (options.state) rows = attachHands(rows, holdersFrom(options.state))
    if (options.json) {
        console.log(JSON.stringify(rows, null, 2))
        return
    }
    if (!options.state) console.log(NO_HANDS)
    const width = Math.max(0, ...rows.map((r) => r.id.length))
    for (const row of rows) {
        const flag = row.overrun.length ? '!' : ' '
        const hands = options.state ? `  ${row.hands.length ? row.hands.join(',') : '-'}` : ''
        const stay = row.stayMs === null ? '?' : span(row.stayMs)
        const branches = row.branchTexts.length ? row.branchTexts.join(' | ') : '无分支'
        const tail = row.overrun.length ? `  !! ${row.overrun.join('；')}` : ''
        console.log(`${flag} ${row.id.padEnd(width)}  ${row.stage}  ${OWNERS[row.owner] ?? '?'}${hands}  ${stay}  ${branches}${tail}`)
    }
}

async function runShow(options, id) {
    if (!id) fail('show needs an item id')
    const { git, source, now } = await load(options)
    const item = await readItem(source, id)
    if (!item) fail(`no item '${id}' under internal/work`)
    // The same table the list prints, so an item and its row cannot disagree; a closed item has no row.
    const { rows } = await readAll(git, { ids: async () => [id], read: (i, f) => source.read(i, f) }, LINES, now)
    let view = rows[0] ?? { id, stage: item.stage, overrun: [], branches: [], branchTexts: [] }
    if (options.state) view = attachHands([view], holdersFrom(options.state))[0]
    if (options.json) {
        console.log(JSON.stringify({ ...view, itemToml: item.raw, history: item.history }, null, 2))
        return
    }
    console.log('== item.toml ==')
    console.log(item.raw.trimEnd())
    console.log('\n== 分支状态 ==')
    console.log(options.state ? `经手人：${view.hands.length ? view.hands.join('、') : '无'}` : NO_HANDS)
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
if (!command) await runList(options)
else if (command === 'show') await runShow(options, rest[0])
else if (command === 'new') runNew(options, rest[0], rest[1])
else fail(`unknown command '${command}'`)
