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
// `ENABLE_FASTVM_JIT` turned OFF, build the default targets of the whole tree, assemble a runnable
// tree from those targets, and run one existing program on both VM back ends. A build that links
// but cannot run `std::nvm` or `std::fvm` is not a no-JIT configuration; the exit code is the
// reading.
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
import { componentLibNames, componentSharedEnabled, executableName, libName } from './common.js'

const BASEDIR = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const BUILD_DIR = path.join(BASEDIR, 'build-nojit')
const JIT_FLAG = /^-DENABLE_FASTVM_JIT=(.+)$/
const SMOKE_CASE = 'test/cases/parse/fib10_pipeline.cml'
const SMOKE_EXPECT = 'Fibonacci(10) = 55'
const SMOKE_TIMEOUT_MS = 120_000
const IS_WINDOWS = process.platform === 'win32'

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

// The build tree is not an install: the CLI sits in its target directory and the libraries where
// the linker put them. Assemble the same bin/libs/stdlib shape `collect-out` writes from what this
// build produced, so the smoke run reads this configuration's binary, libraries and modules rather
// than another tree's.
function findBuiltFiles(names) {
    const wanted = new Set(names)
    const matches = new Map([...names].map((name) => [name, []]))
    const walk = (dir, depth) => {
        if (depth > 10) return
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch {
            return
        }
        for (const ent of entries) {
            const full = path.join(dir, ent.name)
            if ((ent.isFile() || ent.isSymbolicLink()) && wanted.has(ent.name)) {
                matches.get(ent.name).push(full)
            } else if (ent.isDirectory()) walk(full, depth + 1)
        }
    }
    walk(BUILD_DIR, 0)

    const out = {}
    for (const name of names) {
        const score = (file) => {
            const parts = path.relative(BUILD_DIR, file).split(path.sep)
            return (parts.includes('Release') ? 0 : 100) + parts.length
        }
        const list = matches.get(name).sort((a, b) => score(a) - score(b) || a.localeCompare(b))
        out[name] = list[0] || ''
    }
    return out
}

// The install keeps the declaration files flat, the shape the module search path reads: a
// top-level declaration at the root, a module's computed half under `signatures/`, and a dotted
// subtree by its own name. Only `.cml` is installed; the C++ beside it is in the `.cmo` files.
function installStdlibSources(stdlibDir) {
    const source = path.join(BASEDIR, 'src', 'stdlib')
    if (!fs.existsSync(source)) throw new Error(`stdlib sources not found: ${path.relative(BASEDIR, source)}`)
    const walk = (dir, relative) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const abs = path.join(dir, entry.name)
            const rel = relative === '' ? entry.name : `${relative}/${entry.name}`
            if (entry.isDirectory()) {
                walk(abs, rel)
                continue
            }
            if (!entry.isFile() || !entry.name.endsWith('.cml')) continue
            const parts = rel.split('/')
            const target = parts.includes('signatures')
                ? path.join(stdlibDir, 'signatures', entry.name)
                : parts.length === 1
                  ? path.join(stdlibDir, entry.name)
                  : path.join(stdlibDir, ...parts)
            fs.mkdirSync(path.dirname(target), { recursive: true })
            fs.copyFileSync(abs, target)
        }
    }
    walk(source, '')
}

function assembleInstall() {
    const root = path.join(BUILD_DIR, 'smoke-install')
    const binDir = path.join(root, 'bin')
    const libsDir = path.join(root, 'libs')
    const stdlibDir = path.join(root, 'stdlib')
    fs.rmSync(root, { recursive: true, force: true })
    fs.mkdirSync(binDir, { recursive: true })
    fs.mkdirSync(libsDir, { recursive: true })
    fs.mkdirSync(stdlibDir, { recursive: true })

    const coreLibs = componentSharedEnabled() ? componentLibNames() : [libName]
    const built = findBuiltFiles([executableName, ...coreLibs])
    const missing = [executableName, ...coreLibs].filter((name) => !built[name])
    if (missing.length > 0) {
        throw new Error(
            `the build left no ${missing.join(', ')} under ${path.relative(BASEDIR, BUILD_DIR)}`
        )
    }
    fs.copyFileSync(built[executableName], path.join(binDir, executableName))
    for (const name of coreLibs) {
        fs.copyFileSync(built[name], path.join(libsDir, name))
        if (IS_WINDOWS) fs.copyFileSync(built[name], path.join(binDir, name))
    }

    installStdlibSources(stdlibDir)
    const manifest = path.join(BUILD_DIR, 'camel-module-outputs-Release.txt')
    if (!fs.existsSync(manifest)) {
        throw new Error(`module manifest not found: ${path.relative(BASEDIR, manifest)}`)
    }
    let cmos = 0
    for (const line of fs.readFileSync(manifest, 'utf-8').split(/\r?\n/)) {
        const file = line.trim()
        if (!file) continue
        if (!fs.existsSync(file)) {
            throw new Error(`module manifest names ${file}, and this build wrote no such file`)
        }
        fs.copyFileSync(file, path.join(stdlibDir, path.basename(file)))
        cmos += 1
    }
    if (cmos === 0) throw new Error('module manifest names no built module')
    return { root, binDir, libsDir, stdlibDir }
}

