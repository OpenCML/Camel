// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A process tool names the commit its own script comes from and refuses to run when that checkout is
 * behind `origin/integration` in a file the tools are made of (`scripts/lib/tool-self-version.mjs`).
 *
 * Each case builds a scratch repository: a first commit holding a tool script, then an
 * `origin/integration` one commit ahead of HEAD, with the second commit changing either a tool file or
 * only a file outside the tool directories. A driver script inside the scratch repository calls the
 * guard, so the checkout the tool comes from is the scratch one and the working directory is elsewhere.
 *
 * Usage: node test/tools/tool-self-version.test.mjs
 */

import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

const here = path.dirname(url.fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const moduleUrl = url.pathToFileURL(path.join(root, 'scripts', 'lib', 'tool-self-version.mjs')).href

const git = (cwd, ...args) => {
    const run = spawnSync('git', ['-C', cwd, '-c', 'user.name=t', '-c', 'user.email=t@t', ...args], { encoding: 'utf8' })
    assert.equal(run.status, 0, `git ${args.join(' ')}: ${run.stderr}`)
    return run.stdout.trim()
}

const driver = `import { guardToolVersion } from ${JSON.stringify(moduleUrl)}
import { fileURLToPath } from 'node:url'
guardToolVersion({ tool: 'demo', scriptPath: fileURLToPath(import.meta.url), argv: process.argv.slice(2), refuseCode: 2 })
process.stdout.write('demo: ran\\n')
`

/** A scratch checkout. `changed` is the path the commit ahead of HEAD changes; null means no origin ref. */
function scratch(changed) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tool-self-version-'))
    git(dir, 'init', '-q')
    fs.mkdirSync(path.join(dir, 'scripts'), { recursive: true })
    fs.writeFileSync(path.join(dir, 'scripts', 'demo.mjs'), driver)
    fs.writeFileSync(path.join(dir, 'README.txt'), 'one\n')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'first')
    const head = git(dir, 'rev-parse', 'HEAD')
    let origin = null
    if (changed) {
        fs.mkdirSync(path.dirname(path.join(dir, changed)), { recursive: true })
        fs.writeFileSync(path.join(dir, changed), 'two\n')
        git(dir, 'add', '-A')
        git(dir, 'commit', '-q', '-m', 'second')
        origin = git(dir, 'rev-parse', 'HEAD')
        git(dir, 'update-ref', 'refs/remotes/origin/integration', origin)
        git(dir, 'checkout', '-q', '--detach', head)
    }
    return { dir, head, origin }
}

function runDemo(dir, ...extra) {
    // The working directory is not the checkout: the tool's own path decides.
    return spawnSync(process.execPath, [path.join(dir, 'scripts', 'demo.mjs'), ...extra], { cwd: os.tmpdir(), encoding: 'utf8' })
}

