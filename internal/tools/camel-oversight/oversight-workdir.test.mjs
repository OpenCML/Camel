// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A binding row's worktree becomes the bound session's working directory: at bind and at a rebind, at
// creation for a session not yet live, and never on unbind (the directory stays where it is).
// Run: node internal/tools/camel-oversight/oversight-workdir.test.mjs
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { execFileSync } from '../../../scripts/lib/child-process.mjs'

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-workdir-'))
process.env.USERPROFILE = process.env.HOME = path.join(top, 'home')
fs.mkdirSync(path.join(top, 'home', '.camel-oversight'), { recursive: true })
const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.join(top, 'repo')
const logFile = path.join(top, 'log.jsonl')
const main = path.join(top, 'main')
const wt1 = path.join(top, 'wt1')
const wt2 = path.join(top, 'wt2')
const absent = path.join(top, 'absent')
for (const dir of [main, wt1, wt2]) fs.mkdirSync(dir, { recursive: true })

let ran = 0
let failed = 0
const check = (name, ok, detail = '') => {
    ran++
    if (ok) return
    failed++
    console.log(`FAIL ${name}: ${typeof detail === 'string' ? detail : JSON.stringify(detail)}`)
}
const pause = (ms) => new Promise((resolve) => setTimeout(resolve, ms))
const git = (...args) => execFileSync('git', ['-C', root, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false', ...args], { encoding: 'utf8' }).trim()

const agents = new Map()
const live = (id) => {
    const agent = { id, status: 'idle', session: { id, header: { cwd: main } }, inject() {} }
    agents.set(id, agent)
    return agent
}
// The service commits one directory per session and refuses a directory that does not exist; this
// stand-in keeps that contract and records every set.
const cwd = new Map()
const sets = []
const workingDirectory = {
    async set(agent, dir) {
        if (!path.isAbsolute(dir)) throw new Error('working-directory: cd must be absolute')
        if (!fs.existsSync(dir) || !fs.statSync(dir).isDirectory()) throw new Error(`working-directory: directory does not exist: ${JSON.stringify(dir)}`)
        sets.push({ agent: String(agent.id), dir })
        cwd.set(String(agent.id), dir)
        return dir
    },
    get(session) {
        return cwd.get(String(session.id)) ?? session.header.cwd
    },
}
const setFor = (id) => sets.filter((one) => one.agent === id)
const logEntries = () => fs.readFileSync(logFile, 'utf8').split('\n').filter(Boolean).map((line) => JSON.parse(line))

const routes = new Map()
const tools = new Map()
const created = []
const nothing = () => () => {}
const ctx = {
    logger: { warn: (text) => process.env.OVERSIGHT_TEST_LOG && console.log(text), info() {}, error() {}, debug() {} },
    effect: (fn) => fn(),
    get: () => undefined,
    agents: { list: () => [...agents.values()], get: (id) => agents.get(id) ?? null, currentInitiator: () => null },
    tools: { register: (tool) => (tools.set(tool.name, tool), () => {}) },
    on: (event, fn) => {
        if (event === 'agent/created') created.push(fn)
        return () => {}
    },
    inject: nothing,
    systemPrompt: { context: nothing },
    timer: { interval: nothing, timeout: nothing },
    webServer: { register: ({ path: at, handler }) => (routes.set(at, handler), () => {}) },
    workingDirectory,
}
const call = (at, method, body) =>
    new Promise((resolve) => {
        const on = (event, fn) => {
            if (event === 'data' && body) fn(Buffer.from(JSON.stringify(body)))
            if (event === 'end') fn()
        }
        void routes.get(at)({ method, url: at, headers: {}, on }, { writeHead(status) { this.status = status }, end(text) { resolve({ status: this.status, body: JSON.parse(text) }) } })
    })
const bind = (body) => call('/oversee/bind', 'POST', body)
const unbind = (body) => call('/oversee/unbind', 'POST', body)
const toolBind = async (args) => (await tools.get('oversight_bind').execute(args)).result
const toolUnbind = async (args) => (await tools.get('oversight_unbind').execute(args)).result

try {
    fs.mkdirSync(root, { recursive: true })
    git('init', '-q')
    git('config', 'core.autocrlf', 'false')
    const L = 'internal/work/lines'
    fs.mkdirSync(path.join(root, L, 'lang'), { recursive: true })
    fs.writeFileSync(path.join(root, L, 'policy.toml'), 'mode = "watch"\n')
    fs.writeFileSync(path.join(root, L, 'lang', 'line.toml'), 'title = "t"\nkind = "normal"\ndone = ["d"]\nnext = "n"\n')
    fs.writeFileSync(path.join(root, L, 'lang', 'cards.toml'), '[[card]]\nid = "C-1-1"\ndo = "a"\ndone = "b"\n\n[[card]]\nid = "C-1-2"\ndo = "a"\ndone = "b"\n')
    git('add', '-A')
    git('commit', '-q', '--allow-empty', '-m', 'lines')
    git('update-ref', 'refs/remotes/origin/integration', 'HEAD')
    for (const id of ['a', 'b', 'c', 'd', 'e']) live(id)
    fs.writeFileSync(logFile, `${JSON.stringify({ kind: 'claim', session: 'a', at: 1 })}\n`)
    const plugin = await import(pathToFileURL(path.join(here, 'index.js')).href)
    plugin.apply(ctx, { repo: root, logFile, fetch: false, buildHost: null, stateDir: path.join(top, 'state'), measureSeconds: 8 })

    // ---- bind and rebind through the channel's route: a helper of the other side ----------------
    const first = await bind({ agent: 'a', card: 'C-1-1', worktree: wt1 })
    check('the bind answers ok and names the directory it set', first.status === 200 && first.body.workdir?.ok === true && first.body.workdir.cwd === wt1 && setFor('a').at(-1)?.dir === wt1, first.body)
    check('the session reads the worktree as its directory', workingDirectory.get(agents.get('a').session) === wt1)
    fs.writeFileSync(path.resolve(workingDirectory.get(agents.get('a').session), 'rel-1.txt'), 'one')
    check('a relative write lands in the worktree, not in the startup directory', fs.existsSync(path.join(wt1, 'rel-1.txt')) && !fs.existsSync(path.join(main, 'rel-1.txt')))

    const second = await bind({ agent: 'a', card: 'C-1-1', worktree: wt2 })
    fs.writeFileSync(path.resolve(workingDirectory.get(agents.get('a').session), 'rel-2.txt'), 'two')
    check('a rebind to another worktree moves the session', second.body.workdir?.cwd === wt2 && setFor('a').at(-1)?.dir === wt2 && fs.existsSync(path.join(wt2, 'rel-2.txt')))
    const noWt = await bind({ agent: 'a', card: 'C-1-1' })
    check('a rebind without a worktree leaves the directory where it is', noWt.body.workdir === null && setFor('a').length === 2 && workingDirectory.get(agents.get('a').session) === wt2)
    await unbind({ agent: 'a' })
    check('unbinding leaves the directory where it is', setFor('a').length === 2 && workingDirectory.get(agents.get('a').session) === wt2)

    // ---- bind and rebind through the coordinator's tool, with a lane and its card ----------------
    const bound = await toolBind({ agent: 'b', slot: 'dev', lane: 'lane/x', card: 'C-1-1', worktree: wt1 })
    check('the tool bind sets the directory too', /^bound b/.test(bound) && bound.includes(`working directory set to ${wt1}`) && workingDirectory.get(agents.get('b').session) === wt1, bound)
    const rebound = await toolBind({ agent: 'b', slot: 'dev', lane: 'lane/x', card: 'C-1-1', worktree: wt2 })
    check('a tool rebind follows the new worktree', /^bound b/.test(rebound) && setFor('b').at(-1)?.dir === wt2 && workingDirectory.get(agents.get('b').session) === wt2, rebound)
    await toolUnbind({ agent: 'b' })
    check('the tool unbind does not move the session back', workingDirectory.get(agents.get('b').session) === wt2)

    // ---- a missing or relative worktree is reported and the row is still written -----------------
    const missing = await toolBind({ agent: 'c', slot: 'dev', lane: 'lane/x', card: 'C-1-1', worktree: absent })
    check('a missing directory is reported and the row is written', /^bound c/.test(missing) && /working directory was not changed: .*does not exist/.test(missing), missing)
    check('the missing directory leaves the session where it was', workingDirectory.get(agents.get('c').session) === main)
    check('the row and the failed set are in the log', logEntries().some((one) => one.kind === 'bind' && one.agent === 'c' && one.worktree === absent) && logEntries().some((one) => one.kind === 'workdir' && one.agent === 'c' && one.ok === false && /does not exist/.test(one.error || '')))
    const relative = await bind({ agent: 'd', worktree: 'wt-relative' })
    check('a relative worktree is refused before the service sees it', relative.body.workdir?.ok === false && /not an absolute path/.test(relative.body.workdir.error) && workingDirectory.get(agents.get('d').session) === main, relative.body)
    const noWtNew = await bind({ agent: 'e' })
    check('a row with no worktree never calls set', noWtNew.body.workdir === null && setFor('e').length === 0 && workingDirectory.get(agents.get('e').session) === main)

    // ---- a session bound before it is live gets its directory when it is created ----------------
    const early = await bind({ agent: 'late', card: 'C-1-1', worktree: wt1 })
    check('binding a session that is not live is reported, not dropped', early.status === 200 && early.body.workdir?.ok === false && /not live/.test(early.body.workdir.error), early.body)
    const lateAgent = live('late')
    for (const fn of created) fn({ agent: lateAgent })
    await pause(50)
    check('the created session starts in the row worktree', setFor('late').at(-1)?.dir === wt1 && workingDirectory.get(lateAgent.session) === wt1)
    await unbind({ agent: 'late' })
    check('unbinding the late session leaves it in the worktree', workingDirectory.get(lateAgent.session) === wt1)
    const fresh = live('fresh')
    for (const fn of created) fn({ agent: fresh })
    await pause(50)
    check('a created session with no row is left where it starts', workingDirectory.get(fresh.session) === main && setFor('fresh').length === 0)
    check('the fixture checkouts have no untracked or modified files', git('status', '--porcelain') === '')
} finally {
    try {
        fs.rmSync(top, { recursive: true, force: true })
    } catch {
        // a directory a running process still reads stays in the temporary directory
    }
}
console.log(`oversight-workdir: ${ran} checks, ${failed} failed`)
process.exit(failed === 0 && ran > 0 ? 0 : 1)