function smokeEnv(install) {
    const env = {
        ...process.env,
        CAMEL_HOME: install.root,
        CAMEL_STD_LIB: install.stdlibDir
    }
    const withPath = (name, dir) => {
        env[name] = env[name] ? `${dir}${path.delimiter}${env[name]}` : dir
    }
    if (IS_WINDOWS) withPath('PATH', install.binDir)
    else if (process.platform === 'darwin') withPath('DYLD_LIBRARY_PATH', install.libsDir)
    else withPath('LD_LIBRARY_PATH', install.libsDir)
    return env
}

// The canonical smoke case prints its wall time, which differs run to run; the plan normalizes
// that number before comparing the two back ends. Everything else is compared as text.
function normalizeSmoke(stdout) {
    return String(stdout ?? '')
        .replace(/\u001b\[[0-9;]*m/g, '')
        .replace(/\r\n/g, '\n')
        .split('\n')
        .map((line) => line.replace(/[ \t]+$/g, ''))
        .filter((line) => line.length > 0)
        .join('\n')
        .replace(/\(computed in [0-9]+(?:\.[0-9]+)? seconds\)/g, '(computed in <duration> seconds)')
}

function runSmoke(install, backend) {
    const started = Date.now()
    const label = `smoke ${backend}`
    const r = spawnSync(
        path.join(install.binDir, executableName),
        [SMOKE_CASE, `std::${backend}`],
        {
            cwd: BASEDIR,
            env: smokeEnv(install),
            encoding: 'utf-8',
            timeout: SMOKE_TIMEOUT_MS,
            maxBuffer: 8 * 1024 * 1024
        }
    )
    const seconds = ((Date.now() - started) / 1000).toFixed(1)
    const tail = (text) => (text.length > 2000 ? text.slice(-2000) : text)
    if (r.error) {
        console.error(`[nojit-compile] ${label}: could not start the no-JIT camel: ${r.error.message}`)
        return { ok: false, seconds, normalized: '' }
    }
    const stdout = r.stdout ?? ''
    const stderr = r.stderr ?? ''
    if (r.status !== 0) {
        console.error(`[nojit-compile] ${label}: exit ${r.status ?? r.signal} after ${seconds} s`)
        if (stderr.trim()) console.error(tail(stderr.trim()))
        return { ok: false, seconds, normalized: '' }
    }
    const normalized = normalizeSmoke(stdout)
    if (!normalized.includes(SMOKE_EXPECT)) {
        console.error(`[nojit-compile] ${label}: the output does not contain '${SMOKE_EXPECT}'`)
        console.error(tail(normalized))
        return { ok: false, seconds, normalized }
    }
    console.log(`[nojit-compile] ${label}: exit 0 after ${seconds} s`)
    return { ok: true, seconds, normalized }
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

    let install
    try {
        install = assembleInstall()
    } catch (error) {
        console.error(`[nojit-compile] could not assemble the runnable tree: ${error.message}`)
        return 1
    }

    const nvm = runSmoke(install, 'nvm')
    const fvm = runSmoke(install, 'fvm')
    if (!nvm.ok || !fvm.ok) {
        console.error('[nojit-compile] the no-JIT build does not run the smoke program on both VM back ends')
        return 1
    }
    if (nvm.normalized !== fvm.normalized) {
        console.error('[nojit-compile] the nvm and fvm smoke outputs differ')
        console.error(`[nojit-compile] nvm:\n${nvm.normalized}`)
        console.error(`[nojit-compile] fvm:\n${fvm.normalized}`)
        return 1
    }
    console.log(`[nojit-compile] smoke: nvm and fvm agree on ${SMOKE_CASE}`)

    if (!opts.keep) {
        fs.rmSync(BUILD_DIR, { recursive: true, force: true })
        console.log(`[nojit-compile] removed ${path.relative(BASEDIR, BUILD_DIR)}`)
    }
    console.log('[nojit-compile] the tree compiles with ENABLE_FASTVM_JIT=OFF')
    return 0
}

process.exit(main())