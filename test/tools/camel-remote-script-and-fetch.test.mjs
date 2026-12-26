// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Three faults in `internal/tools/camel-remote.ps1` that no run on a build host announces.
 *
 * 1. The run script the tool writes for the host is a PowerShell here-string, and every line in it
 *    is expanded: a backtick followed by a letter is an escape even inside a comment, and so is a
 *    `$` that starts a variable. A comment that quoted `nproc` in backticks carried a line break
 *    into the script, and the host read the rest of the comment as the command `proc` -- a command
 *    nobody wrote, in the middle of a real run (`proc: command not found`). A comment is a byte: it
 *    has to arrive as the one line it was written as, whatever it quotes.
 *
 *    Measured by expanding the here-string the way PowerShell does, line by line, and comparing the
 *    result with the line that was written: a character rule cannot see every way a line can change,
 *    and the rules it can see are the ones that made the doubled backticks look wrong. A synthetic
 *    comment quoting `$(nproc)`, `${...}` and `$(...)` is expanded too, so the four shapes this bug
 *    is about are held down by a case and not by the absence of any.
 *
 *    Code lines keep the character rules: there a backtick escape is deliberate, and an unescaped
 *    `$` followed by a digit is a PowerShell variable that does not exist and arrives as nothing.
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
import { spawnSync } from '../../scripts/lib/child-process.mjs'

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
const body = source.slice(from, close)
const bodyLines = body.split('\n')
const isComment = (line) => line.trimStart().startsWith('#')

// 0. the machine's name: the host prints it, the workstation side reads exactly that line
{
    assert.ok(body.includes('echo "HOST_NAME=`$host_name"'), 'the run script does not print the host name')
    const handler = /if \(\$cleanLine -match '(\^HOST_NAME=[^']+)'\) \{\n\s+\$run\.hostName = \$Matches\[1\]/.exec(source)
    assert.ok(handler, 'camel-remote.ps1 has no handler that keeps the host name in the run row')
    const pattern = new RegExp(handler[1])
    assert.equal(pattern.exec('HOST_NAME=build-host-7')?.[1], 'build-host-7', 'the handler does not read the name off a real line')
    assert.equal(pattern.exec('HOST_NAME='), null, 'an empty name is read as a name')
    assert.equal(pattern.exec('HOST_NAMES=x'), null, 'another key is read as the name')
    console.log('camel-remote host name: the run script prints it and the handler reads it (3 checks)')
}

// 1a. code lines: the character rules apply where an escape is how the generator is written
const bad = []
bodyLines.forEach((line, i) => {
    if (isComment(line)) return
    // `x with x one of the letters PowerShell gives a meaning (null, alert, backspace, escape,
    // form feed, line feed, carriage return, tab, vertical tab, unicode)
    if (/`[0abefnrtvu]/.test(line)) bad.push(`${firstLine + i}: special escape: ${line.trim().slice(0, 90)}`)
    // an unescaped $0..$9 is a PowerShell variable that does not exist: it arrives as nothing
    if (/(?<!`)\$[0-9]/.test(line)) bad.push(`${firstLine + i}: unescaped digit variable: ${line.trim().slice(0, 90)}`)
})
assert.deepEqual(bad, [], `the run script here-string carries PowerShell escapes the host will not read as written:\n${bad.join('\n')}`)

// 1b. comment lines are bytes: what the generator expands must be the line that was written, as it
// was written. Every character PowerShell would read in it is escaped in the here-string, so the
// comparison is with the source line itself and not with a re-escaped copy of it.
const commentLines = bodyLines.filter(isComment).map((line, i) => ({ line, at: firstLine + bodyLines.indexOf(line, i) }))
// The four shapes this bug is about, as a comment would have to write them to arrive whole.
const syntheticLiteral =
    '# the width is $(nproc) and ${CAMEL_JOBS:-x} and $(( 1 + 2 )) -- `run the command` here'
