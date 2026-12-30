// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * 将 build/debug/profile 构建产物收集到 out/<目录>/{bin,include,libs,stdlib}
 * 所有 tools 下的可执行文件放到 bin/，libcamel 共享库放到 libs/（exe 会从 ./libs 查找）
 *
 *  输出策略：Release 写入 out/latest/，Debug 写入 out/debug/（ ：两种配置可以同时存在，
 * 测试运行器的 --build debug 层读取 out/debug，绝不会读到 Release 的二进制）。profile 仍写
 * out/latest/。Release 构建后若当前 HEAD 带有 git tag，则把整棵 out/latest/ 再镜像一份到
 * out/<每个 tag>/（与 latest 内容相同）。
 *
 * 用法: node scripts/collect-out.js [build|debug|profile]
 *   build  -> Release / out/latest, debug -> Debug / out/debug, profile -> RelWithDebInfo / out/latest
 *   默认 build (Release)
 */
import { execFileSync, spawnSync } from 'child_process'
import fs from 'fs'
import path from 'path'
import os from 'os'
import {
    BASEDIR,
    libName,
    componentLibNames,
    componentStaticLibNames,
    componentSharedEnabled,
    findBuiltLibcamel,
    findBuiltSharedLibrary,
    getGitTagsAtHead,
    logStep,
    logDone,
    logFail,
    logWarn,
    moduleCmoFiles,
    moduleStaticFiles,
    outArtifactRoot,
    outArtifactBin,
    outArtifactLibs,
    outArtifactInclude,
    outArtifactPython,
    outArtifactStdlib,
    sanitizerName,
    writeBuildInfo
} from './common.js'
import { CXX_RUNTIME_LIBRARY, cxxRuntimeVerdict } from './cxx-runtime-guard.mjs'
import { findFetchedLibrary } from './ort-release.mjs'

// Every file this script puts into the install replaces the old one by a rename: the new contents are
// written beside the target and moved over it. A run may be executing `bin/camel` or holding a
// library from the previous install while this one is written, and writing into a file that is being
// executed fails (ETXTBSY) where a rename does not -- the running process keeps the old file.
function replaceFile(source, destination) {
    const staged = `${destination}.staged-${process.pid}`
    fs.copyFileSync(source, staged)
    try {
        fs.renameSync(staged, destination)
    } catch (error) {
        try { fs.rmSync(staged, { force: true }) } catch {}
        throw error
    }
}

// The Debug build has its own artifact directory: the Release tree stays at out/latest, so the
// test runner can address a Debug binary by path (--build debug) instead of guessing which
// configuration last overwrote out/latest.

const CONFIG_MAP = {
    build: { config: 'Release', tag: 'latest' },
    debug: { config: 'Debug', tag: 'debug' },
    profile: { config: 'RelWithDebInfo', tag: 'latest' }
}

/**
 * The directory this collect writes, when the build was instrumented: `out/sanitize-thread` or
 * `out/sanitize-address`, never `out/latest`. A sanitizer's install carries different bytes and a
 * different runtime (`libtsan`/`libasan`), so it is not the install an ordinary run reads: the
 * separate directory keeps the instrumented binary out of the path a `-NoBuild` run resolves, and
 * `out/latest` from being overwritten by a build nobody reads as the release one.
 *
 * `CAMEL_SANITIZE` is the environment `--sanitize <value>` put there for this build (`common.js:
 * applyBuildWords`), so the tag follows the build rather than a second argument a caller could
 * disagree with.
 *
 * @param {string} base - the directory the configuration alone names
 * @returns {string}
 */
function sanitizeTag(base) {
    let name
    try {
        name = sanitizerName()
    } catch (err) {
        logFail(err.message)
        process.exit(2)
    }
    return name === 'off' ? base : `sanitize-${name}`
}

function ensureDir(dir) {
    if (!fs.existsSync(dir)) {
        fs.mkdirSync(dir, { recursive: true })
    }
}

const isWindows = process.platform === 'win32'

/** The Python binding's extension module: `_camel.cpython-310-x86_64-linux-gnu.so`, `_camel.pyd` */
function isPythonExtensionName(name) {
    return /^_camel[^/\\]*\.(so|pyd|dylib)$/i.test(name)
}

/** python3xx.dll / python.dll — required to consider the pack complete */
function isPythonRuntimeDllName(lowerName) {
    return (
        (lowerName.startsWith('python3') && lowerName.endsWith('.dll')) ||
        lowerName === 'python.dll'
    )
}

/** Same layout as sync-python-sdks: interpreters + common MSVC runtimes next to them */
function isWindowsPythonPackDll(lowerName) {
    if (isPythonRuntimeDllName(lowerName)) return true
    if (lowerName === 'vcruntime140.dll' || lowerName === 'vcruntime140_1.dll') return true
    return false
}

function hasPythonInterpreterDllInSet(files) {
    for (const p of files) {
        const n = path.basename(p).toLowerCase()
        if (n === 'python.dll') return true
        if (/^python3\d+\.dll$/.test(n)) return true
    }
    return false
}

/** Flat directory: files matching predicate (basename lowercased) */
function addMatchingDllsFromFlatDir(dir, intoSet, predicate) {
    if (!dir || !fs.existsSync(dir)) return
    try {
        for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
            if (!ent.isFile()) continue
            const name = ent.name.toLowerCase()
            if (predicate(name)) {
                intoSet.add(path.join(dir, ent.name))
            }
        }
    } catch {
        // ignore unreadable dirs
    }
}

/**
 * Windows: discover DLLs next to the interpreter (base_prefix, venv Scripts parent, DLLs/).
 * Merged with folder scan — venv root often has no .dll files.
 */
