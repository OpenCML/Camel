// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The bash a script on this machine means. On Windows the name `bash` finds the launcher of the Linux
 * subsystem first unless the caller was itself started from Git's shell, and that one neither reads
 * drive paths nor has to work; Git's own is found beside `git`, which every caller here has.
 * The PowerShell tools ask the same question in `internal/tools/git-bash.ps1`.
 */

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from './child-process.mjs'

export function gitBash() {
    if (process.platform !== 'win32') return 'bash'
    const core = String(spawnSync('git', ['--exec-path'], { encoding: 'utf8' }).stdout ?? '').trim()
    // <Git>/mingw64/libexec/git-core
    const found = core ? path.resolve(core, '..', '..', '..', 'bin', 'bash.exe') : ''
    if (found && fs.existsSync(found)) return found
    throw new Error(`Git's bash was not found (looked at '${found}', from git --exec-path '${core}')`)
}
