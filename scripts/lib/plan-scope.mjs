// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The variables a test entry's `args` are written in, for a script that spells out the command an
// entry launches. The runner is the one place that expands them (`expandArgs`); this file only builds
// the scope it expands against, from the one file that holds the values (`test/vars.toml`), so a
// script cannot grow a table of its own that says `${backend}` is one pass here and another there.
//
// `${backend}` is the pass list `run_<backend>` of vars.toml. Which backend a script means when the
// entry does not say is `default_backend` in the same file: the back end `std::run` takes when no
// pass is written.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { parseTomlFile } from '../../test/tools/toml-lite.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')

let cached = null

/** The values of test/vars.toml. A file that is not there is an error, never an empty scope. */
export function readVars(root = ROOT) {
    const file = path.join(root, 'test', 'vars.toml')
    if (root === ROOT && cached) return cached
    if (!fs.existsSync(file)) throw new Error(`${file} does not exist, so no test variable can be expanded`)
    const vars = parseTomlFile(file)
    if (root === ROOT) cached = vars
    return vars
}

/** The back end a script means when an entry names none: `default_backend` of vars.toml. */
export function defaultBackend(vars = readVars()) {
    const name = vars.default_backend
    if (typeof name !== 'string' || vars[`run_${name}`] === undefined) {
        throw new Error('test/vars.toml needs `default_backend = "<name>"` naming a `run_<name>` entry')
    }
    return name
}

/** The back end of an entry: the first one it lists (the reference the others agree with), else the default. */
export function backendOf(entry, vars = readVars()) {
    return Array.isArray(entry.backends) && entry.backends.length > 0 ? String(entry.backends[0]) : defaultBackend(vars)
}

/**
 * The scope `expandArgs` and `expandTextTokens` read for one entry: every vars.toml value, the case,
 * the scratch directory and the entry's back end as its pass list. `entry` may be null for a command
 * that belongs to no entry (the default back end then).
 */
export function scopeFor(entry, { casePath, tmp }, vars = readVars()) {
    const backend = entry ? backendOf(entry, vars) : defaultBackend(vars)
    const passes = vars[`run_${backend}`]
    if (passes === undefined) throw new Error(`unknown back end '${backend}': no run_${backend} in test/vars.toml`)
    return { ...vars, case: casePath, test_tmp: tmp, backend: passes }
}
