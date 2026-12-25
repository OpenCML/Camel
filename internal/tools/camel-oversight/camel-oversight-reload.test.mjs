// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * How a pushed change of the plugin reaches the live directory: the watch's beat publishes it.
 *
 * What the beat decides does not need a running DSH: the plugin is imported here with a stub context,
 * its beat is run, and `/oversee/state` is read. Three properties are pinned, each of them a way to lose
 * the plugin:
 *
 *   1. a tree that fails its checks leaves the live directory alone, and the state says `file:line`;
 *   2. a process that was not loaded from the live directory leaves that directory alone;
 *   3. the plugin is never reconciled in place (`ctx.hmr.reconcileProfile`): doing so took the whole host
 *      process down, so a newer version is reported as waiting for a restart.
 *
 * The home directory is redirected first, so the plugin's machine-local config (log path, repo) and
 * the log it appends to are the test's own; nothing here reads or writes `%USERPROFILE%\.camel-oversight`.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { execFileSync } from '../../../scripts/lib/child-process.mjs'

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-reload-'))
process.env.USERPROFILE = path.join(sandbox, 'home')
process.env.HOME = process.env.USERPROFILE
fs.mkdirSync(path.join(process.env.USERPROFILE, '.camel-oversight'), { recursive: true })

const here = path.dirname(fileURLToPath(import.meta.url))
const pluginDir = here
const syncScript = path.join(here, '..', 'sync-oversight-live.mjs')
// The repository the sync reads is the checkout this file lives in, and the ref is one that exists
// there: `origin/develop` in a developer's clone, `HEAD` on the gate host, which clones the bare
// repository and pushes one lane branch. The old default was the developer's own checkout by its
// Windows path (`D:\Projects\Camel`, `origin/develop`), so every check that used it was untested
// everywhere else: on the host the sync could not even start (the path does not exist), and the
// first check -- "the sync puts the committed tree in the live directory" -- reported a sync
// failure with no hint of why. The ref still names a commit, which is the property these checks
// pin: the tree comes out of the object database, never out of a worktree.
const repo = process.env.CAMEL_OVERSIGHT_REPO || path.resolve(here, '../../..')
const ref = (() => {
    try {
        execFileSync('git', ['-C', repo, 'rev-parse', '--verify', '--quiet', 'origin/develop^{commit}'], {
            stdio: ['ignore', 'pipe', 'ignore'],
            encoding: 'utf8',
        })
        return 'origin/develop'
    } catch {
        return 'HEAD'
    }
})()
const logFile = path.join(sandbox, 'log.jsonl')

let checks = 0
let failures = 0
const check = (name, condition, detail = '') => {
    checks += 1
    if (condition) process.stdout.write(`PASS ${name}\n`)
    else {
        failures += 1
        process.stdout.write(`FAIL ${name}${detail ? `: ${detail}` : ''}\n`)
    }
}

const toUrl = (file) => {
    let resolved = path.resolve(file).replace(/\\/g, '/')
    if (!resolved.startsWith('/')) resolved = '/' + resolved
    return 'file://' + encodeURI(resolved)
}

/** One plugin instance, with a context that records what it would have registered. */
async function instance({ loadFrom, liveDir, repoPath = repo, ref: syncRef = ref, hmr = null }) {
    const routes = new Map()
    const beats = []
    const ctx = {
        logger: { warn() {}, info() {}, error() {}, debug() {} },
        effect: (fn) => {
            const disposer = fn()
            return () => {
                if (typeof disposer === 'function') disposer()
            }
        },
        get: (name) => (name === 'hmr' ? hmr : undefined),
        agents: { list: () => [], get: () => null, currentInitiator: () => null },
        tools: { register: () => () => {} },
        on: () => () => {},
        inject: () => () => {},
        systemPrompt: { context: () => () => {} },
        timer: {
            interval: (fn) => {
                beats.push(fn)
                return () => {}
            },
            timeout: (fn) => {
                beats.push(fn)
                return () => {}
            },
        },
        webServer: {
            register: ({ path: routePath, handler }) => {
                routes.set(routePath, handler)
                return () => {}
            },
        },
    }
    const module = await import(toUrl(path.join(loadFrom, 'index.js')))
    module.apply(ctx, { repo: repoPath, syncScript, syncRef, liveDir, logFile })
    routes.beats = beats
    return routes
}

/** A response the route can write to, remembering when the body was finished. */
function response() {
    return {
        status: 0,
        body: null,
        headers: null,
        endedAt: 0,
        writeHead(status, headers) {
            this.status = status
            this.headers = headers
        },
        end(body) {
            this.body = body === undefined ? null : JSON.parse(body)
            this.endedAt = Date.now()
        },
    }
}

