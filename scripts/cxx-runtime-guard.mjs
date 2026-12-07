// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The install-time check that the C++ runtime an install finds is new enough to load it.
 *
 * `collect-out` copies the toolchain's `libstdc++.so.6` into `libs/` and the tools carry a `$ORIGIN`
 * rpath, so an install starts anywhere without any caller exporting `LD_LIBRARY_PATH`. What that
 * does not answer is an install that finds a *too old* copy -- `libs/` missing, or
 * `libs/libstdc++.so.6` replaced by the distribution's.
 *
 * A check inside the program cannot answer it: the versions a binary requires from
 * `libstdc++.so.6` are ELF version requirements, and the loader resolves them before `main`
 * (`docs/technical/58_install_cxx_runtime.md` has the transcript). `bin/camel` is the binary itself,
 * started by the kernel with no process in front of it, so a start costs what the program costs. The
 * question is asked once, when the install is written, by the loader that would start it: `ld.so
 * --list` maps exactly what an `exec` would map and names the same file, so the verdict cannot
 * disagree with a run. Every other loader complaint is not this check's business.
 */

import fs from 'fs'
import path from 'path'
import { spawnSync } from './lib/child-process.mjs'

/** The runtime `collect-out` bundles into `libs/`; the verdict names it. */
export const CXX_RUNTIME_LIBRARY = 'libstdc++.so.6'

/** The entry point every caller starts: tests, scripts, the wheel's console entry, a user. */
export const CHECKED_TOOL = 'camel'

/**
 * The interpreter (`PT_INTERP`) of an ELF executable, which is the loader that will decide whether
 * the binary starts. Read from the file instead of guessed from the architecture.
 *
 * `null` for anything that is not a little-endian 64-bit ELF.
 */
export function elfInterpreter(file) {
    let handle
    try {
        handle = fs.openSync(file, 'r')
        const header = Buffer.alloc(64)
        fs.readSync(handle, header, 0, header.length, 0)
        if (header.toString('latin1', 0, 4) !== '\x7fELF') return null
        const is64 = header[4] === 2
        const littleEndian = header[5] === 1
        if (!is64 || !littleEndian) return null
        const programHeadersOffset = Number(header.readBigUInt64LE(0x20))
        const programHeaderSize = header.readUInt16LE(0x36)
        const programHeaderCount = header.readUInt16LE(0x38)
        if (programHeaderSize === 0 || programHeaderCount === 0) return null
        const programHeaders = Buffer.alloc(programHeaderSize * programHeaderCount)
        fs.readSync(handle, programHeaders, 0, programHeaders.length, programHeadersOffset)
        for (let index = 0; index < programHeaderCount; index += 1) {
            const base = index * programHeaderSize
            if (programHeaders.readUInt32LE(base) !== 3) continue // PT_INTERP
            const offset = Number(programHeaders.readBigUInt64LE(base + 8))
            const size = Number(programHeaders.readBigUInt64LE(base + 32))
            if (size <= 0) return null
            const text = Buffer.alloc(size)
            fs.readSync(handle, text, 0, size, offset)
            const end = text.indexOf(0)
            return text.toString('utf8', 0, end === -1 ? size : end)
        }
        return null
    } catch {
        return null
    } finally {
        if (handle !== undefined) fs.closeSync(handle)
    }
}

/** The highest `GLIBCXX_3.4.N` a blob of text names, or `null`. */
export function highestGlibcxx(text) {
    let top = -1
    for (const match of text.matchAll(/GLIBCXX_3\.4\.(\d+)(?![\w.])/g)) {
        top = Math.max(top, Number(match[1]))
    }
    return top < 0 ? null : `GLIBCXX_3.4.${top}`
}

function realpathOr(file) {
    try {
        return fs.realpathSync(file)
    } catch {
        return file
    }
}

/**
 * Ask the loader whether `<binDir>/<tool>` starts. Returns `null` when it does, when the check does
 * not apply (not Linux, no ELF, no loader to ask) or when the loader complains of something other
 * than the C++ runtime. Otherwise the two lines an install owes its reader: what is needed, what is
 * there, and where to put a newer one.
 */
export function cxxRuntimeVerdict(binDir, tool = CHECKED_TOOL) {
    if (process.platform !== 'linux') return null
    const binary = path.join(binDir, tool)
    const interpreter = elfInterpreter(binary)
    if (interpreter === null || !fs.existsSync(interpreter)) return null
    const run = spawnSync(interpreter, ['--list', binary], { encoding: 'utf8' })
    const report = run.stderr ?? ''
    const missing = report.split('\n').filter((line) => /GLIBCXX_.*not found/.test(line))
    if (missing.length === 0) return null

    const need = highestGlibcxx(missing.join('\n'))
    // `<provider>: /path/libstdc++.so.6: version `GLIBCXX_x' not found (required by ...)`: the
    // second field is the copy the loader picked.
    const named = /^[^:]*: (.*?): version `GLIBCXX_/.exec(missing[0])
    const provider = named === null ? path.join(binDir, '..', 'libs', CXX_RUNTIME_LIBRARY) : realpathOr(named[1])
    let providedText = ''
    try {
        providedText = fs.readFileSync(provider).toString('latin1')
    } catch {}
    const top = highestGlibcxx(providedText)
    const have = top === null ? 'has no GLIBCXX_3.4 version at all' : `has at most ${top}`
    const libs = path.join(binDir, '..', 'libs')
    const libsDir = fs.existsSync(libs) ? realpathOr(libs) : path.join(realpathOr(path.join(binDir, '..')), 'libs')
    return [
        `${tool}: cannot start: this install needs the C++ runtime ${need}, and ${provider} ${have}.`,
        `${tool}: put a ${CXX_RUNTIME_LIBRARY} that has ${need} (the one the toolchain that built this install ships) into ${libsDir}, and run this again.`
    ].join('\n')
}
