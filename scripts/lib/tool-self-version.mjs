// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Which version of itself a process tool is running.
 *
 * A tool run by a relative path from an old checkout runs that checkout's code, silently: fixes made
 * since never take effect, and the run's decisions are made by rules the repository no longer holds.
 * So a tool compares the commit its own script file comes from -- the HEAD of the checkout that
 * contains the script, found from the script's path and not from the working directory -- with
 * `origin/integration` as that checkout last fetched it.
 *
 * The rule (the same text is in `internal/tools/camel-remote.ps1`):
 *
 *   - The checkout is behind when `origin/integration` is not an ancestor of its HEAD.
 *   - A behind checkout is refused when it lacks a change `origin/integration` made to the tools: a
 *     file under `scripts`, `internal/tools` or `test/tools` that `origin/integration` changed since
 *     the two parted, and whose content still differs. A tool file only the checkout's own commits
 *     changed is not counted: that is the work being built, not an old tool. The refusal names the
 *     tool's HEAD, the `origin/integration` commit, the number of files it lacks and the fix.
 *   - Every run prints one line naming the tool's own HEAD.
 *   - The override flag lets a deliberate run proceed; it prints a warning.
 *   - A batch judges its tools once, when it starts: it names integration's tip of that moment in
 *     `CAMEL_TOOLS_AS_OF`, and the steps it runs compare with that commit. Tools that land while it
 *     builds are for the next batch, not a reason to throw this one away.
 *   - A checkout with no `origin/integration`, or that is not a git checkout, gets a warning and runs.
 */

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from './child-process.mjs'

export const ALLOW_STALE_TOOL_FLAG = '--allow-stale-tool'

/** The variable that names the commit a batch judged its tools against. */
export const TOOLS_AS_OF = 'CAMEL_TOOLS_AS_OF'

/** The directories the tools are made of. */
export const TOOL_PATHS = ['scripts', 'internal/tools', 'test/tools']

/** The refusal sentence; `flag` is the override's spelling in the tool's own language. */
export function staleToolMessage(head, origin, count, flag) {
    return (
        `this tool is stale: its checkout is at ${head} and origin/integration is ${origin}, ` +
        `${count} tool file${count === 1 ? '' : 's'} differ (${TOOL_PATHS.join(', ')}); ` +
        `run the tool from a checkout at the integration tip (override on purpose with ${flag})`
    )
}

function git(dir, args) {
    const run = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 })
    return { code: run.status, out: (run.stdout || '').trim() }
}

/**
 * Read the tool's own version.
 *
 * @param {object} options
 * @param {string} options.scriptPath - the absolute path of the tool's script file
 * @param {boolean} [options.allow] - the override flag was given
 * @returns {{ ok: boolean, lines: string[], refusal: string|null }} `lines` are printed in order,
 *   `refusal` is the one message of a refusal (then `ok` is false).
 */
export function readToolVersion({ scriptPath, allow = false }) {
    const dir = path.dirname(fs.realpathSync(scriptPath))
    const lines = []
    const head = git(dir, ['rev-parse', 'HEAD'])
    if (head.code !== 0 || !head.out) {
        lines.push('warning: the tool is not run from a git checkout, so its version cannot be compared with origin/integration')
        return { ok: true, lines, refusal: null }
    }
    const root = git(dir, ['rev-parse', '--show-toplevel']).out || dir
    lines.push(`tool version: ${head.out}`)
    const origin = git(root, ['rev-parse', '--verify', '--quiet', 'refs/remotes/origin/integration^{commit}'])
    if (origin.code !== 0 || !origin.out) {
        lines.push('warning: this checkout has no origin/integration, so the tool version is not compared with it')
        return { ok: true, lines, refusal: null }
    }
    const asOf = process.env[TOOLS_AS_OF] ?? ''
    if (/^[0-9a-f]{40}$/.test(asOf) && git(root, ['merge-base', '--is-ancestor', asOf, origin.out]).code === 0) origin.out = asOf
    if (git(root, ['merge-base', '--is-ancestor', origin.out, head.out]).code === 0) {
        return { ok: true, lines, refusal: null }
    }
    const diff = git(root, ['diff', '--name-only', head.out, origin.out, '--', ...TOOL_PATHS])
    if (diff.code !== 0) {
        lines.push('warning: the tool files could not be compared with origin/integration')
        return { ok: true, lines, refusal: null }
    }
    const since = git(root, ['diff', '--name-only', `${head.out}...${origin.out}`, '--', ...TOOL_PATHS])
    if (since.code !== 0) {
        lines.push('warning: the tool files could not be compared with origin/integration')
        return { ok: true, lines, refusal: null }
    }
    const differing = new Set(diff.out.split('\n'))
    const count = since.out.split('\n').filter((name) => name && differing.has(name)).length
    if (count === 0) return { ok: true, lines, refusal: null }
    const message = staleToolMessage(head.out, origin.out, count, ALLOW_STALE_TOOL_FLAG)
    if (allow) {
        lines.push(`WARNING: ${message}; ${ALLOW_STALE_TOOL_FLAG} was given, so this stale version runs`)
        return { ok: true, lines, refusal: null }
    }
    return { ok: false, lines, refusal: message }
}

/**
 * Print the version line (to `stream`, stderr by default) and refuse (exit with `refuseCode`) a stale
 * tool. Called first, before anything is read or changed.
 */
export function guardToolVersion({ tool, scriptPath, argv, refuseCode, stream = process.stderr, quiet = false }) {
    const result = readToolVersion({ scriptPath, allow: argv.includes(ALLOW_STALE_TOOL_FLAG) })
    // `quiet` is for a command whose output a program reads (a status record): a stale run is still refused or warned about,
    // but the plain version line is not printed.
    for (const line of result.lines) if (!quiet || line.startsWith('WARNING')) stream.write(`${tool}: ${line}\n`)
    if (!result.ok) {
        process.stderr.write(`${tool}: ${result.refusal}\n`)
        process.exit(refuseCode)
    }
}