function addPythonDllsFromInterpreter(BASEDIR, intoSet) {
    const pyCode = `
import sys, pathlib
roots = [pathlib.Path(sys.base_prefix), pathlib.Path(sys.executable).resolve().parent]
ex = roots[-1]
if sys.platform == "win32" and ex.name.lower() == "scripts":
    roots.append(ex.parent)
    roots.append(ex.parent / "DLLs")
seen = set()
for r in roots:
    if not r.is_dir():
        continue
    try:
        for p in r.iterdir():
            if not p.is_file():
                continue
            n = p.name.lower()
            if (n.startswith("python3") and n.endswith(".dll")) or n == "python.dll":
                seen.add(str(p.resolve()))
    except OSError:
        pass
for line in sorted(seen):
    print(line)
`.trim()

    const tries = [
        ['python', ['-c', pyCode]],
        ['py', ['-3', '-c', pyCode]]
    ]
    for (const [cmd, args] of tries) {
        try {
            const out = execFileSync(cmd, args, {
                encoding: 'utf-8',
                cwd: BASEDIR,
                stdio: ['ignore', 'pipe', 'ignore']
            })
            for (const line of out.split(/\r?\n/)) {
                const t = line.trim()
                if (t && fs.existsSync(t)) {
                    intoSet.add(t)
                }
            }
            return
        } catch {
            // try next launcher
        }
    }
}

function addPythonDllsFromSdks(BASEDIR, intoSet) {
    const sdksRoot = path.join(BASEDIR, 'modules', 'python', 'sdks')
    if (!fs.existsSync(sdksRoot)) return
    try {
        for (const ent of fs.readdirSync(sdksRoot, { withFileTypes: true })) {
            if (!ent.isDirectory()) continue
            const low = ent.name.toLowerCase()
            if (!/^python3\d+$/.test(low)) continue
            const sdkRoot = path.join(sdksRoot, ent.name)
            addMatchingDllsFromFlatDir(sdkRoot, intoSet, isWindowsPythonPackDll)
            addMatchingDllsFromFlatDir(path.join(sdkRoot, 'DLLs'), intoSet, isWindowsPythonPackDll)
        }
    } catch {
        // ignore
    }
}

/** When sdks did not supply an interpreter DLL, copy from venv / conda / active python. */
function addPythonDllsFromVenvFallback(BASEDIR, intoSet) {
    if (process.env.VIRTUAL_ENV) {
        const v = process.env.VIRTUAL_ENV
        addMatchingDllsFromFlatDir(v, intoSet, isWindowsPythonPackDll)
        addMatchingDllsFromFlatDir(path.join(v, 'Scripts'), intoSet, isWindowsPythonPackDll)
        addMatchingDllsFromFlatDir(path.join(v, 'DLLs'), intoSet, isWindowsPythonPackDll)
    }
    if (process.env.CONDA_PREFIX) {
        const c = process.env.CONDA_PREFIX
        addMatchingDllsFromFlatDir(c, intoSet, isWindowsPythonPackDll)
        addMatchingDllsFromFlatDir(path.join(c, 'Library', 'bin'), intoSet, isWindowsPythonPackDll)
    }
    if (isWindows) {
        addPythonDllsFromInterpreter(BASEDIR, intoSet)
    }
}

function collectPythonRuntimeDlls(BASEDIR) {
    const files = new Set()

    addPythonDllsFromSdks(BASEDIR, files)

    if (!hasPythonInterpreterDllInSet(files)) {
        addPythonDllsFromVenvFallback(BASEDIR, files)
    }

    return [...files]
}

// The C++ standard library the link used travels with the install.
//
// libcamel.so and every tool ask for GLIBCXX_3.4.31..36, which is newer than the libstdc++ an
// older distribution ships: there the binary refuses to start ("version `GLIBCXX_3.4.36' not
// found") and every caller had to export LD_LIBRARY_PATH first. A command typed by hand over ssh,
// or any caller that did not inherit that export, got a binary that could not start at all -- and
// the failure looks like a broken test rather than a missing library (the GLIBCXX case).
//
// Writing the toolchain's directory into the executables' rpath would answer that with an absolute
// path inside one account's toolchain: a wheel carrying it names a directory the machine it is
// installed on has never had, and the path stops resolving the day that toolchain moves. libs/ is
// where the rpath the build already writes points -- `$ORIGIN/../libs` on every tool
// (src/tools/libcamel_tool.cmake), `$ORIGIN` on libcamel itself (CMakeLists.txt) -- so the library is
// copied there
// instead: the binary loads the copy beside it wherever the install is unpacked, and `ldd` names a
// file inside the install rather than the system's. What that costs is size (~24 MB in libs/,
// already 20 MB of libcamel) and the rule that libs/ travels with bin/, which it already did.
//
// The copy cannot answer the install that finds a *too old* one -- `libs/` missing from an older
// install, or its `libstdc++.so.6` replaced -- because the loader refuses the binary before `main`.
// `bin/camel` therefore becomes a launcher (scripts/cxx-runtime-guard.mjs) whose one check runs
// before that process exists; the copy above and the launcher are the two halves of the rule
// "an install carries its own C++ runtime, and when the one it finds is too old it says so".
// Directories that belong to the distribution. A link that resolved the library there produced a
// binary the machine it runs on can load, so there is nothing to carry; only a toolchain kept
// elsewhere (a conda environment, a custom GCC) needs its own copy bundled.
const SYSTEM_LIBRARY_DIRS = ['/lib', '/lib32', '/lib64', '/usr/lib', '/usr/lib32', '/usr/lib64']

function isSystemLibraryDir(dir) {
    return SYSTEM_LIBRARY_DIRS.some((base) => dir === base || dir.startsWith(base + '/'))
}

/**
 * The runtime library the C++ compiler driver links, as that same driver reports it: the driver
 * that chose the library at link time is the one whose answer decides which version the binary
 * needs, so asking it is not a guess. `null` when no driver on PATH answers.
 */
function findCxxRuntimeLibrary(name) {
    const compilers = [process.env.CXX, process.env.CC, 'c++', 'clang++'].filter(Boolean)
    for (const compiler of compilers) {
        try {
            const reported = execFileSync(compiler, [`--print-file-name=${name}`], {
                encoding: 'utf8',
                stdio: ['ignore', 'pipe', 'ignore']
            }).trim()
            // A driver that cannot find the library prints the bare name; an absolute path that
            // exists is the answer, and its real file is what is copied (`libstdc++.so.6` is a
            // symlink to `libstdc++.so.6.0.36`, and the linker records the symlink's name).
            if (path.isAbsolute(reported) && fs.existsSync(reported)) return fs.realpathSync(reported)
        } catch {
            // Not every CXX/CC on PATH is a compiler driver, and not every driver knows this
            // option: the next candidate answers instead.
        }
    }
    return null
}

