// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import { execSync, spawnSync } from 'child_process'
import { createHash } from 'crypto'
import fs from 'fs'
import path from 'path'
import { fileURLToPath } from 'url'
import { compiledTestToolRoots, testCaseSourceRoots } from './lib/build-info-test-sources.mjs'

const __filename = fileURLToPath(import.meta.url)
export const BASEDIR = path.dirname(path.dirname(__filename))

const isWindows = process.platform === 'win32'
export const executableName = `camel${isWindows ? '.exe' : ''}`
export const libName = isWindows
    ? 'libcamel.dll'
    : process.platform === 'darwin'
        ? 'libcamel.dylib'
        : 'libcamel.so'

// The library each component of `cmake/components.json` builds in the component shape
// (`camel-kernel`, `camel-std`, `camel-compiler`; cmake/components.cmake), in the table's order.
// Read from the table, as the build reads it, so that the two cannot list different libraries. Read when
// asked and not when this file loads: a copy of the tools alone, without `cmake/`, loads it too.
const componentNames = () => JSON.parse(
    fs.readFileSync(path.join(BASEDIR, 'cmake', 'components.json'), 'utf8'),
).components.map(({ name }) => name)

export const componentLibNames = () => componentNames().map((name) => {
    const base = `camel-${name}`
    return isWindows ? `${base}.dll` : process.platform === 'darwin' ? `${base}.dylib` : `${base}.so`
})

// The static archive of each component, built in both shapes. Unix `libcamel-<name>.a`, Windows
// `camel-<name>-static.lib`; the Windows name keeps the archive apart from a DLL's import library.
export const componentStaticLibNames = () => componentNames().map((name) =>
    isWindows ? `camel-${name}-static.lib` : `libcamel-${name}.a`,
)

const colors = {
    reset: '\x1b[0m',
    cyan: '\x1b[36m',
    yellow: '\x1b[33m',
    green: '\x1b[32m',
    red: '\x1b[31m'
}

export function logStep(message) {
    console.log(`${colors.cyan}[STEP]${colors.reset} ${message}`)
}

export function logDone(message) {
    console.log(`${colors.green}[DONE]${colors.reset} ${message}`)
}

export function logWarn(message) {
    console.log(`${colors.yellow}[WARN]${colors.reset} ${message}`)
}

export function logFail(message) {
    console.error(`${colors.red}[FAIL]${colors.reset} ${message}`)
}

export function runCommand(command, options = {}) {
    try {
        logStep(`Running: ${command}`)
        execSync(command, { stdio: 'inherit', ...options })
    } catch (error) {
        logFail(`Error executing command: ${command}\n${error}`)
        process.exit(1)
    }
}

/** Windows: 避免 node_modules/.bin/rc 被 CMake 当作 Resource Compiler，将含 node_modules 的 PATH 项移到末尾 */
export function getCmakeEnv() {
    if (process.platform !== 'win32') return undefined
    const pathParts = (process.env.PATH || '').split(path.delimiter)
    const normal = pathParts.filter((p) => !p.includes('node_modules'))
    const nodeParts = pathParts.filter((p) => p.includes('node_modules'))
    if (nodeParts.length === 0) return undefined
    return { ...process.env, PATH: [...normal, ...nodeParts].join(path.delimiter) }
}

/** 显式指定 Clang，避免 CMake/Conan 在 CI 或本地误选 GCC/MSVC。 */
export function getCmakeClangFlags() {
    if (process.platform === 'win32') {
        return '-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_RC_COMPILER=llvm-rc'
    }
    return '-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++'
}

/**
 * ccache 作为编译器启动器，只在 `CAMEL_USE_CCACHE=1` 时启用（CI 的缓存步骤会设置它，并保证
 * `ccache` 在 PATH 上）。默认关闭：本机的构建产物不该悄悄依赖一个额外的缓存目录，而当 ccache
 * 不可用时（版本不认识、缓存目录不可写）构建仍必须以正确的结果完成，故探测失败只告警。
 * @returns {string} 传给 cmake 的 `-D` 参数，空串表示不用
 */
export function getCmakeCcacheFlags() {
    if (process.env.CAMEL_USE_CCACHE !== '1') {
        return ''
    }
    const ccache = process.platform === 'win32' ? 'ccache.exe' : 'ccache'
    const probe = spawnSync(ccache, ['--version'], { encoding: 'utf8' })
    if (probe.status !== 0) {
        logWarn(`CAMEL_USE_CCACHE=1 but ${ccache} did not run; building without it`)
        return ''
    }
    return `-DCMAKE_C_COMPILER_LAUNCHER=${ccache} -DCMAKE_CXX_COMPILER_LAUNCHER=${ccache}`
}

/**
 * The configure flags that put every compile and every link through ccache, when ccache is on: the
 * launchers below are the whole of the wrapper. A build no longer wraps each unit in a ticket of its
 * own -- its width is fixed and the slot it holds is what bounds how many builds are on the host -- so
 * nothing here decides when a unit compiles from what else the machine is doing.
 * @param {string} ccacheFlags what getCmakeCcacheFlags returned
 * @returns {string} the launcher flags to configure with
 */
export function getCmakeLauncherFlags(ccacheFlags) {
    return ccacheFlags
}

/**
 * `conan install` 要覆盖哪些 build_type，来自 `CAMEL_CONAN_BUILD_TYPES`（逗号分隔，默认三种）。
 * 一个只构建 Release 的 CI job 只要 Release：Debug 与 RelWithDebInfo 的头文件与库没人读，
 * 在 Windows 上却要为每种配置各构建一遍依赖。
 * @returns {string[]}
 */
export function conanBuildTypes() {
    const known = ['Release', 'Debug', 'RelWithDebInfo']
    const raw = process.env.CAMEL_CONAN_BUILD_TYPES
    if (!raw) {
        return known
    }
    const wanted = raw
        .split(',')
        .map((part) => part.trim())
        .filter(Boolean)
    const unknown = wanted.filter((type) => !known.includes(type))
    if (unknown.length > 0) {
        throw new Error(
            `CAMEL_CONAN_BUILD_TYPES has ${unknown.join(', ')}; the known build types are ${known.join(', ')}`
        )
    }
    return wanted
}

/**
 * 为 `conanBuildTypes()` 里的每种配置执行 `conan install`。Ninja Multi-Config 的工程需要同一棵
 * `build/` 里有各配置的依赖，因此这里的集合必须覆盖工程会构建的配置。
 * @param {string[]} [buildTypes] - 覆盖 `CAMEL_CONAN_BUILD_TYPES`
 */
export function conanInstall(buildTypes = conanBuildTypes()) {
    for (const buildType of buildTypes) {
        const settings = buildType === 'Release' ? '' : ` --settings=build_type=${buildType}`
        runCommand(`conan install . --output-folder=build --build=missing${settings}`, { cwd: BASEDIR })
    }
}

/**
 * `conan install` 写进 `build/` 的产出，一项一项列出来：toolchain、每个依赖的 CMakeDeps 入口文件，
 * 以及入口文件 `include()` 的 target 文件。
 *
 * 名字是 conan 2.33.0 在这棵树上**实际写出来的**（`build/` 里抄的，不是照包名猜的，见
 * internal/collab/references/host-build.cn.md）：`fmt` / `httplib` / `nlohmann_json` / `pybind11`
 * 是小写开头加 `-config.cmake`，而 `GTest` 保留大写、写成 `GTestConfig.cmake`，`GTest` 还另有一份
 * 模块模式的 `FindGTest.cmake`。
 *
 * 它的唯一用途是决定"要不要重跑 `conan install`"。conan 若改了命名，代价是每次构建多跑一遍
 * install（命中本地缓存，秒级），不是构建出错；判据宁可严一点。
 */
const CONAN_OUTPUTS = [
    'conan_toolchain.cmake',
    'fmt-config.cmake',
    'fmtTargets.cmake',
    'httplib-config.cmake',
    'httplibTargets.cmake',
    'GTestConfig.cmake',
    'GTestTargets.cmake',
    'FindGTest.cmake',
    'nlohmann_json-config.cmake',
    'nlohmann_jsonTargets.cmake',
    'pybind11-config.cmake',
    'pybind11Targets.cmake'
]

