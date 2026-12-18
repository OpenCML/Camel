// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The stack of a case that crashed, taken on the machine the case ran on.
 *
 * A case that dies on a crash signal reports an exit status of 128+n. A Linux binary handles
 * SIGSEGV, SIGBUS and SIGABRT itself and writes a block beginning
 * `[crash backtrace] signal=<name>` to its stderr before it dies; the runner takes that block from
 * the case's stderr and does not start the host helper. For a crash the binary did not report
 * (another crash signal, another platform, or a handler that could not run), the runner falls back:
 *
 *   * starts each case through `bash -c 'ulimit -S -c unlimited; exec "$@"'`, so the case's core
 *     limit is raised for that case alone and a crash writes a core;
 *   * after a case ends by a crash signal, runs `scripts/host-core-backtrace.sh`, which finds the
 *     core by the host's own `core_pattern`, prints one bounded gdb backtrace and deletes the core;
 *   * appends that text to the case's stderr, so the stack is in the case's own output and the core
 *     never leaves the host.
 *
 * Nothing here can fail a case: a missing gdb, an unreadable core or a helper that hangs is a line
 * of text (or nothing) after the case's real stderr, never a different verdict.
 */

import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawn } from '../../scripts/lib/child-process.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const HELPER = path.resolve(HERE, '..', '..', 'scripts', 'host-core-backtrace.sh')

/** The signals whose default action is to dump core and whose cause a stack explains. */
const CRASH_SIGNALS = new Map([
    ['SIGILL', 4],
    ['SIGABRT', 6],
    ['SIGBUS', 7],
    ['SIGFPE', 8],
    ['SIGSEGV', 11],
])

/** The exit statuses (128+n) a shell reports for a process killed by one of `CRASH_SIGNALS`. */
export function crashExitStatuses() {
    return [...CRASH_SIGNALS.values()].map((number) => 128 + number).sort((a, b) => a - b)
}

/** Longest the helper (gdb inside it is bounded separately) may take before the runner moves on. */
const HELPER_LIMIT_MS = 120_000

export function crashBacktraceAsked(env = process.env) {
    return env.CAMEL_TEST_CRASH_BACKTRACE === '1' && process.platform !== 'win32'
}

/**
 * The signal name a case ended by when it is one of the crash signals, else null. The runner sees a
 * crash as a signal name when the case's own process died, and as 128+n when a shell between the
 * runner and the binary reported it.
 */
export function crashSignalOf(status, signal) {
    if (signal && CRASH_SIGNALS.has(signal)) return signal
    if (typeof status === 'number' && status > 128) {
        for (const [name, number] of CRASH_SIGNALS) {
            if (status === 128 + number) return name
        }
    }
    return null
}

/**
 * The stack the case's own crash handler wrote, exactly as it stands in the child's stderr, or ''
 * when stderr has no such block. The handler writes the block immediately before the default action
 * ends the process, so the block runs to the end of the stream.
 */
export function crashBacktraceFromStderr(stderr) {
    if (typeof stderr !== 'string') return ''
    const marker = '[crash backtrace] signal='
    const at = stderr.lastIndexOf(marker)
    if (at < 0) return ''
    if (!/^SIG[A-Z0-9]+\b/.test(stderr.slice(at + marker.length))) return ''
    return stderr.slice(at)
}

/** The command and arguments that start the case with its own core limit raised. */
export function withCoresEnabled(command, args) {
    return {
        command: 'bash',
        args: ['-c', 'ulimit -S -c unlimited 2>/dev/null; exec "$@"', 'camel-case', command, ...args],
    }
}

/**
 * Run the helper for a case that crashed and return what it printed ('' when it printed nothing or
 * could not start). `startedMs` is the wall clock (`Date.now()`) when the case was started.
 */
export function readCrashBacktrace({ command, cwd, startedMs, pid }) {
    return new Promise((resolve) => {
        let out = ''
        let child
        try {
            child = spawn(
                'bash',
                [HELPER, command, String(Math.floor(startedMs / 1000) - 1), cwd || process.cwd(), String(pid || '')],
                { cwd: cwd || process.cwd(), stdio: ['ignore', 'pipe', 'pipe'], windowsHide: true }
            )
        } catch {
            resolve('')
            return
        }
        const timer = setTimeout(() => {
            try {
                child.kill('SIGKILL')
            } catch {
                // Already gone.
            }
        }, HELPER_LIMIT_MS)
        child.stdout.setEncoding('utf8')
        child.stderr.setEncoding('utf8')
        child.stdout.on('data', (chunk) => {
            out += chunk
        })
        child.stderr.on('data', (chunk) => {
            out += chunk
        })
        child.on('error', () => {
            clearTimeout(timer)
            resolve('')
        })
        child.on('close', () => {
            clearTimeout(timer)
            resolve(out)
        })
    })
}