function collectCxxRuntimeLibrary(libsDir) {
    if (isWindows || process.platform === 'darwin') return
    const source = findCxxRuntimeLibrary(CXX_RUNTIME_LIBRARY)
    if (source === null) {
        logWarn(
            `No compiler reported ${CXX_RUNTIME_LIBRARY}; out/<tag>/libs will not carry it and the ` +
                `binaries load the host's copy (the check below then refuses with what that copy is missing)`
        )
        return
    }
    // A link that resolved the library inside the distribution is not carried: the machine that
    // runs this install is the one whose copy answered the link, so there is nothing a copy would
    // add. Said out loud, because "libs/ has no libstdc++ and that is correct" has to be readable
    // from the build log rather than inferred from a missing file.
    if (isSystemLibraryDir(path.dirname(source))) {
        logStep(
            `Not bundling ${CXX_RUNTIME_LIBRARY}: the link resolved it in ${path.dirname(source)}, ` +
                `a directory of the distribution (SYSTEM_LIBRARY_DIRS)`
        )
        return
    }
    const destination = path.join(libsDir, CXX_RUNTIME_LIBRARY)
    replaceFile(source, destination)
    fs.chmodSync(destination, 0o755)
    logStep(`Bundled ${CXX_RUNTIME_LIBRARY} from ${source}: the binaries load it from libs/`)
}

// The ONNX Runtime the `run` operator loads, carried by the install the way the C++ runtime is.
//
// `onnx::export_model` neither links nor opens a runtime: it writes a file. `run` does open one,
// and it opens it by the name and in the directories `src/stdlib/onnx/ort_library.h` names --
// `$CAMEL_HOME/lib/libonnxruntime.so.1` (`onnxruntime.dll` on Windows). Nothing in this tree
// vendors that library, so before this it could only come from the machine by hand, and every
// `run` answered `ExportUnsupported: onnx: cannot load libonnxruntime.so`. Two places can hold it.
// The pinned release that `npm run fetch-ort` downloaded (scripts/ort-release.json) comes first: it
// is the one version the tests are written against. Failing that, the interpreter's own
// `onnxruntime` wheel ships the library in `onnxruntime/capi`, and the interpreter reports the
// path. Either is copied under the name the loader asks for. A missing runtime is a warning, not
// a failure: the rest of the install is complete without it, `run` answers with the error value the
// declaration promises, and the tests that need a runtime skip on their `skip_unless` probe.
const ONNXRUNTIME_LIBRARY = isWindows ? 'onnxruntime.dll' : 'libonnxruntime.so.1'

/**
 * The interpreter's answer: the first `onnxruntime/capi` library it can find, or nothing. The
 * versioned file a wheel carries (`libonnxruntime.so.1.17.1`) is copied to the soname the loader
 * tries first (`libonnxruntime.so.1`), so the copy answers however the wheel named it.
 */
function findOnnxRuntimeLibrary() {
    const pyCode = `
import glob, os, sys
try:
    import onnxruntime
except Exception:
    sys.exit(1)
capi = os.path.join(os.path.dirname(onnxruntime.__file__), "capi")
names = ["onnxruntime.dll"] if sys.platform == "win32" else ["libonnxruntime.so.1", "libonnxruntime.so"]
for name in names:
    path = os.path.join(capi, name)
    if os.path.isfile(path):
        print(path)
        sys.exit(0)
if sys.platform != "win32":
    for path in sorted(glob.glob(os.path.join(capi, "libonnxruntime.so*"))):
        if os.path.isfile(path):
            print(path)
            sys.exit(0)
sys.exit(1)
`.trim()

    const interpreters = []
    if (process.env.VIRTUAL_ENV) {
        interpreters.push([
            path.join(process.env.VIRTUAL_ENV, isWindows ? 'Scripts' : 'bin', isWindows ? 'python.exe' : 'python'),
            []
        ])
    }
    if (process.env.CONDA_PREFIX) {
        interpreters.push([path.join(process.env.CONDA_PREFIX, isWindows ? 'python.exe' : 'bin/python'), []])
    }
    interpreters.push(['python', []], ['python3', []])
    if (isWindows) interpreters.push(['py', ['-3']])

    for (const [cmd, prefix] of interpreters) {
        try {
            const reported = execFileSync(cmd, [...prefix, '-c', pyCode], {
                encoding: 'utf8',
                cwd: BASEDIR,
                stdio: ['ignore', 'pipe', 'ignore']
            }).trim()
            if (reported && fs.existsSync(reported)) return reported
        } catch {
            // This interpreter has no onnxruntime, or is not there: the next one answers.
        }
    }
    return null
}

function collectOnnxRuntimeLibrary(outRoot) {
    const source = findFetchedLibrary(BASEDIR) ?? findOnnxRuntimeLibrary()
    if (source === null) {
        logWarn(
            `No ${ONNXRUNTIME_LIBRARY} found: \`npm run fetch-ort\` has not been run, and no ` +
                `interpreter's onnxruntime/capi has one (VIRTUAL_ENV, CONDA_PREFIX, then python on ` +
                `PATH); out/<tag>/lib will not carry it, so \`run\` ` +
                `answers the error value naming what it looked for and tests needing a runtime skip`
        )
        return
    }
    // `$CAMEL_HOME/lib` is one of the two directories ort_library.h names; on Windows it also
    // looks beside the executable, which bin/ already is, so the one copy answers both.
    const libDir = path.join(outRoot, 'lib')
    ensureDir(libDir)
    const destination = path.join(libDir, ONNXRUNTIME_LIBRARY)
    replaceFile(source, destination)
    fs.chmodSync(destination, 0o755)
    logStep(`Bundled ${ONNXRUNTIME_LIBRARY} from ${source}: \`run\` loads it from out/<tag>/lib`)
}