/**
 * 缺失的 `conan install` 产出（空数组 = 齐全）。
 *
 * 这里替换过一条旧判据：`build/conan_toolchain.cmake` 存在就跳过 `conan install`。那条判据在
 * `build/` 只丢了一个依赖的 `*-config.cmake` 时说"齐全"，于是 configure 停在 `find_package()`
 * 上，而且**不会自愈**——删掉整个 `build/` 才能重来。
 */
export function conanOutputsMissing() {
    const buildDir = path.join(BASEDIR, 'build')
    return CONAN_OUTPUTS.filter((name) => !fs.existsSync(path.join(buildDir, name)))
}

export function removeDir(dir) {
    if (fs.existsSync(dir)) {
        fs.rmSync(dir, { recursive: true, force: true })
        console.log(`Removed directory: ${dir}`)
    }
}

export function copyFile(src, dest) {
    fs.copyFileSync(src, dest)
    // console.log(`Copied: ${src} to ${dest}`)
}

export function copyDir(src, dest) {
    if (!fs.existsSync(dest)) {
        fs.mkdirSync(dest, { recursive: true })
    }
    fs.readdirSync(src).forEach((file) => {
        const srcFile = path.join(src, file)
        const destFile = path.join(dest, file)
        if (fs.lstatSync(srcFile).isDirectory()) {
            copyDir(srcFile, destFile)
        } else {
            copyFile(srcFile, destFile)
        }
    })
}

function walkForFile(rootDir, fileName, maxDepth, matches, depth = 0) {
    if (depth > maxDepth || !fs.existsSync(rootDir)) {
        return
    }
    for (const ent of fs.readdirSync(rootDir, { withFileTypes: true })) {
        const fullPath = path.join(rootDir, ent.name)
        if (ent.isFile()) {
            if (ent.name === fileName) {
                matches.push(fullPath)
            }
            continue
        }
        if (ent.isDirectory()) {
            // Object and dependency directories cannot contain the final shared library artifact.
            if (ent.name === 'CMakeFiles' || ent.name.endsWith('.dir')) {
                continue
            }
            walkForFile(fullPath, fileName, maxDepth, matches, depth + 1)
        }
    }
}

/**
 * Resolve a built shared library across generator/platform-specific output layouts. Multi-config
 * generators do not guarantee a top-level target lands under build/<Config>/.
 *
 * @param {string} fileName
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @returns {string}
 */
export function findBuiltSharedLibrary(fileName, config) {
    const buildRoot = path.join(BASEDIR, 'build')
    const candidates = [
        path.join(buildRoot, config, fileName),
        path.join(buildRoot, fileName),
        path.join(buildRoot, 'src', config, fileName),
        path.join(buildRoot, 'src', fileName)
    ]
    for (const candidate of candidates) {
        if (fs.existsSync(candidate)) {
            return candidate
        }
    }

    const matches = []
    walkForFile(buildRoot, fileName, 4, matches)
    if (matches.length === 0) {
        return ''
    }

    const scored = matches
        .map((fullPath) => {
            const rel = path.relative(buildRoot, fullPath)
            const parts = rel.split(path.sep)
            const hasConfigDir = parts.includes(config)
            return {
                fullPath,
                score: (hasConfigDir ? 0 : 100) + parts.length
            }
        })
        .sort((a, b) => a.score - b.score || a.fullPath.localeCompare(b.fullPath))

    return scored[0].fullPath
}

/**
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @returns {string}
 */
export function findBuiltLibcamel(config) {
    return findBuiltSharedLibrary(libName, config)
}

/**
 * CMake 在 configure 时写出的模块清单：每个配置一份，每行一个本次会构建的 `.cmo`
 * 绝对路径。见顶层 `CMakeLists.txt` 末尾的 `file(GENERATE)`。
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 */
export function moduleManifestPath(config) {
    return path.join(BASEDIR, 'build', `camel-module-outputs-${config}.txt`)
}

/**
 * 本次 configure 会构建的 `.cmo` 文件（绝对路径），按清单顺序返回其中已存在的那些。
 *
 * 清单是唯一权威：目录扫描会把“模块改名/删除后留在 build/ 里的旧 `.cmo`”一起收进安装，
 *  于是旧名仍然可导入。旧构建树没有清单时这里报错而不是退回到扫描——退回等于把缺陷
 * 原样保留。
 *
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @returns {string[]}
 */
export function moduleCmoFiles(config) {
    const manifest = moduleManifestPath(config)
    if (!fs.existsSync(manifest)) {
        throw new Error(
            `module manifest not found: ${path.relative(BASEDIR, manifest)}; ` +
                'configure and build this tree first (the manifest is written at configure time)'
        )
    }
    const files = []
    for (const line of fs.readFileSync(manifest, 'utf-8').split(/\r?\n/)) {
        const file = line.trim()
        // A configuration that was never built has its manifest but no files yet; only the
        // modules that were actually linked are installed.
        if (file && fs.existsSync(file)) {
            files.push(file)
        }
    }
    return files
}

/**
 * CMake 在 configure 时写出的模块静态库清单：每个配置一份，每行一个本次会构建的模块静态库
 * 绝对路径。只列非 TEST_ONLY 模块，与 `.cmo` 清单同一组模块。
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 */
export function moduleStaticManifestPath(config) {
    return path.join(BASEDIR, 'build', `camel-module-static-outputs-${config}.txt`)
}

/**
 * 本次 configure 会构建的模块静态库（绝对路径），按清单顺序返回其中已存在的那些。
 * 清单是唯一权威：模块改名或删除后留在 build 里的旧静态库不能被收进安装。
 *
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @returns {string[]}
 */
export function moduleStaticFiles(config) {
    const manifest = moduleStaticManifestPath(config)
    if (!fs.existsSync(manifest)) {
        throw new Error(
            `module static manifest not found: ${path.relative(BASEDIR, manifest)}; ` +
                'configure and build this tree first (the manifest is written at configure time)'
        )
    }
    const files = []
    for (const line of fs.readFileSync(manifest, 'utf-8').split(/\r?\n/)) {
        const file = line.trim()
        if (file && fs.existsSync(file)) {
            files.push(file)
        }
    }
    return files
}

/**
 * collect-out 主写入 `out/latest/`；若有 tag 则另镜像 `out/<tag>/`。与 pypi-rollup 读取路径须一致。
 * @param {string} tag - 通常为 "latest"（collect-out 主输出）或 CAMEL_PYPI_TAG 指定的镜像目录名
 */
export function outArtifactRoot(tag) {
    return path.join(BASEDIR, 'out', tag)
}

export function outArtifactBin(tag) {
    return path.join(outArtifactRoot(tag), 'bin')
}

export function outArtifactLibs(tag) {
    return path.join(outArtifactRoot(tag), 'libs')
}

export function outArtifactStdlib(tag) {
    return path.join(outArtifactRoot(tag), 'stdlib')
}

export function outArtifactInclude(tag) {
    return path.join(outArtifactRoot(tag), 'include')
}

/**
 * The CPython extension module of the Python binding: `out/<tag>/python/`. It is beside
 * `libs/` so the runpath `$ORIGIN/../libs` the build wrote finds libcamel here and in the wheel,
 * where the whole install lives under `camel/.cmlenv/`.
 * @param {string} tag
 */
export function outArtifactPython(tag) {
    return path.join(outArtifactRoot(tag), 'python')
}

/**
 * 当前 commit 若有 git tag 则返回其中一个，否则 "latest"。
 * 注意：collect-out 主写入固定为 out/latest/；本函数仍可用于其它需「取一个代表 tag」的场景。
 */
export function getTag() {
    const tags = getGitTagsAtHead()
    if (tags.length > 0) return tags[0]
    return 'latest'
}

