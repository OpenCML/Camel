// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The no-JIT configuration, compiled and nothing else.
//
// Twice now a compile error has lived only outside the x86-64 JIT branch: the tree built with
// `ENABLE_FASTVM_JIT=ON` compiled, and the same tree with it OFF did not. Neither CI nor the daily
// gate looked at the second configuration, so the error waited for whoever built a no-JIT install.
//
// This check is that reading: configure a second build directory from the same sources with the
// repository's own `-D` list (`scripts/cmake-opts.js`, the one `scripts/build.js` uses) and with
// `ENABLE_FASTVM_JIT` turned OFF, build the default targets of the whole tree, and stop there --
// no `collect`, no install. The exit code is the reading.
//
// It does not read and does not write `.camel-opts.json`: that file belongs to whoever built the
// tree, it is git-ignored, and a check that rewrote it would be a second source of truth the
// `status` cannot show. `getCmakeOptionFlags()` already answers with the file's values when it is
// there and with `cmake/options.json`'s defaults when it is not, which is what we want; the one
// option this check changes is `ENABLE_FASTVM_JIT`, and it changes it in the array, in memory.
//
// The prior art is the CI leg that writes the option file (`.github/workflows/ci-leg.yml`), which
// is allowed to own the checkout and is not allowed to be our shape here.
//
//   node scripts/check-nojit-compile.mjs [--keep] [--jobs N]
//
// `--keep` leaves the build directory for a hand to look at; the daily gate does not pass it and
// the directory (a whole tree's objects) is removed on the way out.

import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { getCmakeOptionFlags } from './cmake-opts.js'

const BASEDIR = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const BUILD_DIR = path.join(BASEDIR, 'build-nojit')
const JIT_FLAG = /^-DENABLE_FASTVM_JIT=(.+)$/

function args() {
    const out = { keep: false, jobs: Math.max(2, os.cpus().length) }
    const rest = process.argv.slice(2)
    for (let i = 0; i < rest.length; i++) {
        const a = rest[i]
        if (a === '--keep') out.keep = true
        else if (a === '--jobs') out.jobs = Number(rest[++i])
        else {
            console.error(`[nojit-compile] unknown argument '${a}'`)
            process.exit(2)
        }
    }
    return out
}

// The repository's own list, with the one option this check is about turned off. Everything else
// keeps the value the tree would build with, so the two configurations differ in exactly one thing.
// Only `-DNAME=value` words are taken: the module's list is the build's, and cmake refuses a stray
// word of any other shape (`Unknown argument -`).
function flagsWithoutJit() {
    const flags = [...getCmakeOptionFlags()].filter((f) => /^-D[A-Za-z0-9_]+=/.test(f))
    let found = false
    const out = flags.map((f) => {
        const m = JIT_FLAG.exec(f)
        if (!m) return f
        found = true
        return '-DENABLE_FASTVM_JIT=OFF'
    })
    if (!found) out.push('-DENABLE_FASTVM_JIT=OFF')
    return out
}

function run(command, argv, label) {
    const started = Date.now()
    const r = spawnSync(command, argv, { cwd: BASEDIR, stdio: 'inherit' })
    const seconds = ((Date.now() - started) / 1000).toFixed(1)
    if (r.error) {
        console.error(`[nojit-compile] ${label}: could not start ${command}: ${r.error.message}`)
        return { ok: false, seconds, status: null }
    }
    if (r.status !== 0) {
        console.error(`[nojit-compile] ${label}: exit ${r.status} after ${seconds} s`)
    } else {
        console.log(`[nojit-compile] ${label}: exit 0 after ${seconds} s`)
    }
    return { ok: r.status === 0, seconds, status: r.status }
}

function main() {
    const opts = args()

    // The toolchain file a normal build wrote: conan's, when the tree has been configured once.
    const toolchain = path.join(BASEDIR, 'build', 'conan_toolchain.cmake')
    const configure = ['-S', '.', '-B', BUILD_DIR, '-G', 'Ninja Multi-Config']
    if (fs.existsSync(toolchain)) configure.push(`-DCMAKE_TOOLCHAIN_FILE=${toolchain}`)
    configure.push(...flagsWithoutJit())

    console.log(`[nojit-compile] configuring ${path.relative(BASEDIR, BUILD_DIR)} with ENABLE_FASTVM_JIT=OFF`)
    const configured = run('cmake', configure, 'configure')
    if (!configured.ok) {
        console.error('[nojit-compile] the no-JIT configuration does not configure')
        return configured.status === null ? 2 : configured.status
    }

    const built = run('cmake', ['--build', BUILD_DIR, '--config', 'Release', '--parallel', String(opts.jobs)], 'build')
    if (!built.ok) {
        console.error('[nojit-compile] the no-JIT configuration does not compile')
        return built.status === null ? 2 : built.status
    }

    if (!opts.keep) {
        fs.rmSync(BUILD_DIR, { recursive: true, force: true })
        console.log(`[nojit-compile] removed ${path.relative(BASEDIR, BUILD_DIR)}`)
    }
    console.log('[nojit-compile] the tree compiles with ENABLE_FASTVM_JIT=OFF')
    return 0
}

process.exit(main())