const COLLECT_PRIMARY_TAG = 'latest'

/**
 * A build host runs `-NoBuild` readings of installs it did not build, and each holds a shared lock on
 * the install it reads (`internal/tools/host-slots.sh install-lock`). Writing an install over a reader
 * would give that reading two binaries, so the write waits for the readers to finish. The caller that
 * started this build opened the install's lock file on the descriptor named by
 * `CAMEL_INSTALL_LOCK_FD`, and names the lock tool and the install in `CAMEL_INSTALL_LOCK_TOOL` and
 * `CAMEL_INSTALL_LOCK_DIR`. The lock is taken exclusive on that descriptor and stays with the caller,
 * which turns it into the shared lock of its own reading. A build with no such caller writes at once.
 */
function waitForReadersOfInstall(outRoot) {
    const fd = Number(process.env.CAMEL_INSTALL_LOCK_FD)
    const tool = process.env.CAMEL_INSTALL_LOCK_TOOL
    const installDir = process.env.CAMEL_INSTALL_LOCK_DIR || outRoot
    if (!Number.isInteger(fd) || fd < 3 || !tool) {
        return
    }
    const stdio = ['inherit', 'inherit', 'inherit']
    while (stdio.length < fd) {
        stdio.push('ignore')
    }
    stdio.push(fd)
    const result = spawnSync('bash', [tool, 'install-lock', 'exclusive', String(fd), installDir], { stdio })
    if (result.status !== 0) {
        logWarn(`could not take the install lock on ${installDir}; nothing was written`)
        process.exit(1)
    }
}

/**
 * Remove the build machine from the RUNPATH of the copied install.
 *
 * Every target that links libcamel carries an absolute entry CMake added for the build tree and,
 * for a target linked against a package, the package's link directory. collect copies those files
 * as they are, so an install made this way loads libraries and modules from the build slot that
 * produced it; another build reusing that slot can make those paths resolve to different code, and
 * removing the slot makes the same install fail to load. The installed layout already names what
 * it needs with `$ORIGIN`: tools and modules sit next to `libs/`, so `$ORIGIN` and
 * `$ORIGIN/../libs` are the whole story. The wheel path drops the absolute entries from its own
 * copy for the same reason; the install copy needs the same treatment.
 *
 * The rewrite edits the install copy in place and leaves the build tree runnable. Only ELF files
 * on Linux have a RUNPATH; Windows has none and macOS wheels are sanitized by delocate. The
 * follow-up check makes the rewrite a precondition of the stamp, so an install that still carries
 * an absolute entry is never stamped or copied into a retained install.
 *
 * @param {string} outRoot - the install being collected
 */
function stripInstallBuildRpath(outRoot) {
    if (process.platform !== 'linux') {
        return
    }
    const python = String(process.env.PYTHON || 'python3').trim() || 'python3'
    const script = path.join(BASEDIR, 'scripts', 'strip_build_rpath.py')
    const run = (args) => spawnSync(python, [script, ...args], { cwd: BASEDIR, encoding: 'utf8' })
    const rewrite = run([outRoot])
    if (rewrite.error || rewrite.status !== 0) {
        const detail =
            rewrite.error?.message ||
            `${rewrite.stderr || ''}${rewrite.stdout || ''}`.trim() ||
            `exit ${rewrite.status}`
        throw new Error(`could not strip the install's absolute RUNPATHs with ${python}: ${detail}`)
    }
    if (rewrite.stdout.trim()) {
        console.log(rewrite.stdout.trimEnd())
    }
    const check = run(['--check', outRoot])
    if (check.error || check.status !== 0) {
        const detail =
            check.error?.message ||
            `${check.stderr || ''}${check.stdout || ''}`.trim() ||
            `exit ${check.status}`
        throw new Error(`the install still has an absolute RUNPATH after stripping: ${detail}`)
    }
    if (check.stdout.trim()) {
        logStep(check.stdout.trim())
    }
}

/**
 * Pre-generates the module cache of the installed standard library.
 *
 * The graph builder reads a unit's container from `__cmc__/` beside its source, and under a
 * `--cache-dir` root it reads there first and falls back to the container beside the source
 * (`src/compile/src/cache/unit_cache.cpp#readUnitCache`). The standard library is installed once and
 * is not written to at run time, so its containers are made here by the compiler the install
 * carries, the way a Python install pre-compiles the library's `.pyc` files
 * (`docs/design/modules/cache.cn.md`). One generated program imports every `.cml` the install
 * declares -- the flat modules and the dotted `rulesets/` -- from a temporary directory and with no
 * cache root, so each container lands beside the installed source it describes; every copy of the
 * install (a tag mirror, a retained or fetched install) carries the containers with it, and the
 * compiler fingerprint in them is the one this build's `build-info.json` names.
 *
 * A module whose import fails cannot be imported by any later run either, so its name is dropped
 * from the program and the run is tried again; a pre-generation that still fails says so and leaves
 * the install without those containers. The cache is an optimization, so this never fails the build.
 */