/** 指向当前 HEAD 的所有 git tag（可能为空、可能多个），顺序与 `git tag` 一致 */
export function getGitTagsAtHead() {
    try {
        const out = execSync('git tag -l --points-at HEAD', {
            cwd: BASEDIR,
            encoding: 'utf-8'
        })
            .trim()
            .split(/\s+/)
            .filter(Boolean)
        return out
    } catch {
        return []
    }
}

/** 供 build/debug/profile 使用：git describe 生成版本后缀 */
export function getGitVersion() {
    try {
        const output = execSync('git describe --tags --always --dirty', {
            cwd: BASEDIR,
            stdio: ['ignore', 'pipe', 'ignore'],
            encoding: 'utf-8'
        })
            .trim()
            .replace(/-/g, '_')
        return `${output}`
    } catch {
        return ''
    }
}

/**
 * `BUILD_FOOTPRINT` names the build in `camel --version`. It used to be the wall clock of every
 * configure, and because src/tools/camel-cli and src/tools/debugger compile it into a generated header,
 * every reconfigure recompiled config.cpp (17 s) and repl.cpp (15 s) even when not one byte of the
 * tree had moved: a gate re-run on an unchanged tree paid 43 s of rebuild for a new timestamp.
 *
 * It is now a function of the tree and of nothing else: the first 12 hex digits of the build key
 * (configuration, option flags and the source fingerprint, hashed together) plus the `git describe`
 * marker when git answers. Two properties follow, and both are what a reader of a reading needs:
 *
 *   * the same build prints the same stamp -- in a checkout that was built last week, in one
 *     rebuilt from scratch, and in a worktree that never saw the earlier build, because the stamp
 *     does not depend on `build/` surviving. A stamp minted from a timestamp named the *moment a
 *     configure happened*, so a rebuild of unchanged sources either kept an old time or got a new
 *     one; either way it was not a name for the build.
 *   * a different build prints a different stamp -- other sources, another configuration or another
 *     option set -- and the difference is visible in the string itself, not only in
 *     `build/footprint.json` on the machine that built it.
 *
 * `build/footprint.json` stays: it records which content a configure stamped (`key`, `fingerprint`,
 * `writtenAt`), which is what the log and the `-NoBuild` guard read. It is a record of the build,
 * not the source of the stamp.
 */
export function pinnedFootprint(config, cmakeOptionFlags, gitVersion, root = BASEDIR, fingerprint = sourceFingerprint(root)) {
    const pinPath = path.join(root, 'build', 'footprint.json')
    const key = createHash('sha256')
        .update(config)
        .update('\0')
        .update(cmakeOptionFlags)
        .update('\0')
        .update(fingerprint.hash)
        .digest('hex')
    // The stamp itself, computed before the pin is read: it is a function of the build, so a pin that
    // disagrees with it (a `build/` left by an older rule, a checkout copied from another machine)
    // cannot rename the build.
    const footprint = key.slice(0, 12) + (gitVersion ? `_${gitVersion}` : '')
    let pinned = null
    try {
        const pin = JSON.parse(fs.readFileSync(pinPath, 'utf-8'))
        if (pin.key === key && pin.footprint === footprint) {
            pinned = pin
        }
    } catch {
        // No pin yet (first configure, or build/ was removed): recorded below.
    }
    if (pinned) {
        logStep(`Footprint ${footprint} reused: sources, configuration and options unchanged`)
        return footprint
    }
    fs.mkdirSync(path.dirname(pinPath), { recursive: true })
    fs.writeFileSync(
        pinPath,
        JSON.stringify(
            { key, footprint, fingerprint: fingerprint.hash, writtenAt: new Date().toISOString() },
            null,
            2
        ) + '\n'
    )
    logStep(`Footprint ${footprint} stamped: sources, configuration or options changed`)
    return footprint
}

/**
 * 执行 Conan 检查、CMake 配置与构建。
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @param {string} cmakeOptionFlags - 来自 getCmakeOptionFlags() 的 -D 参数
 */
export function runCmakeBuild(config, cmakeOptionFlags) {
    process.chdir(BASEDIR)
    // The diagnostic numbers are assigned in src/kernel/diagnostics/registry.tsv and the headers and
    // message tables are generated from it, so a build compiles what those files say -- and they are
    // generated, tracked files, which is what makes them the one place where "the tree I tested is
    // the commit" can quietly stop being true. Check, never generate: `--generate` here repaired a
    // stale table inside the build, and CMake's own --check (a dependency of libcamel_objects) then
    // read the repaired tree, so a commit whose `semantic.cpp` did not match its `registry.tsv`
    // built green. The build rewrote
    // src/kernel/core/error/diagnostics/messages/semantic.cpp (md5 045daa5c24fc5e09ebda443da85f5810
    // -> a5a331016f37621247627e8071273ce7, the four lines of `ForRequiresIterable`) and then compiled
    // that copy, while `--check` on the same commit was red. A declaration with no number yet is red
    // here like any other disagreement, and the fix is a deliberate `--write` whose emitted diff is
    // committed -- the number is a published value, not a build artifact.
    try {
        execSync('node scripts/diagnostics-catalog.mjs --check', { cwd: BASEDIR, stdio: 'inherit' })
    } catch {
        logFail(
            'The diagnostics registry and the generated code tables disagree, and a build must ' +
                'compile the tables the commit carries, so nothing was regenerated. Run ' +
                '`node scripts/diagnostics-catalog.mjs --write`, read the emitted diff, and commit it.'
        )
        process.exit(1)
    }
    const buildDir = path.join(BASEDIR, 'build')
    // 判据是"`conan install` 的产出齐全"，不是"toolchain 在"。只丢一份依赖的 `*-config.cmake` 时
    // 后者说齐全，configure 却停在 `find_package()`，而且永远不会自己回来。
    const missingConanOutputs = conanOutputsMissing()
    if (missingConanOutputs.length > 0) {
        logStep(
            `build/ is missing ${missingConanOutputs.join(', ')} of the ${CONAN_OUTPUTS.length} files conan install writes, running conan install...`
        )
        conanInstall()
    }
    process.chdir(buildDir)

    const gitVersion = getGitVersion()
    const cmakeEnv = getCmakeEnv()
    const clangFlags = getCmakeClangFlags()
    const ccacheFlags = getCmakeCcacheFlags()
    const fingerprint = sourceFingerprint()
    const BUILD_FOOTPRINT = pinnedFootprint(
        config,
        `${cmakeOptionFlags} ${clangFlags} ${ccacheFlags} ${process.env.CAMEL_USE_CCACHE || ''}`,
        gitVersion,
        BASEDIR,
        fingerprint
    )
    const touched = touchChangedSources(BASEDIR, fingerprint, buildDir)
    if (touched > 0) logStep(`${touched} build input(s) whose content changed since the last build are marked new`)

    logStep(`Building ${config}... (${BUILD_FOOTPRINT})`)
    runCommand(
        `cmake .. -G "Ninja Multi-Config" -DBUILD_FOOTPRINT="${BUILD_FOOTPRINT}" -DCMAKE_TOOLCHAIN_FILE=./build/conan_toolchain.cmake ${clangFlags} ${getCmakeLauncherFlags(ccacheFlags)} ${cmakeOptionFlags}`,
        cmakeEnv ? { env: cmakeEnv } : {}
    )
    // CAMEL_BUILD_KEEP_GOING=1: do not stop at the first file that fails to compile, so that one
    // run shows every error (continuous integration on a platform nobody builds on locally).
    const keepGoing = process.env.CAMEL_BUILD_KEEP_GOING === '1' ? ' -- -k 0' : ''
    runCommand(`cmake --build . --config ${config}${keepGoing}`, cmakeEnv ? { env: cmakeEnv } : {})
    recordBuiltSources(fingerprint, buildDir)
}

/**
 * 删掉本次 configure 不构建的模块产物：`build/{libs,modules}/<目录>/<config>/*.cmo` 里不在清单上
 * 的那些。CMake 不会删除已被改名或移除的 target 留下的文件，而那个文件正是旧实现“扫描 build/
 *  并复制到 stdlib/”时把旧模块名带回来的来源。只动当前配置的输出目录；`build/` 其余部分
 * 是 CMake 的缓存，不属于这里管。
 *
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @param {string[]} moduleFiles - `moduleCmoFiles(config)` 的结果
 */
