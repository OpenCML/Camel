/**
 * `node:child_process` with its window hidden on Windows.
 *
 * A script that starts git, node or a shell from a process without a console of its own -- the
 * coordinator's session, a merge seat, a monitor -- opens a console window for every child on
 * Windows unless the child is started with `windowsHide: true`. Those windows flash on the desktop
 * of whoever is using the workstation. Every script in this repository takes its child-process
 * functions from here, so the default is the hidden window and no call site has to remember it.
 * An option a caller passes wins, `windowsHide` included; off Windows the option does nothing.
 */

import * as childProcess from 'node:child_process'

const hidden = (options) => ({ windowsHide: true, ...(options ?? {}) })

// The functions that take (command, args?, options?) read an array in the second place as the
// arguments and anything else as the options.
const withArgs = (start) => (command, args, options) =>
    Array.isArray(args) ? start(command, args, hidden(options)) : start(command, hidden(args))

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
    return childProcess.execFile(file, args, hidden(options), callback)
}

export function execSync(command, options) {
    return childProcess.execSync(command, hidden(options))
}

export function exec(command, options, callback) {
    if (typeof options === 'function') return childProcess.exec(command, hidden(), options)
    return childProcess.exec(command, hidden(options), callback)
}

export const fork = withArgs(childProcess.fork)
