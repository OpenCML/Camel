// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What `POST /oversee/reload` does, and in which order.
 *
 * The route can only be reached from a running DSH, but what it decides does not need one: `apply()`
 * takes a context, and every decision the route makes -- refuse a broken tree with the file and the
 * line, do nothing when the content has not moved, refuse to "reload" when the process did not load
 * from the live directory, and answer BEFORE the restart -- is made from `ctx` and from the sync
 * script's outcome. So the plugin is imported here with a stub context, and the route is called with
 * the request and response a web server would hand it.
 *
 * Four properties are the ones worth pinning, because each of them is a way to lose the plugin:
 *
 *   1. a sync that fails leaves the live directory alone, and says `file:line`;
 *   2. a sync that changes nothing, on a process that loaded that very commit, asks for nothing -- a push
 *      that leaves the plugin untouched must not ask anyone to restart a coordinator mid-turn;
 *   3. a plugin that is not loaded from the live directory refuses rather than re-importing the old
 *      files and reporting success;
 *   4. the route never reconciles the plugin in place (`ctx.hmr.reconcileProfile`): doing so took the
 *      whole host process down, so when the files on disk are not the ones running the answer asks for
 *      a restart made on purpose.
 *
 * The home directory is redirected first, so the plugin's machine-local config (log path, repo) and
 * the log it appends to are the test's own; nothing here reads or writes `%USERPROFILE%\.camel-oversight`.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from '../../scripts/lib/child-process.mjs'

const sandbox = fs.mkdtempSync(path.join(os.tmpdir(), 'oversight-reload-'))
process.env.USERPROFILE = path.join(sandbox, 'home')
process.env.HOME = process.env.USERPROFILE
fs.mkdirSync(path.join(process.env.USERPROFILE, '.camel-oversight'), { recursive: true })

