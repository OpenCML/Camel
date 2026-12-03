// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Two faults in `internal/tools/camel-remote.ps1` that no run on a build host announces.
 *
 * 1. The run script the tool writes for the host is a PowerShell here-string. In it a backtick
 *    followed by a letter is an escape, comments included: a comment that quoted a command in
 *    backticks as `no longer red` carried a line break into the script, and the host read the
 *    rest of the comment as the command `o`. The script then failed on a line nobody wrote.
 *    A case reads the here-string and refuses every such escape, and every unescaped `$` followed
 *    by a digit (which expands to nothing), wherever it stands.
 *
 * 2. `-FetchFile <f> -FromThisRun` reads the directory this run wrote, so everything it needs --
 *    the tree name and the run name -- has to be the one the run used. The tree name is `$name`,
 *    set once from the path; a loop that reused it as its variable changed where the fetch looked.
 *    And the answer to "which directory" is what the host prints, not what its ssh client says
 *    about the connection: a warning on standard error must not turn an existing directory into
 *    "the host has no run directory". Both are read here: `$name` is assigned once, and the query
 *    runs against a stand-in ssh that warns on standard error.
 *
 * Usage: node test/tools/camel-remote-script-and-fetch.test.mjs
 */

import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from 'node:child_process'

const here = path.dirname(url.fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const toolDir = path.join(root, 'internal', 'tools')
const source = fs.readFileSync(path.join(toolDir, 'camel-remote.ps1'), 'utf8').replace(/\r\n/g, '\n')

// 1. the here-string that becomes run.sh
const open = source.indexOf('$remoteScript = @"')
assert.notEqual(open, -1, 'the run script here-string is not in camel-remote.ps1')
const from = source.indexOf('\n', open) + 1
const close = source.indexOf('\n"@', from)
assert.notEqual(close, -1, 'the run script here-string is not closed')
const firstLine = source.slice(0, from).split('\n').length
const bad = []
source
    .slice(from, close)
    .split('\n')
    .forEach((line, i) => {
        // `x with x one of the letters PowerShell gives a meaning (null, alert, backspace, escape,
        // form feed, line feed, carriage return, tab, vertical tab, unicode)
        if (/`[0abefnrtvu]/.test(line)) bad.push(`${firstLine + i}: special escape: ${line.trim().slice(0, 90)}`)
        // an unescaped $0..$9 is a PowerShell variable that does not exist: it arrives as nothing
        if (/(?<!`)\$[0-9]/.test(line)) bad.push(`${firstLine + i}: unescaped digit variable: ${line.trim().slice(0, 90)}`)
    })
assert.deepEqual(bad, [], `the run script here-string carries PowerShell escapes the host will not read as written:\n${bad.join('\n')}`)

// 2a. the tree name is assigned once, and no loop reuses it as its variable
const assigns = [...source.matchAll(/^\s*\$name\s*=(?!=)/gm)].length
const loops = [...source.matchAll(/foreach\s*\(\s*\$name\s+in\b/g)].length
assert.equal(loops, 0, 'a foreach uses $name as its loop variable, which changes the tree a later fetch reads')
assert.equal(assigns, 1, `$name is assigned ${assigns} times; the tree name is set once, from the path`)

// 2b. the run-directory query reads standard output only, even under $ErrorActionPreference = 'Stop'
const ps = ['powershell', 'pwsh']
    .map((exe) => ({ exe, probe: spawnSync(exe, ['-NoProfile', '-Command', 'exit 0'], { encoding: 'utf8' }) }))
    .find((c) => c.probe.status === 0)
if (!ps || process.platform !== 'win32') {
    console.log('camel-remote script and fetch: escapes and name checked; the ssh stand-in case needs Windows PowerShell (skipped)')
} else {
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-fetch-'))
    try {
        const fake = path.join(work, 'fake-ssh.cmd')
        const dir = '/home/u/camel-work/lane/test/results/log/20260101_000000_1_abcd'
        fs.writeFileSync(
            fake,
            ['@echo off', 'echo ** WARNING: connection is not using a post-quantum key exchange 1>&2', `echo ${dir}`, ''].join('\r\n'),
        )
        const script = [
            "$ErrorActionPreference = 'Stop'",
            `. '${path.join(toolDir, 'camel-remote-fetch.ps1')}'`,
            `Invoke-CamelHostQuery -SshExe '${fake}' -SshHost fake -Command (New-CamelRunDirCommand -LogRootOnHost '$HOME/camel-work/lane/test/results/log' -Run '20260101_000000_1_abcd')`,
        ].join('\n')
        const done = spawnSync(ps.exe, ['-NoProfile', '-Command', script], { encoding: 'utf8' })
        assert.equal(done.status, 0, `the query failed under Stop with a warning on stderr:\n${done.stderr}`)
        assert.equal(done.stdout.trim(), dir, 'the query did not return exactly what the host printed')
    } finally {
        fs.rmSync(work, { recursive: true, force: true })
    }
    console.log('camel-remote script and fetch: no stray escapes in run.sh, $name set once, host query ignores stderr (3 checks)')
}