function removeStaleModuleArtifacts(config, moduleFiles) {
    const built = new Set(moduleFiles.map((file) => path.resolve(file)))
    // A module's output directory follows the module's source directory, and it has moved twice:
    // `build/src/stdlib/<name>/<config>` since the move (the module is `src/stdlib/<name>/`
    // and CMake puts a target's binary directory under the one its source directory has),
    // `build/lib/<name>/<config>` after the layout move, `build/modules/<name>/<config>` before it.
    // Every spelling is scanned, because a sweep that only knows one of them leaves a renamed
    // module's `.cmo` in the build tree and the next install copies it back onto the search path --
    // the exact leak this sweep exists to close.
    const baseDirs = [
        path.join(BASEDIR, 'build', 'src', 'stdlib'),
        path.join(BASEDIR, 'build', 'libs'),
        path.join(BASEDIR, 'build', 'modules'),
        path.join(BASEDIR, 'build', 'lib'),
    ]
    for (const baseDir of baseDirs) {
        if (!fs.existsSync(baseDir)) continue
        for (const ent of fs.readdirSync(baseDir, { withFileTypes: true })) {
            if (!ent.isDirectory()) continue
            const configDir = path.join(baseDir, ent.name, config)
            if (!fs.existsSync(configDir)) continue
            for (const f of fs.readdirSync(configDir)) {
                if (!f.endsWith('.cmo')) continue
                const file = path.resolve(configDir, f)
                if (built.has(file)) continue
                fs.rmSync(file)
                logWarn(
                    `Removed stale build artifact ${path.relative(BASEDIR, file)}: ` +
                        'no module of that name is built'
                )
            }
        }
    }
}

/**
 * 把可执行文件放到 libcamel 旁边（调试用），清掉源码树里旧构建留下的 `.cmo`，并从 `build/`
 *  删除本次 configure 不构建的模块产物。
 *
 * `.cmo` 不再复制进 `stdlib/`：源码树不是安装。模块查找本来就会看可执行文件旁与
 * `CAMEL_HOME` 下（`src/kernel/include/camel/utils/install_layout.h`），安装由 `collect-out` 按清单写进
 * `out/<tag>/stdlib`；在源码树里再放一份没有消费者，只会把构建产物留在源码树。
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 */
export function copyBuildArtifacts(config) {
    // `build/src/tools/camel-cli` since the move (`build/tools/camel-cli` before it): the
    // CLI's source directory is `src/tools/camel-cli` and CMake keeps its binary directory under the
    // same relative path.
    const exeSrcDir = [
        path.join(BASEDIR, 'build', 'src', 'tools', 'camel-cli', config),
        path.join(BASEDIR, 'build', 'tools', 'camel-cli', config),
    ].find((dir) => fs.existsSync(dir)) ?? path.join(BASEDIR, 'build', 'src', 'tools', 'camel-cli', config)
    const stdlibDir = path.join(BASEDIR, 'stdlib')

    // The build directory the exe is placed beside is where the core libraries were linked: one
    // `libcamel` in the full-host shape, the three component libraries in the component shape.
    const libSrc = componentSharedEnabled()
        ? componentLibNames().map((name) => findBuiltSharedLibrary(name, config)).find(Boolean) || ''
        : findBuiltLibcamel(config)
    if (fs.existsSync(libSrc)) {
        const libSrcDir = path.dirname(libSrc)
        // 把exe复制到libSrc的同级目录以便调试
        copyFile(path.join(exeSrcDir, executableName), path.join(libSrcDir, executableName))
        // debug模式下额外复制.pdb文件
        if (config === 'Debug') {
            const pdbName = `${executableName.replace('.exe', '')}.pdb`
            const pdbSrc = path.join(exeSrcDir, pdbName)
            if (fs.existsSync(pdbSrc)) {
                copyFile(pdbSrc, path.join(libSrcDir, pdbName))
            }
        }
    } else {
        logWarn(
        `Built ${componentSharedEnabled() ? componentLibNames().join(', ') : libName} not found under build/ for ${config}`,
    )
    }

    //  源码树不是安装：`.cmo` 不再复制进 `stdlib/`。模块查找会看可执行文件旁与
    // `CAMEL_HOME` 下的 `stdlib`，`collect-out` 把清单里的 `.cmo` 写进 `out/<tag>/stdlib`，
    // 所以在源码树里再放一份没有消费者。旧构建留下的在这里删掉：一个 `.cmo` 也不能比它的
    //  模块活得久（这些文件不能比它们的模块活得久，删除已经放进构建）。
    if (fs.existsSync(stdlibDir)) {
        for (const f of fs.readdirSync(stdlibDir)) {
            if (!f.endsWith('.cmo')) continue
            fs.rmSync(path.join(stdlibDir, f))
            logWarn(`Removed stdlib/${f}: a .cmo belongs in the install, not in the source tree`)
        }
    }
    removeStaleModuleArtifacts(config, moduleCmoFiles(config))

    // A step that starts writing build output next to the sources again fails the build,
    // with the file named, instead of leaving it for the next person to find.
    const guard = spawnSync(
        process.execPath,
        [path.join(BASEDIR, 'scripts', 'check-source-artifacts.mjs')],
        { cwd: BASEDIR, stdio: 'inherit' }
    )
    if (guard.status !== 0) {
        logFail('Build output was found in the source tree; a build must not write it there')
        process.exit(guard.status || 1)
    }
    logDone(`Copied all build artifacts`)
}

// --- the reading a core library carries -------------------------------------
//
// `CAMEL_PROFILE_BUILD` is an `if constexpr` switch (`src/kernel/include/camel/profile/build_mode.h`),
// so a branch it discards is not emitted. A profile build's core library carries the
// `[commit-check-count]` line (`src/kernel/runtime/draft_session.cpp`), which only a `kProfile`
// block prints, and not the sentence a non-profile build prints when a run asks for the session
// (`src/kernel/profile/profile.cpp`); a Release build's carries the sentence and not the line.
// The compile check reads its own linked core for the profile reading before it drops it, and a
// Release build reads the install it just collected for the Release reading: "the check built with
// the macro" and "a Release build installs a binary without it" are read from the bytes, not
// inferred from the flags a build meant to pass.
const PROFILE_READING = '[commit-check-count]'
const RELEASE_READING = "profile not recorded: the session's counts"

/** The core libraries a build of one configuration put under `build/`: `libcamel`, or the components. */
export function builtCoreLibraries(config) {
    return (componentSharedEnabled() ? componentLibNames() : [libName])
        .map((name) => findBuiltSharedLibrary(name, config))
        .filter(Boolean)
}

/** The core libraries an install carries under `out/<tag>/libs`. */
export function installedCoreLibraries(tag) {
    return (componentSharedEnabled() ? componentLibNames() : [libName])
        .map((name) => path.join(BASEDIR, 'out', tag, 'libs', name))
        .filter((file) => fs.existsSync(file))
}

function libraryShows(file, sentence) {
    return fs.readFileSync(file).includes(Buffer.from(sentence, 'utf8'))
}

function assertReading(files, expectProfile, where) {
    const expected = expectProfile ? PROFILE_READING : RELEASE_READING
    const opposite = expectProfile ? RELEASE_READING : PROFILE_READING
    const reading = expectProfile ? 'profile' : 'Release'
    const missing = files.filter((file) => !libraryShows(file, expected))
    const carrying = files.filter((file) => libraryShows(file, opposite))
    if (files.length === 0 || missing.length > 0 || carrying.length > 0) {
        const how =
            files.length === 0
                ? 'no core library was found to read'
                : [
                      missing.length > 0 ? `${missing.join(', ')} does not carry "${expected}"` : '',
                      carrying.length > 0 ? `${carrying.join(', ')} carries "${opposite}"` : ''
                  ]
                      .filter(Boolean)
                      .join('; ')
        logFail(
            `${where} is not the ${reading} reading: ${how}. A ${reading} core is one built with ` +
                `CAMEL_PROFILE_BUILD=${expectProfile ? '1' : '0'} (src/kernel/include/camel/profile/build_mode.h).`
        )
        process.exit(1)
    }
    logDone(`Read the ${reading} reading from ${files.join(', ')}`)
}