const escapeForHereString = (line) => line.replaceAll('`', '``').replaceAll('$', '`$')
// the inverse of the escaping, left to right: a doubled backtick is one backtick, an escaped dollar
// is a dollar, and every other character stands for itself
const unescape = (line) => line.replace(/``|`\$/g, (m) => (m === '``' ? '`' : '$'))

const ps = ['powershell', 'pwsh']
    .map((exe) => ({ exe, probe: spawnSync(exe, ['-NoProfile', '-Command', 'exit 0'], { encoding: 'utf8' }) }))
    .find((c) => c.probe.status === 0)

let expansionChecked = 0
if (!ps) {
    console.log('camel-remote script: escapes checked; the comment expansion needs PowerShell (skipped)')
} else {
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-comment-'))
    try {
        const items = [...commentLines.map((c) => c.line), escapeForHereString(syntheticLiteral)]
        // One here-string per line, expanded by PowerShell exactly as the run script's own is: an
        // item that comes back as two lines, or as one different line, is the fault.
        const out = path.join(work, 'expanded.txt').replaceAll('\\', '/')
        const cut = '@@@CUT@@@'
        const probe = [
            `[System.IO.File]::WriteAllText('${out}', '', (New-Object System.Text.UTF8Encoding($false)))`,
            '$enc = New-Object System.Text.UTF8Encoding($false)',
            ...items.flatMap((item) => [
                '$s = @"',
                item,
                '"@',
                `[System.IO.File]::AppendAllText('${out}', $s + '${cut}' + [char]10, $enc)`,
            ]),
        ]
        const probeFile = path.join(work, 'probe.ps1')
        // Windows PowerShell reads a file without a mark in the machine's own code page.
        fs.writeFileSync(probeFile, `\uFEFF${probe.join('\n')}\n`)
        const done = spawnSync(ps.exe, ['-NoProfile', '-File', probeFile], { encoding: 'utf8' })
        assert.equal(done.status, 0, `the comment expansion probe failed:\n${done.stderr}`)
        const parts = fs.readFileSync(out, 'utf8').split(`${cut}\n`)
        assert.equal(parts.length, items.length + 1, `the probe wrote ${parts.length - 1} line(s) for ${items.length}`)
        const expanded = parts.slice(0, -1)
        const split = []
        const changed = []
        commentLines.forEach((c, i) => {
            const got = expanded[i]
            if (got.includes('\n')) split.push(`${c.at}: one comment line came back as ${got.split('\n').length}: '${c.line.trim().slice(0, 70)}'`)
            else if (got !== unescape(c.line)) changed.push(`${c.at}: written '${c.line.trim().slice(0, 80)}' but the run script would carry '${got.trim().slice(0, 80)}'`)
        })
        assert.deepEqual(split, [], `a comment line was split by an escape the host reads as a line break:\n${split.join('\n')}`)
        assert.deepEqual(changed, [], `a comment does not arrive as the line it was written as:\n${changed.join('\n')}`)
        const synthetic = expanded[expanded.length - 1]
        assert.equal(
            synthetic,
            syntheticLiteral,
            'a comment quoting $(nproc), ${...} and $(...) did not arrive whole: it is an escape the host reads as something else',
        )
        expansionChecked = commentLines.length + 1
    } finally {
        fs.rmSync(work, { recursive: true, force: true })
    }
}

// 2a. the tree name is assigned once, and no loop reuses it as its variable
const assigns = [...source.matchAll(/^\s*\$name\s*=(?!=)/gm)].length
const loops = [...source.matchAll(/foreach\s*\(\s*\$name\s+in\b/g)].length
assert.equal(loops, 0, 'a foreach uses $name as its loop variable, which changes the tree a later fetch reads')
assert.equal(assigns, 1, `$name is assigned ${assigns} times; the tree name is set once, from the path`)

// 2b. the run-directory query reads standard output only, even under $ErrorActionPreference = 'Stop'
if (!ps || process.platform !== 'win32') {
    console.log(
        `camel-remote script and fetch: escapes and name checked, ${expansionChecked} comment line(s) expanded; the ssh stand-in case needs Windows PowerShell (skipped)`,
    )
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
    console.log(
        `camel-remote script and fetch: no stray escapes in run.sh, ${expansionChecked} comment line(s) expanded, $name set once, host query ignores stderr (4 checks)`,
    )
}