async function call(routes, routePath, method = 'POST') {
    const handler = routes.get(routePath)
    if (!handler) throw new Error(`route ${routePath} was not registered`)
    const res = response()
    await handler({ method, url: routePath, headers: {}, on() {} }, res)
    return res
}

// ---- a fixture repository with three trees: good, unparsable, and parses-then-throws -------------

function fixture() {
    const root = path.join(sandbox, 'fixture')
    const dir = path.join(root, 'internal', 'tools', 'camel-oversight')
    fs.mkdirSync(dir, { recursive: true })
    const git = (...args) =>
        execFileSync('git', ['-C', root, '-c', 'user.name=selftest', '-c', 'user.email=selftest@example.com', ...args], {
            encoding: 'utf8',
        })
    const write = (name, text) => fs.writeFileSync(path.join(dir, name), text)
    const commit = (message) => {
        git('add', '-A')
        git('commit', '-q', '-m', message)
        return git('rev-parse', 'HEAD').trim()
    }
    const good = `export const name = 'camel-oversight'\nexport function apply(ctx) { void ctx }\n`
    git('init', '-q')
    fs.writeFileSync(path.join(dir, 'package.json'), JSON.stringify({ name: '@local/camel-oversight', type: 'module' }) + '\n')
    write('index.js', good)
    write('measure.js', 'export const measure = () => ({ at: Date.now() })\n')
    // The rules are the plugin's own: the beat runs them and the state is read through them.
    const rules = fs.readFileSync(path.join(pluginDir, 'rules.js'), 'utf8')
    write('rules.js', rules)
    write('client.js', "window.__ModuleLoader__.load({ id: '@local/camel-oversight', factory() { return {} } })\n")
    const first = commit('fixture: good')
    // The pushed line has moved on: the hot-reload reading is "the file this process imported is
    // not the file the ref holds", and that pair has to exist in the fixture.
    write('rules.js', `${rules}\n// moved on\n`)
    const movedOn = commit('fixture: rules moved on')
    git('update-ref', 'refs/remotes/origin/integration', movedOn)
    write('index.js', 'export const name = "camel-oversight"\nexport function apply( {\n')
    const unparsable = commit('fixture: does not parse')
    write('index.js', 'throw new Error("parses, then dies")\n')
    const throwing = commit('fixture: parses and throws')
    return { root, first, unparsable, throwing, movedOn }
}