/** Read the core libraries a build of `config` left under `build/`; exit 1 unless they are that reading. */
export function assertBuiltReading(config, expectProfile) {
    assertReading(builtCoreLibraries(config), expectProfile, `the ${config} core built under build/`)
}

/** Read the core libraries an install under `out/<tag>/libs` carries; exit 1 unless they are that reading. */
export function assertInstalledReading(tag, expectProfile) {
    assertReading(installedCoreLibraries(tag), expectProfile, `the core installed under out/${tag}`)
}

/**
 * Drop what a compile check compiled in the slot's build tree: every output directory named
 * `Release` under `build/` (objects, block libraries, module products, tools, tests), and the test
 * modules' `.cmo` files in `build/test-modules`, which land in one directory whatever configuration
 * built them. The check compiles the Release configuration with `CAMEL_PROFILE_BUILD=1`; the next
 * ordinary Release build would take those objects for up-to-date and link them. With them gone it
 * compiles every Release object again -- from the shared cache, where the Release entries are --
 * with the macro off. `RelWithDebInfo` and `Debug` outputs are left where they are: a profile build
 * in the same slot rebuilds nothing because of a check.
 *
 * @param {string} [root] - repository root; defaults to this checkout
 * @returns {number} how many directories were removed
 */
export function dropReleaseOutputs(root = BASEDIR) {
    const buildDir = path.join(root, 'build')
    let removed = 0
    const walk = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch {
            return
        }
        for (const entry of entries) {
            if (!entry.isDirectory()) continue
            const sub = path.join(dir, entry.name)
            if (entry.name === 'Release') {
                fs.rmSync(sub, { recursive: true, force: true })
                removed += 1
                continue
            }
            walk(sub)
        }
    }
    if (fs.existsSync(buildDir)) walk(buildDir)
    let modules = 0
    for (const dir of [path.join(buildDir, 'test-modules'), path.join(buildDir, 'test-modules', '__cmc__')]) {
        let names = []
        try {
            names = fs.readdirSync(dir)
        } catch {
            continue
        }
        for (const name of names) {
            if (!name.endsWith('.cmo')) continue
            fs.rmSync(path.join(dir, name), { force: true })
            modules += 1
        }
    }
    logStep(
        `Dropped ${removed} Release output director${removed === 1 ? 'y' : 'ies'} and ${modules} test-module .cmo files from build/: a compile check leaves no object for the next Release build to link`
    )
    return removed
}

//  --- the build stamp ---------------------------------------------------
//
// `out/<tag>/build-info.json` records the sources an install was produced from. Reusing an install
// without rebuilding (`camel-remote.ps1 -NoBuild`, or a test run against `out/latest` by hand) is
// only honest while the install still matches the tree: lost 9 tests to a stale binary,
// lost one (`test::saturate_props` was not registered in the old one), and recorded the other
// direction -- a green that could not have moved, because `-NoBuild` reads `out/latest/stdlib` and
// that copy is made by the build.
//
// The stamp is written here, by the build itself (collect-out at the end of `npm run build`), so a
// local build stamps too. `scripts/build-info.js check` compares it against the tree a run is about
// to verify and refuses when they differ; that is the guard, and collect-out knows nothing about
// the remote helper.
//
// What is compared is the **content** of the paths a build reads or copies into the install, not the
// commit: a commit that only touches `docs/`, a test case or `scripts/` leaves the compiled bytes and the
// installed stdlib unchanged, and refusing there would train people to pass the override. A commit
// that moves one byte of `src/` changes the fingerprint. `git rev-parse HEAD` and the dirty flag are
// recorded beside the fingerprint so the refusal can name both revisions; they are not the test.
//
// `BUILD_INFO_ROOTS` below is exactly what the build consumes, and the one list every reader takes
// (`internal/tools/camel-remote.ps1` reads it from here): `stdlib` is copied verbatim into
// `out/<tag>/stdlib`, so a comment there *can* move a test, and `test/passes` holds the pass
// modules the build compiles into `.cmo` files. The build also compiles the native check sources
// under `test/cases/` into executables it copies into the install; those sources' directories are
// read from the CMake source lists (`scripts/lib/build-info-test-sources.mjs`) and join the roots,
// so the list is not a second hand-written directory. The rest of `test/cases/` is read at plan
// time and stays out. Generated files (`*.cmo`, objects, libraries, DLLs) are excluded: they are
// products, not inputs, and no build writes them into `stdlib/` any more. `docs/`, the rest of
// `test/`, `scripts/`, `agents/`, `editors/`, `pypi/`, `assets/`, `examples/`, `benchmarks/` and
// the markdown files are not read by the build and are not fingerprinted.
export const BUILD_INFO_FILE = 'build-info.json'

/** Bumped when the recorded shape changes so an old stamp is refused instead of misread. */
//  2: the build footprint the configure compiled in is recorded beside the fingerprint, so
// `camel --version` can be compared with what the build stamped.
//  3: the build options are recorded beside the source fingerprint, because two builds of the same
// sources with different CMake options produce different binaries and the source hash alone called
// them the same install. A schema-2 stamp has no options in it and is refused, not trusted.
export const BUILD_INFO_SCHEMA = 3

/** Bumped when the fingerprint algorithm or `BUILD_INFO_ROOTS` changes. */
//  3: the directories holding the test/cases sources CMake compiles into the install joined the roots.
//  4: the test-only tools CMake enters under test/tools joined the roots.
export const FINGERPRINT_VERSION = 4

const BUILD_INFO_BASE_ROOTS = ['src', 'include', 'modules', 'tools', 'stdlib', 'third_party', 'cmake', 'kernel', 'parse', 'compile', 'lib', 'test/passes']

function buildInfoRoots(root = BASEDIR) {
    return [...BUILD_INFO_BASE_ROOTS, ...testCaseSourceRoots(root), ...compiledTestToolRoots(root)]
}

/** Stamped file by tag (`latest`, `debug`, or a release mirror tag). */
export const BUILD_INFO_ROOTS = buildInfoRoots(BASEDIR)

/** Single files at the repository root that the build reads. */
export const BUILD_INFO_ROOT_FILES = ['CMakeLists.txt', 'conanfile.txt']

/** Whether a repository-relative path (forward slashes) is a build input: a root file, or under a root. */
export function isBuildInput(file, root = BASEDIR) {
    const roots = root === BASEDIR ? BUILD_INFO_ROOTS : buildInfoRoots(root)
    return BUILD_INFO_ROOT_FILES.includes(file) || roots.some((entry) => file.startsWith(`${entry}/`))
}

const FINGERPRINT_SKIP_DIRS = new Set(['.git', 'node_modules', '__pycache__', 'build', 'out'])
const FINGERPRINT_SKIP_FILE = /\.(o|obj|a|lib|so|dll|dylib|pdb|ilk|cmo|pyc|pyo|pyd|exe)$/i

/** Longest list of paths recorded in the stamp; the count is kept in full. */
const BUILD_INFO_MAX_DIRTY_PATHS = 40

function fingerprintFileList(root) {
    const files = []
    const walk = (dir) => {
        let entries
        try {
            entries = fs.readdirSync(dir, { withFileTypes: true })
        } catch {
            return
        }
        for (const ent of entries) {
            const full = path.join(dir, ent.name)
            if (ent.isDirectory()) {
                if (!FINGERPRINT_SKIP_DIRS.has(ent.name)) {
                    walk(full)
                }
                continue
            }
            // Symlinks are not followed: a link's target is hashed where it lives, if it is source.
            if (!ent.isFile() || FINGERPRINT_SKIP_FILE.test(ent.name)) {
                continue
            }
            files.push(full)
        }
    }
    for (const rel of buildInfoRoots(root)) {
        const dir = path.join(root, rel)
        if (fs.existsSync(dir)) {
            walk(dir)
        }
    }
    for (const rel of BUILD_INFO_ROOT_FILES) {
        const file = path.join(root, rel)
        if (fs.existsSync(file)) {
            files.push(file)
        }
    }
    return files
}