function precompileStdlibCaches(outRoot, tag) {
    const camel = path.join(outRoot, 'bin', isWindows ? 'camel.exe' : 'camel')
    const stdlibDir = path.join(outRoot, 'stdlib')
    if (!fs.existsSync(camel) || !fs.existsSync(stdlibDir)) {
        return
    }
    const names = []
    for (const entry of fs.readdirSync(stdlibDir, { withFileTypes: true })) {
        if (entry.isFile() && entry.name.endsWith('.cml')) {
            names.push(entry.name.slice(0, -'.cml'.length))
        }
    }
    const rulesetsDir = path.join(stdlibDir, 'rulesets')
    if (fs.existsSync(rulesetsDir)) {
        for (const entry of fs.readdirSync(rulesetsDir, { withFileTypes: true })) {
            if (entry.isFile() && entry.name.endsWith('.cml')) {
                names.push(`rulesets.${entry.name.slice(0, -'.cml'.length)}`)
            }
        }
    }
    if (names.length === 0) {
        return
    }
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-stdlib-cache-'))
    try {
        const program = path.join(work, 'precompile.cml')
        const env = { ...process.env, CAMEL_HOME: outRoot }
        // The install's own standard library is the one the containers describe, never one the
        // caller's shell pointed the compiler at.
        delete env.CAMEL_STD_LIB
        const pathKey = Object.keys(env).find((key) => key.toLowerCase() === 'path') ?? 'PATH'
        env[pathKey] = [path.join(outRoot, 'bin'), path.join(outRoot, 'libs'), env[pathKey] ?? '']
            .filter((part, index) => index < 2 || part !== '')
            .join(path.delimiter)
        const dropped = new Set()
        let failed = []
        let done = false
        for (let attempt = 0; attempt < 8 && !done; ++attempt) {
            const imports = names.filter((name) => !dropped.has(name))
            if (imports.length === 0) {
                done = true
                break
            }
            fs.writeFileSync(
                program,
                imports.map((name) => `import ${name}\n`).join('') + '\nfunc main() {}\n'
            )
            const run = spawnSync(camel, [program, 'std::nop'], {
                cwd: work,
                env,
                encoding: 'utf8',
                timeout: 300000,
                maxBuffer: 64 * 1024 * 1024
            })
            if (run.status === 0) {
                done = true
                break
            }
            // A module that cannot be imported names itself in the import's diagnostic; drop it and
            // try the rest again.
            const refused = new Set()
            for (const match of String(run.stderr ?? '').matchAll(/Cannot import module '([^']+)'/g)) {
                if (names.includes(match[1]) && !dropped.has(match[1])) {
                    refused.add(match[1])
                }
            }
            if (refused.size === 0) {
                failed = imports
                break
            }
            for (const name of refused) {
                dropped.add(name)
            }
        }
        if (!done && failed.length === 0) {
            failed = names.filter((name) => !dropped.has(name))
        }
        const written = []
        const countBeside = (dir) => {
            const beside = path.join(dir, '__cmc__')
            if (!fs.existsSync(beside)) return
            for (const entry of fs.readdirSync(beside)) {
                if (entry.endsWith('.cmc')) written.push(path.join(beside, entry))
            }
        }
        countBeside(stdlibDir)
        countBeside(rulesetsDir)
        if (failed.length > 0) {
            logWarn(
                `[collect-out] the standard-library cache was not pre-generated: ` +
                    `${failed.length} module(s) did not compile ` +
                    `(${failed.slice(0, 5).join(', ')}${failed.length > 5 ? ', ...' : ''}); ` +
                    `the install runs without those containers`
            )
        } else {
            logStep(
                `Pre-generated ${written.length} standard-library cache file(s) beside out/${tag}/stdlib` +
                    (dropped.size > 0 ? `; not importable, left without a container: ${[...dropped].join(', ')}` : '')
            )
        }
    } catch (error) {
        logWarn(`[collect-out] the standard-library cache was not pre-generated: ${error.message}`)
    } finally {
        fs.rmSync(work, { recursive: true, force: true })
    }
}

