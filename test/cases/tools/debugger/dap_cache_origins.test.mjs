// A unit taken from the module cache carries the source origins of its graph nodes, regions and
// graph entities. Debugger breakpoints, fault positions and positioned `std::gir` output must be
// the same in a cold run (the unit compiled from source) and a hot run (the unit loaded from its
// `__cmc__` body), on both debuggable back ends. The body stores each source file by its R1
// root-relative module identity, so the run exercises the write, the identity resolution and the
// restore in the reading process. The sources are copies in the test's own scratch folder and the
// cache this test reads is the one beside them (`files.cache`): the sessions ask for the debugger's
// default with `cache: 'source'`, because the client otherwise names the runner's scratch root.

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'
import { runTest, check, checkEq, fixture, lineOf, REPO_ROOT } from '../../../tools/debugger/client.mjs'

const NAMES = ['cache_origins_lib.cml', 'cache_origins.cml', 'cache_origins_fault.cml']
const CACHE = path.join('__cmc__', 'cache_origins_lib.cmc')
const CAMEL = path.join(process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest'), 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')

function copySources(dir) {
    for (const name of NAMES) {
        fs.copyFileSync(fixture(name), path.join(dir, name))
    }
    return {
        program: path.join(dir, 'cache_origins.cml'),
        fault: path.join(dir, 'cache_origins_fault.cml'),
        lib: path.join(dir, 'cache_origins_lib.cml'),
        cache: path.join(dir, CACHE),
    }
}

async function breakpointSession(t, dir, files, backend) {
    // The cache is the one beside the copied sources: no runner scratch root for this session.
    const dap = await t.dap({ cache: 'source' })
    const out = {}
    out.initialize = await dap.request('initialize', { clientID: 'test', adapterID: 'camel' })
    out.launch = await dap.request('launch', { program: files.program, passes: [backend] })
    if (!out.launch.success) {
        await dap.stop()
        return { ...out, stops: [], stdout: '', console: '', exit: null }
    }
    await dap.waitEvent('initialized')
    const lines = await dap.request('setBreakpoints', {
        source: { path: files.program },
        breakpoints: [{ line: lineOf(files.program, 'mark:call') }, { line: lineOf(files.program, 'mark:print') }],
    })
    out.lines = lines.body?.breakpoints?.map((b) => ({ verified: b.verified, line: b.line }))
    const fn = await dap.request('setFunctionBreakpoints', {
        breakpoints: [{ name: 'cache_origins_lib::twice' }],
    })
    out.fn = fn.body?.breakpoints?.map((b) => ({ verified: b.verified, message: b.message }))
    await dap.request('configurationDone')

    const stops = []
    for (;;) {
        const s = await dap.waitStopOrEnd()
        if (s === 'end' || !s || !s.reason) {
            break
        }
        stops.push({ reason: s.reason, name: s.name, line: s.line, source: s.top?.source?.name, names: s.names })
        await dap.request('continue', { threadId: 1 })
    }
    const exited = await dap.waitEvent('exited')
    const session = {
        initialize: out.initialize.success,
        launch: out.launch.success,
        lines: out.lines,
        fn: out.fn,
        stops,
        stdout: dap.outputOf('stdout'),
        console: dap.outputOf('console'),
        exit: exited?.body?.exitCode,
    }
    await dap.stop()
    return session
}

function faultRun(dir, files, backend) {
    const result = spawnSync(CAMEL, [files.fault, backend], {
        cwd: dir,
        env: { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) },
        encoding: 'utf8',
        timeout: 120000,
    })
    return {
        status: result.status,
        stdout: result.stdout || '',
        stderr: result.stderr || '',
        error: result.error ? String(result.error) : null,
    }
}

function girRun(dir, files) {
    const result = spawnSync(CAMEL, [files.program, 'std::gir', 'std::nop'], {
        cwd: dir,
        env: { ...process.env, CAMEL_HOME: path.dirname(path.dirname(CAMEL)) },
        encoding: 'utf8',
        timeout: 120000,
    })
    return {
        status: result.status,
        stdout: result.stdout || '',
        stderr: result.stderr || '',
        error: result.error ? String(result.error) : null,
    }
}

function maskedGir(text) {
    return text.replace(/origin=\d+/g, 'origin=<id>')
}

function girPositions(text) {
    return [...text.matchAll(/span="([^"]*)"[^\n]*?srcfile="([^"]*)"/g)].map((m) => [m[1], m[2]])
}

async function checkCacheUnchanged(afterCold, cachePath) {
    const found = fs.existsSync(cachePath)
    check(found, `the cold run wrote ${CACHE}`)
    if (!found) {
        const root = path.dirname(path.dirname(cachePath))
        const walk = (dir, depth) => {
            if (depth > 2 || !fs.existsSync(dir)) {
                return []
            }
            const out = []
            for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
                const file = path.join(dir, entry.name)
                out.push(file)
                if (entry.isDirectory()) {
                    out.push(...walk(file, depth + 1))
                }
            }
            return out
        }
        console.log(`     scratch files: ${walk(root, 0).join('\n       ')}`)
        return null
    }
    return { bytes: fs.readFileSync(cachePath), mtimeMs: fs.statSync(cachePath).mtimeMs }
}

