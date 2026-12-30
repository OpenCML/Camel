// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What a report run needs of the Camel install it reads: where the binary is, which install
// that is (its `build-info.json` and the binary's sha256), and one run of it with a timeout.
// `scripts/opt-differential.mjs` and `scripts/opt-compile-time.mjs` both read an install this
// way, so a reading names the same four things: path, sha256, revision, built time.

import crypto from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'
import { spawn } from './child-process.mjs'
import { fileURLToPath } from 'node:url'

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')

/** The binary of the install `CAMEL_HOME` names, or of the tree's `out/latest`. */
export function defaultCamelBinary() {
    const home = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
    const exe = process.platform === 'win32' ? 'camel.exe' : 'camel'
    return path.join(home, 'bin', exe)
}

/** The install a binary belongs to: `<home>/bin/camel` (or `camel.exe`), and its build-info. */
export function installInfoOf(camelPath) {
    const camel = path.resolve(camelPath)
    const home = path.dirname(path.dirname(camel))
    const bytes = fs.readFileSync(camel)
    let build = null
    try {
        build = JSON.parse(fs.readFileSync(path.join(home, 'build-info.json'), 'utf8'))
    } catch {
        // A directory that holds a binary without the build stamp is still a runnable install:
        // the report says the stamp was missing instead of refusing to read it.
    }
    return {
        camel,
        home,
        sha256: crypto.createHash('sha256').update(bytes).digest('hex'),
        bytes: bytes.length,
        build,
    }
}

/** One `camel` run: exit code, stdout, stderr and whether it ran past `timeoutMs`. */
export function runCamel(install, argv, options = {}) {
    const timeoutMs = options.timeoutMs ?? 60000
    return new Promise((resolve) => {
        const child = spawn(install.camel, argv, {
            cwd: options.cwd ?? ROOT,
            stdio: ['ignore', 'pipe', 'pipe'],
            env: { ...process.env, ...(options.env ?? {}), CAMEL_HOME: install.home },
        })
        let stdout = ''
        let stderr = ''
        let timedOut = false
        const timer = setTimeout(() => {
            timedOut = true
            child.kill('SIGKILL')
        }, timeoutMs)
        child.stdout.on('data', (chunk) => (stdout += chunk))
        child.stderr.on('data', (chunk) => (stderr += chunk))
        child.on('error', (error) => {
            clearTimeout(timer)
            resolve({ exit: -1, stdout, stderr: String(error), timedOut })
        })
        child.on('close', (code) => {
            clearTimeout(timer)
            resolve({ exit: timedOut ? -2 : code === null ? -1 : code, stdout, stderr, timedOut })
        })
    })
}

/** The provenance line both reports print, so two readings name the install the same way. */
export function installLine(tag, install) {
    const b = install.build
    const stamp = b
        ? `revision=${b.revision ?? '?'} dirty=${b.dirty ?? '?'} built=${b.builtAt ?? '?'} config=${b.config ?? '?'}`
        : 'revision=unknown dirty=unknown built=unknown config=unknown (no build-info.json)'
    return `[${tag}] install: path=${install.home} camel=${install.camel} sha256=${install.sha256} ${stamp}`
}
