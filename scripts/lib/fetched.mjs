// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Where a `camel-remote.ps1 -FetchFile <name> -FromThisRun` fetch landed. The command writes the
 * file under `test/results/fetched/<run>/<name>`, one directory per run, and prints that path. A
 * caller that does not keep the command's output finds its own run's file as the one written since
 * the command started: a seat or a measuring tree runs one command at a time, the copy is written on
 * this machine at the moment it arrives, and so its time is this machine's own clock.
 *
 * A caller that *can* name its run does not use the clock: `runNameOfLog` reads the name the run
 * printed (`[camel-remote] run name: <run>`) and `summaryOfRun` names that run's file directly. The
 * write-time rule below is the fallback for a command that names no run, and a caller that falls
 * back says so, because "the newest file" is a different statement from "this run's file".
 */

import fs from 'node:fs'
import path from 'node:path'

/**
 * The run a run's log names: the last `[camel-remote] run name: <run>` line it printed, or null.
 *
 * `camel-remote.ps1` prints it before the plan and hands the same name to the runner
 * (`CAMEL_TEST_RUN_NAME`), so a log that carries it names the run the plan wrote into. The last
 * match is taken because a worker log can hold more than one stage's output; a name is plain
 * (letters, digits, dot, dash, underscore) and can only be one directory under the fetched root.
 *
 * @param {string} text - the log the command wrote (the worker log)
 * @returns {string|null} the run's name, or null when the log names none
 */
export function runNameOfLog(text) {
    let found = null
    for (const line of String(text ?? '').split('\n')) {
        const match = /\[camel-remote\] run name: ([A-Za-z0-9][A-Za-z0-9._-]*)\s*$/.exec(line)
        if (match) found = match[1]
    }
    return found
}

/**
 * The machine a run says it ran on: the last `HOST_NAME=<name>` line its log carries, or null.
 *
 * The build host prints its own `hostname` once, at the start of the run, and `camel-remote.ps1`
 * echoes the line and repeats the name in its closing `result:` line, the one line a `> file`
 * redirect keeps. The name is only what the host said: a log without either line has no name, and
 * the answer is null rather than a guess from the settings or the way the host was reached.
 *
 * @param {string} text - the log the command wrote (the worker log)
 * @returns {string|null} the host's name, or null when the log carries none
 */
export function hostNameOfLog(text) {
    let found = null
    for (const line of String(text ?? '').split('\n')) {
        const match =
            /^HOST_NAME=(\S+)\s*$/.exec(line) ??
            /^\[camel-remote\] result: run \S+ exit \S+; host (?!not reported;)(\S+);/.exec(line)
        if (match) found = match[1]
    }
    return found
}

/**
 * The summary a named run fetched into a tree, or null when that run left none.
 *
 * The path is the run's own directory, never another one: a run directory that is not there is
 * reported by the caller as "this run's reading was not sent back" and is not replaced by any other
 * run's file -- a later, shorter run in the same checkout is exactly what made the newest-file rule
 * wrong.
 *
 * @param {string} tree - the checkout the fetch landed in
 * @param {string} run - the run's name, as `runNameOfLog` read it
 * @returns {string|null} the run's summary path, or null
 */
export function summaryOfRun(tree, run) {
    if (!run) return null
    const file = path.join(tree, 'test', 'results', 'fetched', run, 'summary.json')
    return fs.existsSync(file) ? file : null
}

/**
 * @param {string} tree - the checkout the command ran in
 * @param {string} name - the fetched file's path inside the run (`summary.json`)
 * @param {number} startedMs - when the command started, from Date.now()
 * @returns {string|null} the file this command fetched, or null when it fetched none
 */
export function fetchedSince(tree, name, startedMs) {
    const root = path.join(tree, 'test', 'results', 'fetched')
    let entries = []
    try {
        entries = fs.readdirSync(root, { withFileTypes: true })
    } catch {
        return null
    }
    let newest = null
    for (const entry of entries) {
        if (!entry.isDirectory()) continue
        const file = path.join(root, entry.name, name)
        let stat
        try {
            stat = fs.statSync(file)
        } catch {
            continue
        }
        if (stat.mtimeMs < startedMs) continue
        if (!newest || stat.mtimeMs > newest.mtimeMs) newest = { file, mtimeMs: stat.mtimeMs }
    }
    return newest ? newest.file : null
}