/**
 * The footprint the last configure compiled in (`build/footprint.json`). `writeBuildInfo` records
 * it in the install's stamp so a run can compare what `camel --version` prints with what the
 * build actually configured; it is null when the build tree has no pin (a direct cmake configure,
 * or a checkout a build has not run in yet).
 *
 * @param {string} [root] - repository root; defaults to this checkout
 * @returns {string|null}
 */
export function readFootprintPin(root = BASEDIR) {
    try {
        const pin = JSON.parse(fs.readFileSync(path.join(root, 'build', 'footprint.json'), 'utf-8'))
        return typeof pin.footprint === 'string' && pin.footprint ? pin.footprint : null
    } catch {
        return null
    }
}

/**
 * SHA-256 over `path\0content-hash\n` of every file the build reads, sorted by path. Paths are
 * relative and `/`-separated, so the same content gives the same fingerprint regardless of how the
 * checkout is rooted.
 *
 * @param {string} [root] - repository root; defaults to this checkout
 * @returns {{version: number, roots: string[], files: number, hash: string, fileHashes: Record<string, string>}}
 */
// What the last successful build read: one content hash per build input, beside the build.
const BUILT_SOURCES = 'built-sources.json'

/**
 * Makes the generator's out-of-date test follow content. The generator rebuilds a unit when one of
 * its inputs is newer than its output, so an input whose bytes changed but whose time did not move
 * past the output's -- a file unpacked with the time another machine gave it, a checkout written by
 * a clock that runs behind -- leaves a stale object in the binary under test, and the run measures
 * code that is no longer in the tree. Before a build, every input whose content differs from what
 * the last successful build read is given the current time; an input with unchanged content is left
 * alone, so an unchanged tree still builds nothing. A build directory with outputs but no record of
 * what produced them gives every input the current time once: its objects cannot be vouched for,
 * and ccache keeps the rebuild cheap.
 *
 * @param {string} root - repository root
 * @param {{fileHashes: Record<string, string>}} fingerprint - sourceFingerprint(root)
 * @param {string} buildDir - the build directory the record lives in
 * @returns {number} how many inputs were given the current time
 */
export function touchChangedSources(root, fingerprint, buildDir) {
    let previous = null
    try {
        previous = JSON.parse(fs.readFileSync(path.join(buildDir, BUILT_SOURCES), 'utf-8'))
    } catch {
        // No record: either nothing was built here yet, or it was built before the record existed.
    }
    const hasOutputs = fs.existsSync(path.join(buildDir, '.ninja_log'))
    if (!previous && !hasOutputs) return 0
    const now = new Date()
    let touched = 0
    for (const [rel, hex] of Object.entries(fingerprint.fileHashes)) {
        if (previous && previous[rel] === hex) continue
        try {
            fs.utimesSync(path.join(root, rel), now, now)
            touched += 1
        } catch {
            // A file that vanished between the hash and here is the generator's to report.
        }
    }
    return touched
}

/**
 * Records what a successful build read, for touchChangedSources on the next build.
 *
 * @param {{fileHashes: Record<string, string>}} fingerprint - the fingerprint the build started from
 * @param {string} buildDir - the build directory
 */
export function recordBuiltSources(fingerprint, buildDir) {
    fs.writeFileSync(path.join(buildDir, BUILT_SOURCES), JSON.stringify(fingerprint.fileHashes) + '\n')
}

export function sourceFingerprint(root = BASEDIR) {
    const entries = fingerprintFileList(root)
        .map((full) => ({
            full,
            rel: path.relative(root, full).split(path.sep).join('/')
        }))
        .sort((a, b) => (a.rel < b.rel ? -1 : a.rel > b.rel ? 1 : 0))

    const aggregate = createHash('sha256')
    const fileHashes = {}
    for (const { full, rel } of entries) {
        const content = fs.readFileSync(full)
        const hex = createHash('sha256').update(content).digest('hex')
        aggregate.update(rel).update('\0').update(hex).update('\n')
        // The per-file map is for the refusal message ("these files changed"); 64 bits is plenty to
        // point at a file, and the aggregate above is the authority.
        fileHashes[rel] = hex.slice(0, 16)
    }
    return {
        version: FINGERPRINT_VERSION,
        roots: [...buildInfoRoots(root), ...BUILD_INFO_ROOT_FILES],
        files: entries.length,
        hash: aggregate.digest('hex'),
        fileHashes
    }
}

//  --- the build options -------------------------------------------------
//
// `sourceFingerprint` answers "which bytes did the build read". It cannot answer "which
// configuration compiled them", and those are two different questions with two different answers:
// `.camel-opts.json` is git-ignored (so no fingerprint covers it), and the option values reach the
// compiler as `-D` flags and compile definitions. Two installs built from the same sources with
// `ENABLE_FASTVM_JIT=ON` and `ENABLE_FASTVM_JIT=OFF` therefore carried the same
// `fingerprint.hash`, and `-NoBuild` would reuse the no-JIT binary for a JIT tree: the readings
// looked normal and answered a question the tree never asked.
//
// Only what changes the artifact is recorded. In: the option values a build passes as `-D`, the
// environment overrides `cmake/Options.cmake` and `CMakeLists.txt` honour (`CAMEL_TARGET_ARCH`,
// `CAMEL_SKIP_PYTHON` and the three a build script sets for one build: `CAMEL_SANITIZE`,
// `CAMEL_STACK_TRACE` and `CAMEL_COMPILE_CHECK_ONLY`), the platform (an `add_platform_option` value
// becomes a different macro per processor, so `ENABLE_FASTVM_JIT=ON` compiles differently on x64
// and on arm64) and the compiler selection the build scripts pass. Out, on purpose: timestamps,
// absolute paths, the user name, the ccache launcher (a cache returns the same bytes it was given)
// and the clang *version* -- probing it would make `-NoBuild` depend on PATH and refuse every
// install after a toolchain update, which is why the question is open in
export const BUILD_OPTIONS_VERSION = 1

/** `CAMEL_SKIP_PYTHON` as `cmake/Options.cmake` reads it: case-sensitive, the same four spellings. */
export function envFlagOn(value) {
    return typeof value === 'string' && /^(1|ON|YES|TRUE)$/.test(value)
}

/**
 * The environment's answer to the component-shape question, as the build stamp records it: `1` only
 * when `CAMEL_COMPONENT_SHARED` names an on value, and `0` when it is absent or names anything else.
 * An absent variable is not an answer -- the tree's option decides then -- so this is not the same
 * question as `componentSharedEnabled`, which resolves the shape the build will make.
 */
export function componentSharedEnvOverride(env = process.env) {
    return typeof env.CAMEL_COMPONENT_SHARED === 'string' && /^(1|true|yes|on)$/i.test(env.CAMEL_COMPONENT_SHARED)
        ? '1'
        : '0'
}

/**
 * Whether this tree builds the component shape (`camel-kernel`/`camel-std`/`camel-compiler`). The
 * environment's `CAMEL_COMPONENT_SHARED` wins for one build, with the same four spellings in any
 * case that the top-level CMakeLists.txt reads; otherwise the effective `cmake/options.json` value
 * (with `.camel-opts.json` on top) decides, because that is the `-D` the configure receives. The
 * build scripts pass the environment through to the configure; `collect-out` and `findBuilt*` need
 * the same answer to look for the products the build made.
 */
export function componentSharedEnabled(env = process.env, root = BASEDIR) {
    if (Object.prototype.hasOwnProperty.call(env, 'CAMEL_COMPONENT_SHARED')) {
        return componentSharedEnvOverride(env) === '1'
    }
    const option = effectiveCmakeOptions(root).find((entry) => entry.name === 'CAMEL_COMPONENT_SHARED')
    return option !== undefined && /^(1|true|yes|on)$/i.test(option.value)
}