function sameCache(before, cachePath) {
    if (!before || !fs.existsSync(cachePath)) {
        return false
    }
    const now = fs.statSync(cachePath)
    return fs.readFileSync(cachePath).equals(before.bytes) && now.mtimeMs === before.mtimeMs
}

await runTest(async (t) => {
    for (const backend of ['std::fvm', 'std::nvm']) {
        const on = (what) => `${backend}: ${what}`

        // ---- line and function breakpoints in a cached unit ------------------------------
        {
            const dir = t.dir()
            const files = copySources(dir)
            const cold = await breakpointSession(t, dir, files, backend)
            check(cold.launch, on('the cold breakpoint session launches'))
            const cacheAfterCold = await checkCacheUnchanged(cold, files.cache)
            const hot = await breakpointSession(t, dir, files, backend)
            check(hot.launch, on('the hot breakpoint session launches'))
            checkEq(
                hot.lines,
                cold.lines,
                on('both sessions verify the same line breakpoints'),
            )
            checkEq(
                hot.fn,
                cold.fn,
                on('both sessions verify the function breakpoint in the cached unit'),
            )
            check(
                cold.stops.some((s) => s.name === 'cache_origins_lib::twice'),
                on('the cold session stops in the cached unit on its function breakpoint'),
                cold.stops,
            )
            checkEq(
                hot.stops,
                cold.stops,
                on('the hot session stops at the same functions and lines as the cold one'),
            )
            checkEq(hot.stdout, cold.stdout, on('the two sessions print the same output'))
            checkEq(hot.exit, 0, on('the hot session exits cleanly'))
            check(
                sameCache(cacheAfterCold, files.cache),
                on('the hot session read the cache without writing it again'),
            )
        }

        // ---- a fault raised inside a cached function (the normal run's diagnostic) ------
        // The fault *position* is read here from the diagnostic the program prints without a
        // debugger, so this comparison is about the origin table and not about a debugger
        // exception stop; `dap_faults` covers the stop itself. A cold run and a hot run must
        // report the same file, line, column and text for the cached function.
        {
            const dir = t.dir()
            const files = copySources(dir)
            const cold = faultRun(dir, files, backend)
            check(cold.status === 1, on('the cold run of the faulting program fails'), cold)
            const cacheAfterCold = await checkCacheUnchanged(cold, files.cache)
            const faultLine = lineOf(files.lib, 'mark:div')
            check(
                cold.stdout.includes(`cache_origins_lib.cml:${faultLine}:`) ||
                    cold.stderr.includes(`cache_origins_lib.cml:${faultLine}:`),
                on('the cold fault diagnostic names the fault line in the cached unit'),
                `${cold.stdout}\n${cold.stderr}`,
            )
            const hot = faultRun(dir, files, backend)
            checkEq(hot.status, 1, on('the hot run of the faulting program fails'))
            checkEq(hot.stdout, cold.stdout, on('the hot run prints the same fault diagnostic as the cold one'))
            checkEq(hot.stderr, cold.stderr, on('the hot run writes the same diagnostics to stderr as the cold one'))
            check(
                sameCache(cacheAfterCold, files.cache),
                on('the hot fault run read the cache without writing it again'),
            )
        }
    }

    // ---- positioned GIR output, cold against hot ---------------------------------------
    {
        const dir = t.dir()
        const files = copySources(dir)
        const cold = girRun(dir, files)
        check(cold.status === 0, 'the cold std::gir run succeeds', cold.stderr)
        const cacheAfterCold = await checkCacheUnchanged(cold, files.cache)
        const hot = girRun(dir, files)
        check(hot.status === 0, 'the hot std::gir run succeeds', hot.stderr)
        check(cold.stdout.includes('cache_origins_lib.cml'), 'the cold std::gir output names the cached unit file')
        check(hot.stdout.includes('cache_origins_lib.cml'), 'the hot std::gir output names the cached unit file')
        const coldPositions = girPositions(cold.stdout)
        const hotPositions = girPositions(hot.stdout)
        check(coldPositions.length > 0, 'the cold std::gir output carries positioned nodes')
        checkEq(
            hotPositions,
            coldPositions,
            'the restored source positions and file identities are byte-identical, node for node',
        )
        checkEq(
            maskedGir(hot.stdout),
            maskedGir(cold.stdout),
            'apart from the process-local origin numbers, the cold and hot std::gir output are identical',
        )
        check(
            sameCache(cacheAfterCold, files.cache),
            'the hot std::gir run read the cache without writing it again',
        )
    }
})