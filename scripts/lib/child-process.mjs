// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `node:child_process` with its window hidden on Windows.
 *
 * A script that starts git, node or a shell from a process without a console of its own -- an
 * agent's session, a merge seat, a monitor -- opens a console window for every child on
 * Windows unless the child is started with `windowsHide: true`. Those windows flash on the desktop
 * of whoever is using the workstation. Every script in this repository takes its child-process
 * functions from here, so the default is the hidden window and no call site has to remember it.
 * An option a caller passes wins, `windowsHide` included; off Windows the option does nothing.
 */

import * as childProcess from 'node:child_process'

/**
 * The options a child is started with: the window hidden, and whatever the caller asked for over it.
 * This is the one place the guarantee lives, named and exported so a test can read the door itself
 * rather than one call site, and so the wrappers below cannot each decide the shape of it.
 */
export const hiddenOptions = (options) => ({ windowsHide: true, ...(options ?? {}) })

// The functions that take (command, args?, options?) read an array in the second place as the
// arguments and anything else as the options.
const withArgs = (start) => (command, args, options) =>
    Array.isArray(args) ? start(command, args, hiddenOptions(options)) : start(command, hiddenOptions(args))

export const spawn = withArgs(childProcess.spawn)
export const spawnSync = withArgs(childProcess.spawnSync)
export const execFileSync = withArgs(childProcess.execFileSync)

/** `execFile(file, args?, options?, callback?)`: the callback may stand in any of the later places. */
export function execFile(file, ...rest) {
    let args = []
    let options
    let callback
    for (const value of rest) {
        if (Array.isArray(value)) args = value
        else if (typeof value === 'function') callback = value
        else if (value !== undefined && value !== null) options = value
    }
    return childProcess.execFile(file, args, hiddenOptions(options), callback)
}

export function execSync(command, options) {
    return childProcess.execSync(command, hiddenOptions(options))
}

export function exec(command, options, callback) {
    if (typeof options === 'function') return childProcess.exec(command, hiddenOptions(), options)
    return childProcess.exec(command, hiddenOptions(options), callback)
}

export const fork = withArgs(childProcess.fork)