/**
 * The sanitizer a build is instrumented with, as a name: `off` for an ordinary build, `thread` for
 * ThreadSanitizer, `address` for AddressSanitizer. The name is what one build asks for and is never
 * written into the tree's settings: a build script's `--sanitize <value>` reaches the configure
 * through this environment variable and stops there.
 *
 * An unknown name is an error, not a fallback. A build that was asked to be instrumented and
 * compiled an ordinary binary is read by the next run as the instrumented one, so a typo is refused
 * here (`CMakeLists.txt` refuses it again at configure, for a build that skips the scripts).
 *
 * @param {string} [value] - the variable's value; defaults to this process's
 * @returns {'off'|'thread'|'address'}
 */
export function sanitizerName(value = process.env.CAMEL_SANITIZE) {
    const name = String(value ?? '')
        .trim()
        .toLowerCase()
    if (name === '' || name === 'off') {
        return 'off'
    }
    if (name === 'thread' || name === 'address') {
        return name
    }
    throw new Error(
        `CAMEL_SANITIZE='${value}' is not a sanitizer this build knows: name OFF (none), thread (ThreadSanitizer) or address (AddressSanitizer)`
    )
}

/**
 * The stdio a `collect-out.js` child is started with, carrying the install lock descriptor.
 *
 * A build on the build host holds the install it writes open on a descriptor (the caller names it
 * in `CAMEL_INSTALL_LOCK_FD`); `collect-out` takes that descriptor's lock exclusive before it
 * replaces the install. Node does not carry a descriptor above stderr into a child through
 * `stdio: 'inherit'`: it has to be named in the child's stdio, or the child gets a descriptor of
 * Node's own instead. The descriptor travels from the caller to the build script by being
 * inherited, and from the build script to `collect-out` through this list.
 *
 * @returns {(string|number)[]} the stdio for `collect-out.js`
 */
export function installLockStdio() {
    const fd = Number(process.env.CAMEL_INSTALL_LOCK_FD)
    const stdio = ['inherit', 'inherit', 'inherit']
    if (Number.isInteger(fd) && fd >= 3) {
        while (stdio.length < fd) stdio.push('ignore')
        stdio.push(fd)
    }
    return stdio
}

/**
 * Run `collect-out.js` for this build, with the install lock descriptor it takes the write lock on.
 *
 * @param {string} tag - `build`, `debug` or `profile`
 */
export function collectOut(tag) {
    execSync(`node scripts/collect-out.js ${tag}`, { cwd: BASEDIR, stdio: installLockStdio() })
}

/**
 * The words a build script takes of its own, applied to this process for that build:
 *
 *   `--sanitize <OFF|thread|address>`  instrumented build, recorded as `CAMEL_SANITIZE`
 *   `--stack-trace`                    the flag `camel-remote.ps1 -StackTrace` sends, `CAMEL_STACK_TRACE`
 *   `--compile-check`                  the flag `camel-remote.ps1 -CompileCheck` sends, `CAMEL_COMPILE_CHECK_ONLY`
 *
 * All travel as the environment the build and its stamp read, so each names *this* build and
 * none is written into `.camel-opts.json` -- a one-off instrumented or check build leaves the
 * tree's settings as it found them, and the install it wrote is refused by a build that asked for
 * the other value (`scripts/build-info.js check` compares the recorded environment).
 *
 * A word this function does not know is refused rather than passed on: `npm run debug -- --sanitze
 * thread` must not build an ordinary tree.
 *
 * @param {string[]} [argv] - the script's own arguments; defaults to `process.argv.slice(2)`
 * @returns {{sanitize: string, stackTrace: boolean, compileCheck: boolean}}
 */
export function applyBuildWords(argv = process.argv.slice(2)) {
    let sanitize = 'off'
    let stackTrace = false
    let compileCheck = false
    for (let at = 0; at < argv.length; at += 1) {
        const word = argv[at]
        if (word === '--stack-trace') {
            stackTrace = true
            continue
        }
        if (word === '--compile-check') {
            compileCheck = true
            continue
        }
        if (word === '--sanitize' || word.startsWith('--sanitize=')) {
            const value = word === '--sanitize' ? argv[(at += 1)] : word.slice('--sanitize='.length)
            sanitize = sanitizerName(value)
            continue
        }
        throw new Error(
            `unknown word '${word}': a build script takes --sanitize <OFF|thread|address>, --stack-trace and --compile-check`
        )
    }
    process.env.CAMEL_SANITIZE = sanitize
    if (stackTrace) {
        process.env.CAMEL_STACK_TRACE = '1'
    }
    process.env.CAMEL_COMPILE_CHECK_ONLY = compileCheck ? '1' : '0'
    return { sanitize, stackTrace, compileCheck }
}

/**
 * Effective `-D` values, exactly as a build passes them right now: `cmake/options.json` with
 * `.camel-opts.json` on top. Same rule as `cmake-opts.js: getEffectiveValue`, kept here because
 * that module imports `BASEDIR` from this one (the stamp cannot import it back).
 *
 * @param {string} [root] - repository root; defaults to this checkout
 * @returns {{name: string, value: string, defaultValue: string}[]} in `cmake/options.json` order
 */
export function effectiveCmakeOptions(root = BASEDIR) {
    let definitions = []
    try {
        definitions = JSON.parse(fs.readFileSync(path.join(root, 'cmake', 'options.json'), 'utf-8')).options ?? []
    } catch {
        definitions = []
    }
    let user = {}
    try {
        user = JSON.parse(fs.readFileSync(path.join(root, '.camel-opts.json'), 'utf-8')) ?? {}
    } catch {
        user = {}
    }
    return definitions.map((opt) => ({
        name: opt.name,
        value: user[opt.name] !== undefined ? String(user[opt.name]) : String(opt.default),
        defaultValue: String(opt.default)
    }))
}

/**
 * What a build of this tree would compile with, and a hash over it. The hash is the authority (it
 * covers every field, so a new field cannot be forgotten); the fields are kept beside it so a
 * refusal can name the option that moved instead of printing two opaque digests.
 *
 * @param {string} [root] - repository root; defaults to this checkout
 * @returns {{version: number, cmake: Record<string, string>, env: Record<string, string>, platform: string, compilerFlags: string, hash: string}}
 */