function collect(config, tag) {
    const outRoot = outArtifactRoot(tag)
    waitForReadersOfInstall(outRoot)
    const binDir = outArtifactBin(tag)
    const includeDir = outArtifactInclude(tag)
    const libsDir = outArtifactLibs(tag)
    const stdlibDir = outArtifactStdlib(tag)

    logStep(`Collecting ${config} build artifacts to out/${tag}/`)

    if (fs.existsSync(outRoot)) {
        fs.rmSync(outRoot, { recursive: true })
    }
    ensureDir(outRoot)
    ensureDir(binDir)
    ensureDir(includeDir)
    ensureDir(libsDir)
    ensureDir(stdlibDir)

    // `build/src/tools` since the move: a target's build directory follows its source
    // directory from the top-level `CMakeLists.txt`, and the tools are `src/tools/` now. Both
    // spellings are tried, so a build tree made before the move is still collected.
    const toolsBuildDir = [
        path.join(BASEDIR, 'build', 'src', 'tools'),
        path.join(BASEDIR, 'build', 'tools'),
    ].find((dir) => fs.existsSync(dir))
    // The headers are not in one tree any more: the layout move took the top-level `include/` apart,
    // and which trees hold the public headers is decided by
    // `docs/internals/overview.cn.md`. An exported program needs the facade and the
    // scalar headers of the kernel, the heap headers of the standard library and the kernel's
    // public headers they include.
    const includeSrcs = [
        path.join(BASEDIR, 'src', 'stdlib', 'std', 'cpp', 'include'),
        path.join(BASEDIR, 'src', 'stdlib', 'std', 'include'),
        path.join(BASEDIR, 'src', 'kernel', 'include'),
        path.join(BASEDIR, 'src', 'kernel', 'builtin', 'include')
    ]
    const stdlibSrc = path.join(BASEDIR, 'stdlib')

    if (toolsBuildDir === undefined) {
        logWarn(
            `Build dir not found: ${path.join(BASEDIR, 'build', 'src', 'tools')} (or build/tools), ` +
                'run npm run build|debug|profile first'
        )
        process.exit(1)
    }

    // 复制 tools 下所有子目录的 exe 到 out/tag/bin/
    //
    // The development tools are collected the same way from wherever their source directory put
    // their build directory: `camel-parsecheck` moved to `test/tools/parsecheck/` so
    // its target builds under `build/test/tools/parsecheck/`. The plan that runs it
    // (`feat/parse`) starts `out/latest/bin/camel-parsecheck`, so a build that left it only in the
    // build tree made two cases fail with FileNotFoundError.
    const collectTools = (dir) => {
        if (!fs.existsSync(dir)) return
        for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
            if (!ent.isDirectory()) continue
            const configDir = path.join(dir, ent.name, config)
            if (!fs.existsSync(configDir)) continue
            const files = fs.readdirSync(configDir)
            for (const f of files) {
                const srcPath = path.join(configDir, f)
                if (!fs.statSync(srcPath).isFile()) continue
                const copyExe = isWindows ? f.endsWith('.exe') : !/\.(o|a|obj|d|pdb)$/i.test(f)
                const copyPdb = isWindows && config === 'Debug' && f.endsWith('.pdb')
                if (copyExe || copyPdb) {
                    replaceFile(srcPath, path.join(binDir, f))
                }
            }
        }
    }
    collectTools(toolsBuildDir)
    for (const devTools of [path.join(BASEDIR, 'build', 'test', 'tools')]) {
        collectTools(devTools)
    }

    // 测试启动的可执行文件：`tiles-plan-check` 这一类由模块自己构建、由计划直接启动的检查程序。
    //
    // 每个模块在生成期写一份 `build/camel-test-executables-<...>-<config>.txt`，一行一个
    // `$<TARGET_FILE:...>`，所以这里复制的是构建系统指名的那个文件，而不是某个目录名下相信存在
    // 的东西。启动器读安装（计划运行器把 `CAMEL_HOME/bin` 放进 PATH），不再拼 `build/` 下的路径：
    // 目标的构建目录跟着源码目录走，布局搬过一次之后，旧拼法指向的目录再没有任何东西写入，
    // 而启动失败读起来像检查失败——检查体根本没启动，也就既没绿过也没红过。
    const testExecutableManifests = fs
        .readdirSync(path.join(BASEDIR, 'build'))
        .filter((name) => name.startsWith('camel-test-executables-') && name.endsWith(`-${config}.txt`))
    for (const manifest of testExecutableManifests) {
        const lines = fs.readFileSync(path.join(BASEDIR, 'build', manifest), 'utf-8')
        for (const line of lines.split(/\r?\n/)) {
            const listed = line.trim()
            if (!listed) continue
            if (!fs.existsSync(listed)) {
                logWarn(`${manifest} names ${listed}, and this build wrote no such file`)
                continue
            }
            replaceFile(listed, path.join(binDir, path.basename(listed)))
        }
    }

    // The core: shape (b) is one `libcamel` on every platform; shape (c) is the three component
    // libraries. The static libraries of the three blocks are built in both shapes and installed
    // beside the shared ones, so a consumer can link a closed program against them.
    const coreLibraries = componentSharedEnabled() ? componentLibNames() : [libName]
    let copiedCore = 0
    for (const coreLib of coreLibraries) {
        const builtPath = coreLib === libName ? findBuiltLibcamel(config) : findBuiltSharedLibrary(coreLib, config)
        if (!builtPath) {
            continue
        }
        replaceFile(builtPath, path.join(libsDir, coreLib))
        copiedCore += 1
        // Windows consumers of the runtime bridge link its import library, not the DLL.
        if (isWindows) {
            const importLib = builtPath.replace(/\.dll$/i, '.lib')
            if (fs.existsSync(importLib)) {
                replaceFile(importLib, path.join(libsDir, path.basename(importLib)))
            } else {
                logWarn(`Import library not found: ${importLib}`)
            }
            if (config === 'Debug') {
                const pdbPath = builtPath.replace(/\.dll$/i, '.pdb')
                if (fs.existsSync(pdbPath)) {
                    replaceFile(pdbPath, path.join(libsDir, path.basename(pdbPath)))
                }
            }
        }
    }
    if (copiedCore === 0) {
        logWarn(`No core library found under build/ for ${config} (looked for ${coreLibraries.join(', ')})`)
    }
    let copiedStatic = 0
    for (const staticLib of componentStaticLibNames()) {
        const builtPath = findBuiltSharedLibrary(staticLib, config)
        if (!builtPath) {
            logWarn(`No static component library found under build/ for ${config}: ${staticLib}`)
            continue
        }
        replaceFile(builtPath, path.join(libsDir, staticLib))
        copiedStatic += 1
    }
    if (copiedStatic !== componentStaticLibNames().length) {
        logWarn(`Copied ${copiedStatic} of ${componentStaticLibNames().length} static component libraries`)
    }

    // Module static libraries are collected from the manifest the configure wrote, in the same way
    // the `.cmo` files are: a retired module's archive left in the build tree must not be installed.
    const moduleStaticLibs = moduleStaticFiles(config)
    for (const staticLib of moduleStaticLibs) {
        replaceFile(staticLib, path.join(libsDir, path.basename(staticLib)))
    }
    if (moduleStaticLibs.length === 0) {
        logWarn(`No static module libraries found under build/ for ${config}`)
    }

    // The link graph `std::cpp` reads to take a module's LINK_MODULES closure, and the fmt archive
    // the static Camel archives reference. Both are written by the configure/build rather than
    // hand-kept: a generated program that links statically needs the graph at translation time and
    // fmt at the link, and an installation without them would fail after the translation had
    // succeeded.
    const moduleLinkTable = path.join(BASEDIR, 'build', `camel-module-links-${config}.txt`)
    if (fs.existsSync(moduleLinkTable)) {
        replaceFile(moduleLinkTable, path.join(libsDir, 'camel-module-links.txt'))
    } else {
        logWarn(`No module link table found at ${moduleLinkTable}`)
    }
    const linkSupport = path.join(BASEDIR, 'build', `camel-link-support-${config}.txt`)
    if (fs.existsSync(linkSupport)) {
        const supportLib = fs.readFileSync(linkSupport, 'utf-8').trim()
        if (supportLib && fs.existsSync(supportLib)) {
            replaceFile(supportLib, path.join(libsDir, isWindows ? 'fmt.lib' : 'libfmt.a'))
        } else {
            logWarn(`The link support manifest names no existing fmt archive: ${supportLib}`)
        }
    } else {
        logWarn(`No link support manifest found at ${linkSupport}`)
    }

    collectCxxRuntimeLibrary(libsDir)
    collectOnnxRuntimeLibrary(outRoot)

    // `bin/camel` is the binary itself (no launcher in front of it, so a start pays nothing for the
    // check). The loader is asked once, here, whether this install's C++ runtime is new enough; see
    // scripts/cxx-runtime-guard.mjs.
    const verdict = cxxRuntimeVerdict(binDir)
    if (verdict !== null) {
        logWarn(verdict)
        process.exit(1)
    }

    // Python runtime DLLs: src/stdlib/sdks/python3xx/ (sync-python-sdks); else venv / conda / python on PATH.
    if (process.platform === 'win32') {
        const dlls = collectPythonRuntimeDlls(BASEDIR)
        if (dlls.length === 0) {
            logWarn(
                'No Python runtime DLL found. Run sync-python-sdks into src/stdlib/sdks/, or activate a venv with python3xx.dll discoverable.'
            )
        }
        for (const dllPath of dlls) {
            const dllName = path.basename(dllPath)
            replaceFile(dllPath, path.join(libsDir, dllName))
        }
    }

    // The Python binding: the CPython extension module, next to libs/ so the runpath
    // `$ORIGIN/../libs` the build wrote finds libcamel in both layouts. Absent whenever the
    // configure found no Python development files, which is not a warning: the rest of the
    // install is complete without it.
    //
    // The file is the one the build names: src/bindings/python/CMakeLists.txt writes
    // `$<TARGET_FILE:camel_python_ext>` into `build/camel-python-outputs-<config>.txt` at generate
    // time, and the target's output directory is `${PROJECT_BINARY_DIR}/python` — `build/python/`.
    //
    // Scanning directories for it was wrong in a way no reading could show. A target's binary
    // directory follows its source directory, and `build/src/stdlib/python` exists in every build
    // (it holds that module's `.cmo`), so a scan that took the first directory that exists took
    // this one, found no extension in it, and installed an empty `out/<tag>/python/`. The two
    // binding entries then skipped for want of a module the build had produced one directory away.
    // The scan is kept for a build tree configured before that manifest existed, and it names both
    // spellings the layout has had.
    const pythonDir = outArtifactPython(tag)
    const extensionManifest = path.join(BASEDIR, 'build', `camel-python-outputs-${config}.txt`)
    if (fs.existsSync(extensionManifest)) {
        ensureDir(pythonDir)
        for (const line of fs.readFileSync(extensionManifest, 'utf-8').split(/\r?\n/)) {
            const listed = line.trim()
            if (!listed) continue
            if (!fs.existsSync(listed)) {
                logWarn(`${path.basename(extensionManifest)} names ${listed}, and this build wrote no such file`)
                continue
            }
            replaceFile(listed, path.join(pythonDir, path.basename(listed)))
        }
    } else {
        const pythonBuildDir = [
            path.join(BASEDIR, 'build', 'src', 'stdlib', 'python', config),
            path.join(BASEDIR, 'build', 'src', 'stdlib', 'python'),
            path.join(BASEDIR, 'build', 'python', config),
            path.join(BASEDIR, 'build', 'python')
        ].find((dir) => fs.existsSync(dir))
        if (pythonBuildDir !== undefined) {
            ensureDir(pythonDir)
            for (const f of fs.readdirSync(pythonBuildDir)) {
                const srcPath = path.join(pythonBuildDir, f)
                if (!fs.statSync(srcPath).isFile()) continue
                if (!isPythonExtensionName(f)) continue
                replaceFile(srcPath, path.join(pythonDir, f))
            }
        }
    }

    for (const includeSrc of includeSrcs) {
        if (!fs.existsSync(includeSrc)) {
            // Said out loud: a tree that is not there is named here, because a build that lost it
            // fails later on
            // `camel/rt.h` with no hint of why.
            logWarn(`[collect-out] include tree missing: ${includeSrc}`)
            continue
        }
        fs.cpSync(includeSrc, includeDir, { recursive: true })
    }

    // The declarations live in one directory since the move: `src/stdlib/`, with
    // `<name>.cml` for a module written in Camel, `src/stdlib/<name>/signatures/<name>.cml` for the
    // computed half of a C++ module beside its C++, and `prelude.cml`/`std.cml` for the two that have
    // no module of their own. The install keeps the shape the module search path reads, which is not
    // the shape the sources have: a declaration installs flat (`stdlib/tensor.cml`), a module's
    // computed half is merged into the one `stdlib/signatures/`, and `rulesets/` keeps its name --
    // it is the dotted prefix of `rulesets.jvp`, not a module, and installing `jvp.cml` at the root
    // made every `rulesets.jvp` import fail with "Module 'rulesets.jvp' not found".
    //
    // Only `.cml` of the library is installed. The C++ beside it is compiled into the `.cmo` below,
    // and a directory with no `.cml` in it holds no declaration; copying the sources into the install
    // is what the assembly this replaces did, and `stdlib/` is on the module search path.
    const stdlibSource = path.join(BASEDIR, 'src', 'stdlib')
    if (fs.existsSync(stdlibSource)) {
        const walk = (dir, relative) => {
            for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
                const abs = path.join(dir, entry.name)
                const rel = relative === '' ? entry.name : `${relative}/${entry.name}`
                if (entry.isDirectory()) {
                    walk(abs, rel)
                    continue
                }
                if (!entry.isFile() || !entry.name.endsWith('.cml')) continue
                // A declaration installs flat unless it lives in a subtree that keeps its name: the
                // `signatures/` of a module (merged into one directory) and the dotted `rulesets/`.
                const parts = rel.split('/')
                const target = parts.includes('signatures')
                    ? path.join(stdlibDir, 'signatures', entry.name)
                    : parts.length === 1
                      ? path.join(stdlibDir, entry.name)
                      : path.join(stdlibDir, ...parts)
                fs.mkdirSync(path.dirname(target), { recursive: true })
                replaceFile(abs, target)
            }
        }
        walk(stdlibSource, '')
    }
    if (fs.existsSync(stdlibSrc)) {
        fs.cpSync(stdlibSrc, stdlibDir, { recursive: true })
    }
    // The `.cmo` files this configure builds, from CMake's manifest. Never scan
    // build/{libs,modules} for them: a module that was renamed or removed leaves its artifact
    // behind, and copying that forward is how a retired name kept resolving.
    const moduleFiles = moduleCmoFiles(config)
    const installedCmo = new Set()
    for (const src of moduleFiles) {
        const name = path.basename(src)
        replaceFile(src, path.join(stdlibDir, name))
        installedCmo.add(name)
        const pdb = src.replace(/\.cmo$/, '.pdb')
        if (fs.existsSync(pdb)) {
            replaceFile(pdb, path.join(stdlibDir, path.basename(pdb)))
        }
    }
    // A module can stand for the same engine under a dotted, explicit name: `std.cxx.autodiff` is
    // the autodiff engine whose declaration module is the `.cml` copied above, and the `.cmo` beside
    // it is the engine's one binary. The loader resolves a dotted name to
    // `<stdlib>/<components>.cmo`, so the copy lands in the directory that name names; its
    // declaration module inherits the implementation's exports and protocols (context.cpp, 9.4).
    // On Linux the copy reaches its `transforms.cmo` dependency through the extra `$ORIGIN/../..`
    // path the module is linked with (src/stdlib/autodiff/CMakeLists.txt); the other systems search
    // the engine's own directory for a sibling module, so transforms is copied beside it there.
    const moduleAliases = new Map([['std/cxx/autodiff.cmo', 'autodiff.cmo']])
    if (process.platform !== 'linux') moduleAliases.set('std/cxx/transforms.cmo', 'transforms.cmo')
    for (const [relativeTarget, source] of moduleAliases) {
        const target = path.join(stdlibDir, ...relativeTarget.split('/'))
        const from = path.join(stdlibDir, source)
        if (installedCmo.has(source)) {
            fs.mkdirSync(path.dirname(target), { recursive: true })
            replaceFile(from, target)
        } else if (fs.existsSync(target)) {
            fs.rmSync(target)
        }
    }
    // stdlib/ is copied verbatim above, so a stale `.cmo` still in the source tree would land in
    // the install, and out/<tag>/stdlib is on the module search path. The install is exactly the
    // set the build produced: anything else would be a module that no longer exists.
    for (const f of fs.readdirSync(stdlibDir)) {
        if (!f.endsWith('.cmo') || installedCmo.has(f)) continue
        fs.rmSync(path.join(stdlibDir, f))
        logWarn(`Removed stale out/${tag}/stdlib/${f}: no module of that name is built`)
    }

    // Copy Python bridge libraries to out/<tag>/libs for runtime routing. The name carries the
    // platform: `py_bridge310.dll` on Windows, `libpy_bridge310.so` / `.dylib` elsewhere -- and the
    // loader asks for exactly that name inside `libs/` (`bridgeFileNameForTag` in
    // src/kernel/core/module/dynamic.cpp), so a Linux host that built its bridge still failed to find it
    // while only the Windows spelling was collected here.
    //
    // The bridge's build directory follows its module: `build/src/stdlib/python` after the move into
    // `src/stdlib`, `build/lib/python` while the module lived in `lib/python`, `build/modules/python` before
    // the layout move. All three are tried so one script collects any of those trees -- `existsSync`
    // turning a wrong guess into "no bridge" is exactly how a build that produced one installs
    // without it.
    const bridgeDir = [
        path.join(BASEDIR, 'build', 'src', 'stdlib', 'python', config),
        path.join(BASEDIR, 'build', 'lib', 'python', config),
        path.join(BASEDIR, 'build', 'modules', 'python', config),
    ].find((dir) => fs.existsSync(dir))
    if (bridgeDir !== undefined) {
        const files = fs.readdirSync(bridgeDir)
        for (const f of files) {
            const lower = f.toLowerCase()
            const isBridge = lower.startsWith('py_bridge') || lower.startsWith('libpy_bridge')
            const isLibrary =
                lower.endsWith('.dll') ||
                lower.endsWith('.pdb') ||
                lower.endsWith('.so') ||
                lower.endsWith('.dylib')
            if (isBridge && isLibrary) {
                replaceFile(path.join(bridgeDir, f), path.join(libsDir, f))
            }
        }
    }

    try {
        stripInstallBuildRpath(outRoot)
    } catch (err) {
        // A half-rewritten install is not an install: remove it rather than leave it for the next
        // reader as `out/latest` with the stamp absent, and let the build fail without a retained
        // copy. The mirror step below is never reached.
        logFail(err.message)
        fs.rmSync(outRoot, { recursive: true, force: true })
        process.exit(1)
    }

    logDone(`Artifacts collected to out/${tag}/`)

    // The stamp the `-NoBuild` guard compares against. Written by the build, not by the runner: an
    // install made by `npm run build` on this machine, in a release tarball or on the Linux host all
    // carry it, and a collect that died leaves no stamp for an install it did not finish.
    writeBuildInfo(config, tag)

    // The standard library's containers are part of the install: the compiler this install carries
    // writes them beside the installed sources after the stamp they name, so the tag mirrors below
    // and every copy of the install carry them along with the sources they describe.
    precompileStdlibCaches(outRoot, tag)

    // Only the Release tree is the installation a tag names; the Debug tree is a local test
    // artifact and must not become a release mirror.
    if (tag !== COLLECT_PRIMARY_TAG) {
        return
    }
    const tagsAtHead = getGitTagsAtHead()
    for (const mirrorTag of tagsAtHead) {
        if (mirrorTag === COLLECT_PRIMARY_TAG) {
            continue
        }
        const mirrorRoot = outArtifactRoot(mirrorTag)
        logStep(`Mirroring out/${COLLECT_PRIMARY_TAG}/ to out/${mirrorTag}/`)
        if (fs.existsSync(mirrorRoot)) {
            fs.rmSync(mirrorRoot, { recursive: true })
        }
        fs.cpSync(outRoot, mirrorRoot, { recursive: true })
        // The mirror is the same install under another name; its stamp must name its own tag so a
        // guard run against out/<tag> reports where it looked.
        writeBuildInfo(config, mirrorTag)
        logDone(`Mirrored to out/${mirrorTag}/`)
    }
}

const arg = process.argv[2] || 'build'
const entry = CONFIG_MAP[arg]
if (!entry) {
    logWarn(`Unknown config "${arg}", using Release. Valid: build, debug, profile`)
}
collect(entry ? entry.config : CONFIG_MAP.build.config, sanitizeTag(entry ? entry.tag : CONFIG_MAP.build.tag))