const here = path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'))
const pluginDir = path.join(here, 'camel-oversight')
const syncScript = path.join(here, 'sync-oversight-live.mjs')
// The repository the sync reads is the checkout this file lives in, and the ref is one that exists
// there: `origin/develop` in a developer's clone, `HEAD` on the gate host, which clones the bare
// repository and pushes one lane branch. The old default was the developer's own checkout by its
// Windows path (`D:\Projects\Camel`, `origin/develop`), so every check that used it was untested
// everywhere else: on the host the sync could not even start (the path does not exist), and the
// first check -- "the sync puts the committed tree in the live directory" -- reported a sync
// failure with no hint of why. The ref still names a commit, which is the property these checks
// pin: the tree comes out of the object database, never out of a worktree.
const repo = process.env.CAMEL_OVERSIGHT_REPO || path.resolve(here, '..', '..')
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
    write('measure.js', 'export const measure = () => ({})\n')
    write('rules.js', 'export const RULES = []\n')
    write('client.js', "window.__ModuleLoader__.load({ id: '@local/camel-oversight', factory() { return {} } })\n")
    const first = commit('fixture: good')
    // The pushed line has moved on: the hot-reload reading is "the file this process imported is
    // not the file the ref holds", and that pair has to exist in the fixture.
    write('rules.js', 'export const RULES = ["moved on"]\n')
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

    // ---- 1. a good sync, from a process that is NOT loaded from the live directory ----------------
    const liveA = path.join(sandbox, 'live-a')
    const routesA = await instance({ loadFrom: pluginDir, liveDir: liveA })
    const first = await call(routesA, '/oversee/reload')
    check('the sync puts the committed tree in the live directory', fs.existsSync(path.join(liveA, 'index.js')) && fs.existsSync(path.join(liveA, 'package.json')))
    check('the record beside the live directory names the commit', fs.readFileSync(`${liveA}.sync.json`, 'utf8').includes(first.body.sha))
    check('a plugin loaded from elsewhere refuses to claim a reload', first.status === 409 && first.body.reload === 'refused', JSON.stringify(first.body))
    check(
        'the refusal names both directories',
        typeof first.body.reason === 'string' && first.body.reason.includes(pluginDir) && first.body.reason.includes(liveA),
        String(first.body.reason),
    )

    // ---- 2. the same commit again is not a reload -------------------------------------------------
    const second = await call(routesA, '/oversee/reload')
    check('an unchanged tree on a process loaded from elsewhere still refuses', second.status === 409 && second.body.changed === false && second.body.reload === 'refused', JSON.stringify(second.body))

    // ---- 3. the band's version field ----------------------------------------------------------------
    const state = await call(routesA, '/oversee/state', 'GET')
    const plugin = state.body.plugin || {}
    check('state carries the version the last sync published', plugin.synced === second.body.sha, JSON.stringify(plugin))
    check('a process that started before the sync reports no loaded version', plugin.loaded === null, JSON.stringify(plugin.loaded))
    check('state says the plugin is not loaded from the live directory', plugin.fromLive === false, JSON.stringify(plugin.fromLive))
    check('state names the loading path', plugin.loading === pluginDir, JSON.stringify(plugin.loading))

    // ---- 4. a tree that does not parse is refused, with the file and the line -----------------------
    const liveB = path.join(sandbox, 'live-b')
    const routesB = await instance({ loadFrom: pluginDir, liveDir: liveB, repoPath: fix.root, ref: fix.unparsable })
    const bad = await call(routesB, '/oversee/reload')
    check('an unparsable index.js is refused', bad.status === 409 && bad.body.ok === false && bad.body.stage === 'check', JSON.stringify(bad.body))
    check('the refusal names the file and the line', bad.body.file === 'index.js' && Number(bad.body.line) > 0, JSON.stringify(bad.body))
    check('the refusal says the live directory was not touched', bad.body.liveUnchanged === true, JSON.stringify(bad.body.liveUnchanged))
    check('the live directory does not exist after a refusal', !fs.existsSync(liveB))
    process.stdout.write(`     refusal read: ${bad.body.message}\n`)

    // ---- 5. a tree that parses and throws is refused at the import gate ----------------------------
    const liveC = path.join(sandbox, 'live-c')
    const routesC = await instance({ loadFrom: pluginDir, liveDir: liveC, repoPath: fix.root, ref: fix.throwing })
    const boom = await call(routesC, '/oversee/reload')
    check('an index.js that throws on import is refused before the live directory moves', boom.status === 409 && boom.body.stage === 'import' && !fs.existsSync(liveC), JSON.stringify(boom.body))
    check('the import refusal names a line too', Number(boom.body.line) >= 1, JSON.stringify(boom.body.line))
    process.stdout.write(`     refusal read: ${boom.body.message}\n`)

    // ---- 6. loaded from the live directory: the reload path, including the order of the two --------
    const liveD = path.join(sandbox, 'live-d')
    fs.mkdirSync(liveD, { recursive: true })
    // Every module the plugin imports, so a module added to the plugin is copied without editing this list.
    for (const name of fs.readdirSync(pluginDir).filter((entry) => entry.endsWith('.js') || entry === 'package.json')) {
        fs.copyFileSync(path.join(pluginDir, name), path.join(liveD, name))
    }
    const calls = []
    const hmr = {
        runExclusive: (operation) => operation(),
        reconcileProfile: async (ids) => {
            calls.push({ ids, at: Date.now() })
            return { warnings: [], pending: [] }
        },
    }
    const routesD = await instance({ loadFrom: liveD, liveDir: liveD, hmr })
    const reloaded = await call(routesD, '/oversee/reload')
    check('a plugin loaded from the live directory is told to restart', reloaded.status === 200 && reloaded.body.reload === 'restart-needed', JSON.stringify(reloaded.body))
    check('the answer names the loading path', reloaded.body.loadedFrom === liveD, JSON.stringify(reloaded.body.loadedFrom))
    await new Promise((resolve) => setTimeout(resolve, 700))
    check('the route never reconciles the plugin in place', calls.length === 0, JSON.stringify(calls))

    // ---- 7. a process running an older live directory than the last sync reads as "pending" --------
    // This is the band's 待重载: `loaded` is read once, when the instance starts; `synced` follows the
    // record. A sync that lands between the two is exactly the state the button has to resolve, and a
    // process with no hmr service must say so instead of pretending it reloaded.
    const routesE = await instance({ loadFrom: liveD, liveDir: liveD, repoPath: fix.root, ref: fix.first, hmr: null })
    const before = (await call(routesE, '/oversee/state', 'GET')).body.plugin || {}
    check('a process loaded from the live directory reports the version it loaded', typeof before.loaded === 'string' && before.loaded === before.synced, JSON.stringify(before))
    const unavailable = await call(routesE, '/oversee/reload')
    check('a sync that moved the live directory asks for a restart, with or without an hmr service', unavailable.status === 200 && unavailable.body.reload === 'restart-needed', JSON.stringify(unavailable.body))
    const after = (await call(routesE, '/oversee/state', 'GET')).body.plugin || {}
    check('state then reads the synced version as newer than the loaded one', after.synced === fix.first && after.loaded !== after.synced, JSON.stringify(after))
    const routesSame = await instance({ loadFrom: liveD, liveDir: liveD, repoPath: fix.root, ref: fix.first, hmr: null })
    const current = await call(routesSame, '/oversee/reload')
    check('a process that loaded the commit the live directory holds is asked for nothing', current.status === 200 && current.body.changed === false && current.body.reload === 'not-needed', JSON.stringify(current.body))

    // ---- 8. the hot reload seeds from the file it imported, not from the pushed version -----------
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