let checks = 0
const dirs = []
try {
    // a tool file differs: refused, naming both shas, the count and the fix
    {
        const s = scratch('scripts/other-tool.mjs')
        dirs.push(s.dir)
        const done = runDemo(s.dir)
        assert.equal(done.status, 2, `a stale tool must exit 2:\n${done.stdout}${done.stderr}`)
        assert.ok(done.stderr.includes(`demo: tool version: ${s.head}`), 'the version line is printed before the refusal')
        assert.ok(done.stderr.includes(s.head) && done.stderr.includes(s.origin), 'the refusal names both commits')
        assert.ok(done.stderr.includes('1 tool file differ'), 'the refusal gives the number of tool files')
        assert.ok(done.stderr.includes('run the tool from a checkout at the integration tip'), 'the refusal names the fix')
        assert.ok(!done.stdout.includes('demo: ran'), 'the tool must not run')
        checks += 5

        // the override: proceeds with a loud warning
        const allowed = runDemo(s.dir, '--allow-stale-tool')
        assert.equal(allowed.status, 0, `the override must proceed:\n${allowed.stdout}${allowed.stderr}`)
        assert.ok(allowed.stderr.includes('WARNING: this tool is stale') && allowed.stderr.includes('--allow-stale-tool was given'), 'the override prints a warning')
        assert.ok(allowed.stdout.includes('demo: ran'), 'the tool runs under the override')
        checks += 3
    }
    // only a file outside the tool directories differs: proceeds, no warning
    {
        const s = scratch('docs/page.md')
        dirs.push(s.dir)
        const done = runDemo(s.dir)
        assert.equal(done.status, 0, `a non-tool difference must not refuse:\n${done.stdout}${done.stderr}`)
        assert.ok(done.stderr.includes(`tool version: ${s.head}`) && done.stdout.includes('demo: ran'))
        assert.ok(!/WARNING|warning/.test(done.stdout + done.stderr), 'no warning for a non-tool difference')
        checks += 3
    }
    // a tool directory other than scripts also counts
    {
        const s = scratch('internal/tools/x.ps1')
        dirs.push(s.dir)
        assert.equal(runDemo(s.dir).status, 2, 'a difference under internal/tools refuses')
        checks += 1
    }
    // the checkout's own commit adds a tool file while origin/integration moved elsewhere: proceeds;
    // origin/integration changing a tool file as well is refused, and only that file is counted
    for (const [changed, status] of [['docs/page.md', 0], ['scripts/other-tool.mjs', 2]]) {
        const s = scratch(changed)
        dirs.push(s.dir)
        fs.mkdirSync(path.join(s.dir, 'test', 'tools'), { recursive: true })
        fs.writeFileSync(path.join(s.dir, 'test', 'tools', 'own.mjs'), 'own\n')
        git(s.dir, 'add', '-A')
        git(s.dir, 'commit', '-q', '-m', 'own work')
        const done = runDemo(s.dir)
        assert.equal(done.status, status, `own tool file, origin changed ${changed}:\n${done.stdout}${done.stderr}`)
        if (status === 2) assert.ok(done.stderr.includes('1 tool file differ'), 'only the file the checkout lacks is counted')
        checks += 1
    }
    // a batch's own steps compare with the tip it started from, whatever landed since
    {
        const s = scratch('scripts/late.mjs')
        dirs.push(s.dir)
        const before = process.env.CAMEL_TOOLS_AS_OF
        process.env.CAMEL_TOOLS_AS_OF = s.head
        assert.equal(runDemo(s.dir).status, 0, 'a tool that landed after the start does not stop the batch')
        process.env.CAMEL_TOOLS_AS_OF = '0'.repeat(40)
        assert.equal(runDemo(s.dir).status, 2, 'a commit integration does not hold is not believed')
        if (before === undefined) delete process.env.CAMEL_TOOLS_AS_OF
        else process.env.CAMEL_TOOLS_AS_OF = before
        checks += 2
    }
    // no origin/integration: warns and proceeds
    {
        const s = scratch(null)
        dirs.push(s.dir)
        const done = runDemo(s.dir)
        assert.equal(done.status, 0)
        assert.ok(done.stderr.includes('warning: this checkout has no origin/integration'), 'a missing origin ref is warned about')
        assert.ok(done.stdout.includes('demo: ran'))
        checks += 3
    }
    // not a git checkout: warns and proceeds
    {
        const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tool-self-version-nogit-'))
        dirs.push(dir)
        fs.mkdirSync(path.join(dir, 'scripts'))
        fs.writeFileSync(path.join(dir, 'scripts', 'demo.mjs'), driver)
        const done = runDemo(dir)
        assert.equal(done.status, 0, `${done.stdout}${done.stderr}`)
        assert.ok(done.stderr.includes('not run from a git checkout'), 'a non-checkout is warned about')
        checks += 2
    }
    // the copy a behind checkout is handed holds the tools alone: what it runs must load from there
    {
        const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'tool-self-version-copy-'))
        dirs.push(dir)
        fs.cpSync(path.join(root, 'scripts'), path.join(dir, 'scripts'), { recursive: true })
        fs.copyFileSync(path.join(root, 'package.json'), path.join(dir, 'package.json'))
        const load = `await import(${JSON.stringify(url.pathToFileURL(path.join(dir, 'scripts', 'common.js')).href)})`
        const done = spawnSync(process.execPath, ['--input-type=module', '-e', load], { encoding: 'utf8', cwd: dir })
        assert.equal(done.status, 0, `scripts/common.js does not load from a copy of the tools: ${done.stderr}`)
        checks += 1
    }
    // wiring: each node tool calls the guard before it reads its arguments, and declares the flag
    for (const name of ['merge-batch', 'promote']) {
        const text = fs.readFileSync(path.join(root, 'scripts', `${name}.mjs`), 'utf8')
        const guard = text.indexOf(`guardToolVersion({ tool: '${name}'`)
        assert.notEqual(guard, -1, `${name} does not call the guard`)
        assert.ok(text.indexOf('ALLOW_STALE_TOOL_FLAG') < guard, `${name} does not take the override flag`)
        checks += 2
    }
    {
        const text = fs.readFileSync(path.join(root, 'scripts', 'merge-batch.mjs'), 'utf8')
        assert.ok(text.indexOf('guardToolVersion({') < text.indexOf('parseArgs(process.argv.slice(2))', text.indexOf('function main()')), 'merge-batch guards before parsing')
        checks += 1
    }
} finally {
    for (const dir of dirs) fs.rmSync(dir, { recursive: true, force: true })
}
console.log(`tool-self-version: ${checks} checks passed`)
