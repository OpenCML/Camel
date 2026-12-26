// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The generated run script reports how long the build took, and it reads that from a timestamp
 * taken when the build starts. The line that used the timestamp outlived the line that set it:
 * the script ran the whole build and then died on its own report with `build_started_ns: unbound
 * variable`, so every run through the gate failed after a build that had succeeded -- and a merge
 * seat reads that as "the integration tip itself does not build".
 *
 * Static reading cannot see this: the text is a bash script that PowerShell writes out and bash
 * executes on another host, and the two halves of it live in different places. So this case takes
 * the build section out of `internal/tools/camel-remote.ps1`, undoes the escaping the here-string
 * puts on it, and runs it with bash under `set -u` -- no compiler, the launch replaced by a stub --
 * once on the path where the build runs and once on the path where the build is reused and the
 * section is skipped. Any read of an unset name is red in both.
 *
 * Usage: node test/tools/camel-remote-build-clock.test.mjs
 */

import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { gitBash } from '../../scripts/lib/git-bash.mjs'

const here = path.dirname(url.fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..')
const source = path.join(root, 'internal', 'tools', 'camel-remote.ps1')

/** The here-string that becomes `run.sh` on the host, with its PowerShell escaping undone. */
function generatedScript() {
    const text = fs.readFileSync(source, 'utf8')
    const open = text.indexOf('$remoteScript = @"')
    assert.notEqual(open, -1, 'the run script here-string is not in internal/tools/camel-remote.ps1')
    const from = text.indexOf('\n', open) + 1
    const close = text.indexOf('\n"@', from)
    assert.notEqual(close, -1, 'the run script here-string is not closed')
    return text
        .slice(from, close)
        .replace(/\r\n/g, '\n')
        .replace(/`\$/g, '$')
        .replace(/`"/g, '"')
        // The one setting the section takes from the tool's configuration, as the tool would write it.
        .replaceAll('$($cfg.hostWorkRoot)', 'camel-work')
}

/** The build's own section: the clock, the watcher, the report. Runs to the line that echoes BUILD_EXIT. */
function buildSection(script) {
    const start = script.indexOf('build_started_s=')
    assert.notEqual(start, -1, 'the build section is not in the generated script')
    const end = script.indexOf('echo "BUILD_EXIT=', start)
    assert.notEqual(end, -1, 'the build section has no report after it')
    return script.slice(start, script.indexOf('\n', end) + 1)
}

/**
 * The build launches `$buildCmd` under `setsid`; a stub that only prints the step line keeps the
 * watcher's own logic in play (it reads `[k/n]` and the process's CPU) without a compiler.
 */
function stubLaunch(section) {
    return section.replace(/CMAKE_BUILD_PARALLEL_LEVEL=.*?\n\s*build_pid=\$!/s, () => {
        return [
            'build_ask=1',
            'build_width=1',
            'buildCmd="echo \'[1/1] stubbed\'"',
            'setsid sh -c "$buildCmd" > "$build_progress" 2>&1 &',
            'build_pid=$!',
        ].join('\n')
    })
}

function runUnderStrictShell(section, name) {
    const preamble = [
        'set -u',
        'R=' + JSON.stringify(root.replace(/\\/g, '/')),
        'name=clock-test',
        'verifyTag=latest',
        'code=0',
        // The locks and the kept copies are the slot tool's own subject; here it answers yes.
        'install_lock_tool=/dev/null',
        'retain_key=clock-test',
        'stage_end() { :; }',
    ].join('\n')
    // On stdin: a Windows path handed to bash arrives as `D:Temp...`, and the section has no file
    // to be read from anyway -- on the host it is a script bash is given whole.
    const done = spawnSync(gitBash(), ['-s'], {
        input: `${preamble}\n${section}\necho "SECTION_DONE"\n`,
        encoding: 'utf8',
        timeout: 120000,
    })
    return { status: done.status, stdout: done.stdout ?? '', stderr: done.stderr ?? '', name }
}

const script = generatedScript()
const section = buildSection(script)
const stubbed = stubLaunch(section)
assert.ok(stubbed !== section, 'the build launch was not found in the build section')

// 1. the path where the build runs: the clock is taken, the report reads it, the section ends clean
const ran = runUnderStrictShell(stubbed, 'build ran')
assert.equal(
    ran.status,
    0,
    `the build section failed under set -u when the build ran (exit ${ran.status}):\n${ran.stderr}`,
)
assert.match(ran.stdout, /^BUILD_EXIT=/m, 'the build section printed no exit line')
assert.match(ran.stdout, /^SECTION_DONE$/m, 'the build section did not run to its end')
assert.doesNotMatch(ran.stderr, /unbound variable/, 'the build section read an unset name')

// 2. the path where the build is reused: the section is skipped and only the report runs -- the
//    shape that died when the clock was set inside the branch that builds
const reused = runUnderStrictShell(
    [
        '# the build is reused: nothing in the branch that builds ran, the report still runs',
        'build_progress=$(mktemp)',
        'build_started_s=$(date +%s)',
        section.slice(section.indexOf('build_errors=\'\'')),
    ].join('\n'),
    'build reused',
)
assert.equal(
    reused.status,
    0,
    `the build section failed under set -u when the build was reused (exit ${reused.status}):\n${reused.stderr}`,
)
assert.match(reused.stdout, /^BUILD_SECONDS=/m, 'the reused path printed no build seconds')
assert.doesNotMatch(reused.stderr, /unbound variable/, 'the reused path read an unset name')

console.log('camel-remote build clock: the build section runs under set -u, built and reused (2 paths)')