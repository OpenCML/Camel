// The module cache of camel-ls: off by default and never written beside the user's source;
// --cache-dir names the root, --no-cache keeps the cache off, and the compiler child that
// camel/graph starts receives the same switches.

import { LspClient, check, checkEq, REPO_ROOT } from '../../../tools/lsp/client.mjs'
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

const LIB = `export func twice(x: int) => int {
    return x + x
}
`

const MAIN = `import { twice } from lib

func main() sync {
    println(twice(2))
    return 0
}
`

let checks = 0
let failures = 0

function assert(cond, what, detail) {
    checks++
    if (!check(cond, what, detail)) {
        failures++
    }
    return cond
}

function assertEq(actual, expected, what) {
    checks++
    if (!checkEq(actual, expected, what)) {
        failures++
    }
}

async function withClient(options, body) {
    const ls = new LspClient(options)
    let crashed = null
    try {
        ls.initializeResult = await ls.initialize()
        await body(ls)
    } catch (e) {
        crashed = e
    }
    const { code, signal } = await ls.shutdown()
    if (crashed) {
        assert(false, 'the test threw', crashed.stack || String(crashed))
        console.log(`server stderr:\n${ls.stderr}`)
    }
    assert(code === 0, 'the server exits with 0 after shutdown/exit', `code ${code}, signal ${signal}`)
}

async function analysisAndGraph(ls, label) {
    ls.writeFile('lib.cml', LIB)
    ls.writeFile('main.cml', MAIN)
    const uri = ls.open('main.cml', MAIN)
    const report = await ls.request('textDocument/diagnostic', { textDocument: { uri } })
    assertEq(report.items, [], `${label}: the program has no diagnostics`)
    const g = await ls.request('camel/graph', {
        textDocument: { uri },
        position: { line: 0, character: 0 },
    })
    assert(
        typeof g.text === 'string' && g.text.includes('digraph') && g.text.includes('label="main"'),
        `${label}: camel/graph returns the whole program`,
        typeof g.text === 'string' ? g.text.slice(0, 300) : g,
    )
    assert(!fs.existsSync(path.join(ls.dir(), '__cmc__')), `${label}: no __cmc__ beside the source`)
}

// No cache switch: the server has no cache root and writes no cache anywhere.
await withClient({ cache: 'default' }, async (ls) => {
    await analysisAndGraph(ls, 'default')
})

// A root is named: containers go there, never beside the source.
const cacheRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-ls-cache-'))
try {
    await withClient({ args: ['--cache-dir', cacheRoot] }, async (ls) => {
        await analysisAndGraph(ls, '--cache-dir')
        const containers = fs.readdirSync(cacheRoot).filter((name) => name.endsWith('.cmc'))
        assert(containers.length > 0, '--cache-dir: the root holds compiled containers', containers)
    })
} finally {
    fs.rmSync(cacheRoot, { recursive: true, force: true })
}

// --no-cache writes no cache beside the source.
await withClient({ args: ['--no-cache'] }, async (ls) => {
    await analysisAndGraph(ls, '--no-cache')
})

// --no-cache wins over --cache-dir and leaves the named root untouched.
const unusedRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-ls-unused-cache-'))
try {
    await withClient({ args: ['--no-cache', '--cache-dir', unusedRoot] }, async (ls) => {
        await analysisAndGraph(ls, '--no-cache with --cache-dir')
        assertEq(fs.readdirSync(unusedRoot), [], '--no-cache leaves the named root untouched')
    })
} finally {
    fs.rmSync(unusedRoot, { recursive: true, force: true })
}

// A --cache-dir that names a file is a startup error that names the switch.
const badRoot = path.join(os.tmpdir(), `camel-ls-cache-file-${process.pid}`)
fs.writeFileSync(badRoot, 'not a directory\n')
try {
    const exe = process.platform === 'win32' ? 'camel-ls.exe' : 'camel-ls'
    const home = process.env.CAMEL_HOME || path.join(REPO_ROOT, 'out', 'latest')
    const result = spawnSync(path.join(home, 'bin', exe), ['--cache-dir', badRoot], {
        encoding: 'utf8',
        input: '',
        timeout: 20000,
        env: process.env,
    })
    assertEq(result.status, 1, '--cache-dir naming a file exits 1')
    assert(
        (result.stderr || '').includes('--cache-dir'),
        'the startup error names --cache-dir',
        result.stderr,
    )
} finally {
    fs.rmSync(badRoot, { force: true })
}

if (failures > 0) {
    console.log(`${failures} of ${checks} checks failed`)
    process.exit(1)
}
console.log(`ok ${checks} checks`)
process.exit(0)