export function buildOptions(root = BASEDIR) {
    const cmake = {}
    const overrides = []
    for (const { name, value, defaultValue } of effectiveCmakeOptions(root).sort((a, b) =>
        a.name < b.name ? -1 : a.name > b.name ? 1 : 0
    )) {
        cmake[name] = value
        if (value !== defaultValue) {
            overrides.push(`${name}=${value}`)
        }
    }
    const env = {
        // `-march` for libcamel; the variable wins over the cache for one configure run.
        CAMEL_TARGET_ARCH: process.env.CAMEL_TARGET_ARCH || 'native',
        // Forces `CAMEL_ENABLE_PYTHON` off at configure time, above every cache value.
        CAMEL_SKIP_PYTHON: envFlagOn(process.env.CAMEL_SKIP_PYTHON) ? '1' : '0',
        // The instrumented build's own name: `off` is the ordinary build, and a `-NoBuild` run
        // reads an install built with another value as a different build (the flags are not the
        // artifact's bytes, so nothing else in this hash would tell the two apart).
        CAMEL_SANITIZE: sanitizerName(process.env.CAMEL_SANITIZE),
        // `--stack-trace`: a diagnostic build is a different build, so it is recorded rather than
        // left implicit. It carries `1` or `0` like the flag above it.
        CAMEL_STACK_TRACE: envFlagOn(process.env.CAMEL_STACK_TRACE) ? '1' : '0',
        // `--compile-check`: the Release configuration with CAMEL_PROFILE_BUILD=1 -- Release's own
        // flags, no debug information, every target -- so a command line is a Release build's but
        // for the one definition. It is not a measurement build (it collects no install) and must
        // not pass for a Release one: two builds of the other value hash differently.
        CAMEL_COMPILE_CHECK_ONLY: envFlagOn(process.env.CAMEL_COMPILE_CHECK_ONLY) ? '1' : '0',
        // The component shape (`camel-kernel`/`camel-std`/`camel-compiler`) is a different
        // install from the full-host shape: same sources, different libraries. It is named for
        // one build through the environment, never written into the tree's options.
        CAMEL_COMPONENT_SHARED: componentSharedEnvOverride(process.env)
    }
    if (env.CAMEL_TARGET_ARCH !== 'native') {
        overrides.push(`CAMEL_TARGET_ARCH=${env.CAMEL_TARGET_ARCH}`)
    }
    if (env.CAMEL_SKIP_PYTHON !== '0') {
        overrides.push('CAMEL_SKIP_PYTHON=1')
    }
    if (env.CAMEL_SANITIZE !== 'off') {
        overrides.push(`CAMEL_SANITIZE=${env.CAMEL_SANITIZE}`)
    }
    if (env.CAMEL_STACK_TRACE !== '0') {
        overrides.push('CAMEL_STACK_TRACE=1')
    }
    if (env.CAMEL_COMPILE_CHECK_ONLY !== '0') {
        overrides.push('CAMEL_COMPILE_CHECK_ONLY=1')
    }
    if (env.CAMEL_COMPONENT_SHARED !== '0') {
        overrides.push('CAMEL_COMPONENT_SHARED=1')
    }
    const platform = `${process.platform}/${process.arch}`
    const compilerFlags = getCmakeClangFlags()
    const canonical = [
        `version ${BUILD_OPTIONS_VERSION}`,
        `platform ${platform}`,
        `compiler ${compilerFlags}`,
        ...Object.entries(cmake).map(([name, value]) => `cmake ${name}=${value}`),
        ...Object.entries(env).map(([name, value]) => `env ${name}=${value}`)
    ].join('\n')
    return {
        version: BUILD_OPTIONS_VERSION,
        cmake,
        env,
        platform,
        compilerFlags,
        // What this build is *not* at the defaults: the part a reader of a gate log has to see.
        overrides,
        hash: createHash('sha256').update(canonical).digest('hex')
    }
}

/**
 * HEAD and "is the working tree dirty" for the stamp and for the refusal message. `git` being
 * unavailable is not fatal: the fingerprint is filesystem content and still guards the run, so this
 * warns once and records `available: false` (the message then says the revision is unknown).
 *
 * @param {string} [root]
 * @returns {{available: boolean, revision: string|null, dirty: boolean|null, dirtyCount: number, dirtyPaths: string[]}}
 */
export function gitState(root = BASEDIR) {
    const run = (args) => spawnSync('git', ['-C', root, ...args], { encoding: 'utf-8', stdio: ['ignore', 'pipe', 'ignore'] })
    const head = run(['rev-parse', 'HEAD'])
    if (head.error || head.status !== 0 || !head.stdout || !head.stdout.trim()) {
        return { available: false, revision: null, dirty: null, dirtyCount: 0, dirtyPaths: [] }
    }
    const revision = head.stdout.trim()
    const status = run(['status', '--porcelain'])
    if (status.error || status.status !== 0) {
        return { available: true, revision, dirty: null, dirtyCount: 0, dirtyPaths: [] }
    }
    const paths = (status.stdout || '')
        .split(/\r?\n/)
        .filter(Boolean)
        .map((line) => line.slice(3).replace(/^.* -> /, ''))
    return {
        available: true,
        revision,
        dirty: paths.length > 0,
        dirtyCount: paths.length,
        dirtyPaths: paths.slice(0, BUILD_INFO_MAX_DIRTY_PATHS)
    }
}

/** `out/<tag>/build-info.json` */
export function buildInfoPath(tag = 'latest', root = BASEDIR) {
    return path.join(root, 'out', tag, BUILD_INFO_FILE)
}

/** The stamp of `out/<tag>/`, or null when it does not exist / is not JSON. */
export function readBuildInfo(tag = 'latest', root = BASEDIR) {
    try {
        return JSON.parse(fs.readFileSync(buildInfoPath(tag, root), 'utf-8'))
    } catch {
        return null
    }
}

function shortRevision(info) {
    return info.revision ? info.revision.slice(0, 10) : 'unknown'
}

/** The installed Camel's GPU report, from the host where this call runs. */
export function readCamelGpuInfo(install) {
    const run = spawnSync(path.join(install, 'bin', executableName), ['--gpu-info'], {
        encoding: 'utf8',
        env: { ...process.env, CAMEL_HOME: install },
        timeout: 15_000,
        windowsHide: true,
    })
    if (run.status === 0) {
        try {
            return JSON.parse(run.stdout)
        } catch {
            return { status: 'unknown', reason: 'camel --gpu-info returned invalid JSON' }
        }
    }
    const detail = run.error?.message || run.stderr?.trim() || 'exit ' + (run.status ?? run.signal)
    return { status: 'unknown', reason: 'camel --gpu-info failed: ' + detail }
}

/**
 * Write `out/<tag>/build-info.json` for the tree as it is now. Called by collect-out at the end of
 * every build (before the tag mirrors are made, and again for each mirror so its `tag` is its own).
 *
 * @param {'Release'|'Debug'|'RelWithDebInfo'} config
 * @param {string} tag - `latest`, `debug`, or a release mirror tag
 * @param {string} [root] - repository root; defaults to this checkout
 */
export function writeBuildInfo(config, tag = 'latest', root = BASEDIR) {
    const git = gitState(root)
    if (!git.available) {
        logWarn('git is unavailable: out/' + tag + '/' + BUILD_INFO_FILE + ' records no revision. ' +
            'The source fingerprint is still recorded, so -NoBuild can still tell whether the install matches this tree.')
    }
    const fingerprint = sourceFingerprint(root)
    const options = buildOptions(root)
    const info = {
        schema: BUILD_INFO_SCHEMA,
        config,
        tag,
        // The value compiled into the binary; the version-stamp guard compares it with
        // `camel --version`. Null only when no configure pinned one.
        footprint: readFootprintPin(root),
        builtAt: new Date().toISOString(),
        revision: git.revision,
        dirty: git.dirty,
        dirtyCount: git.dirtyCount,
        dirtyPaths: git.dirtyPaths,
        git: git.available,
        fingerprint,
        // This host's GPU report at collection time. A run on another host queries its own CLI.
        gpu: readCamelGpuInfo(path.resolve(root, 'out', tag)),
        // The configuration the sources were compiled with; `fingerprint` above says only which
        // sources. A stamp without this field is from a build that could not record its options.
        buildOptions: options
    }
    // collect-out has already created out/<tag>/; `node scripts/build-info.js stamp` may not have.
    fs.mkdirSync(path.dirname(buildInfoPath(tag, root)), { recursive: true })
    fs.writeFileSync(buildInfoPath(tag, root), JSON.stringify(info, null, 2) + '\n')
    const dirty = git.dirty === null ? 'no git' : git.dirty ? `dirty: ${git.dirtyCount} file(s)` : 'clean'
    logStep(
        `Stamped out/${tag}/${BUILD_INFO_FILE}: ${shortRevision(info)} (${dirty}), ` +
            `${fingerprint.files} source files, fingerprint ${fingerprint.hash.slice(0, 12)}, ` +
            `options ${options.hash.slice(0, 12)} (${describeBuildOptions(options)})`
    )
    return info
}

/**
 * The option set as a stamp log should print it: what this build is *not* at the `cmake/options.json`
 * defaults, or `defaults` when nothing was overridden. A refusal prints the whole set instead
 * (`build-info.js: describeOptionSet`), because there the reader has no log to look back at.
 *
 * @param {{overrides: string[]}} options
 * @returns {string}
 */
export function describeBuildOptions(options) {
    const overrides = options.overrides ?? []
    return overrides.length > 0 ? overrides.join(' ') : 'defaults'
}

/** Every effective option as `NAME=value`, for a refusal message. */
export function describeOptionSet(options) {
    const parts = Object.entries(options.cmake || {}).map(([name, value]) => `${name}=${value}`)
    for (const [name, value] of Object.entries(options.env || {})) {
        parts.push(`${name}=${value}`)
    }
    return parts.length > 0 ? parts.join(', ') : 'none'
}
