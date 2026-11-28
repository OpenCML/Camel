// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Where a `camel-remote.ps1 -FetchFile <name> -FromThisRun` fetch landed. The command writes the
 * file under `test/results/fetched/<run>/<name>`, one directory per run, and prints that path. A
 * caller that does not keep the command's output finds its own run's file as the one written since
 * the command started: a seat or a measuring tree runs one command at a time, the copy is written on
 * this machine at the moment it arrives, and so its time is this machine's own clock.
 */

import fs from 'node:fs'
import path from 'node:path'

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