async function run() {
    const fix = fixture()

    const published = async (routes) => {
        const beat = routes.beats.filter((fn) => fn.length === 0).pop()
        await beat()
        // `beat` is started with `void`; the record or the refusal is what says the publishing ended.
        for (let i = 0; i < 100; i += 1) {
            const { body } = await call(routes, '/oversee/state', 'GET')
            const plugin = body.plugin
            if (!plugin) throw new Error(`/oversee/state: ${JSON.stringify(body)}`)
            if (plugin.pending || plugin.refused) return plugin
            await new Promise((resolve) => setTimeout(resolve, 200))
        }
        return (await call(routes, '/oversee/state', 'GET')).body.plugin
    }
    // A live directory holding this checkout's plugin, as a process loaded from it finds it.
    const liveCopy = (name) => {
        const dir = path.join(sandbox, name)
        fs.mkdirSync(dir, { recursive: true })
        for (const file of fs.readdirSync(pluginDir).filter((entry) => entry.endsWith('.js') || entry === 'package.json')) {
            fs.copyFileSync(path.join(pluginDir, file), path.join(dir, file))
        }
        return dir
    }
    const text = (dir) => fs.readFileSync(path.join(dir, 'index.js'), 'utf8')
    const calls = []
    const hmr = { runExclusive: (operation) => operation(), reconcileProfile: async (ids) => (calls.push(ids), { warnings: [], pending: [] }) }

    // ---- 1. a changed tree is published, and waits for a restart ------------------------------------
    const liveA = liveCopy('live-a')
    const routesA = await instance({ loadFrom: liveA, liveDir: liveA, repoPath: fix.root, ref: fix.first, hmr })
    const good = await published(routesA)
    check('the beat puts the pushed tree in the live directory', text(liveA).includes('void ctx') && good.synced === fix.first, JSON.stringify(good))
    check('the state says a newer version waits', good.pending === true && good.refused === null, JSON.stringify(good))
    check('the plugin is never reconciled in place', calls.length === 0, JSON.stringify(calls))
    check('no reload route is registered', !routesA.has('/oversee/reload'))

    // ---- 2. a process that loaded what is published has nothing waiting -----------------------------
    const liveSame = liveCopy('live-same')
    fs.copyFileSync(`${liveA}.sync.json`, `${liveSame}.sync.json`)
    const routesSame = await instance({ loadFrom: liveSame, liveDir: liveSame, repoPath: fix.root, ref: fix.first })
    const same = (await call(routesSame, '/oversee/state', 'GET')).body.plugin
    check('a process that loaded the published tree has nothing waiting', same.pending === false && same.loaded === fix.first, JSON.stringify(same))

    // ---- 3. a tree that does not parse, and one that throws on import, are refused ------------------
    for (const [name, commit] of [['unparsable', fix.unparsable], ['throwing', fix.throwing]]) {
        const live = liveCopy(`live-${name}`)
        const before = text(live)
        const refused = await published(await instance({ loadFrom: live, liveDir: live, repoPath: fix.root, ref: commit }))
        check(`the ${name} tree is refused with a line`, Boolean(refused.refused) && Number(refused.refused.line) > 0, JSON.stringify(refused))
        check(`the ${name} tree leaves the live directory alone`, text(live) === before && refused.pending === false)
    }

    // ---- 4. a process loaded from elsewhere publishes nothing ---------------------------------------
    const liveB = path.join(sandbox, 'live-b')
    const routesB = await instance({ loadFrom: pluginDir, liveDir: liveB, repoPath: fix.root, ref: fix.first })
    await routesB.beats.filter((fn) => fn.length === 0).pop()()
    await new Promise((resolve) => setTimeout(resolve, 3000))
    check('a process loaded from elsewhere leaves the live directory alone', !fs.existsSync(liveB))

    // ---- 5. a binding row goes after its child has been gone for a day ------------------------------
    const { expiredRows } = await import(toUrl(path.join(pluginDir, 'slots.js')))
    const seen = new Map()
    const row = { agent: 'gone' }
    const hour = 3_600_000
    check('a row first seen without its child is kept', expiredRows([row], seen, 0).length === 0)
    check('it goes after a day', expiredRows([row], seen, 24 * hour).length === 1)
    expiredRows([], seen, 25 * hour)
    check('a child that came back starts the day again', expiredRows([row], seen, 26 * hour).length === 0)

    // ---- 6. the hot reload seeds from the file it imported, not from the pushed version -----------
    // The live directory holds the version an earlier sync published; the ref has moved on. A seed
    // taken from the pushed blob made the two agree for ever without one import, which is how the
    // rules stayed on the old version with every beat reporting nothing to do.
    const hotLive = path.join(sandbox, 'live-hot')
    fs.mkdirSync(hotLive, { recursive: true })
    for (const name of fs.readdirSync(pluginDir).filter((entry) => entry.endsWith('.js') || entry === 'package.json')) {
        fs.copyFileSync(path.join(pluginDir, name), path.join(hotLive, name))
    }
    const oldRules = execFileSync('git', ['-C', fix.root, 'show', `${fix.first}:internal/tools/camel-oversight/rules.js`], {
        encoding: 'utf8',
    })
    fs.writeFileSync(path.join(hotLive, 'rules.js'), oldRules)
    const routesF = await instance({ loadFrom: hotLive, liveDir: hotLive, repoPath: fix.root, ref: fix.first })
    const hotBeats = (routesF.beats || []).filter((fn) => fn.length === 0)
    const logText = () => (fs.existsSync(logFile) ? fs.readFileSync(logFile, 'utf8') : '')
    const hotCount = () => logText().split('\n').filter((line) => line.includes('"hot-reload"')).length
    const beforeHot = hotCount()
    if (hotBeats.length > 0) await hotBeats[hotBeats.length - 1]()
    // `beat` is started with `void`: the timer callback returns before the watch has finished, so a
    // reading taken on the next line would be taken before the import it is about.
    await new Promise((resolve) => setTimeout(resolve, 3000))
    const afterFirst = hotCount()
    check(
        'the first beat imports every file the ref moved on',
        afterFirst > beforeHot,
        `${beforeHot} -> ${afterFirst} hot-reload line(s), ${hotBeats.length} beat(s) registered`,
    )
    if (hotBeats.length > 0) await hotBeats[hotBeats.length - 1]()
    // `beat` is started with `void`: the timer callback returns before the watch has finished, so a
    // reading taken on the next line would be taken before the import it is about.
    await new Promise((resolve) => setTimeout(resolve, 3000))
    const afterSecond = hotCount()
    check('the second beat imports nothing', afterSecond === afterFirst, `${afterFirst} -> ${afterSecond} hot-reload line(s)`)

    // ---- 7. nothing above wrote to the machine's own home or log ----------------------------------
    check('the test used its own log', fs.readFileSync(logFile, 'utf8').length > 0)
}

run().then(
    () => {
        fs.rmSync(sandbox, { recursive: true, force: true })
        process.stdout.write(`${failures === 0 ? 'ok' : 'FAILED'}: ${checks - failures}/${checks} checks\n`)
        process.exitCode = failures === 0 ? 0 : 1
    },
    (error) => {
        fs.rmSync(sandbox, { recursive: true, force: true })
        process.stdout.write(`FAILED: ${error && error.stack ? error.stack : error}\n`)
        process.exitCode = 1
    },
)