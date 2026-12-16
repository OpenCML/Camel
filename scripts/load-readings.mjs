#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Wall and peak-memory readings for the module loader, and the incremental-build gauge.
 *
 * The reading side runs four small programs and reports:
 *   - the wall time of an empty program, of importing math or nn and calling one operator, and of
 *     the first call into each executor (each executor reading is the executor run minus `std::nop`);
 *   - the peak resident memory of every program above and of the recursive Fibonacci program;
 *   - the `compiler_load` and `cmo_load` rows of a `--time-phases` report, separately from the
 *     timed runs;
 *   - each timing as a ratio to a native anchor measured at the start and end of its round.
 *
 * The reading forms are `baseline` (the current CLI, `camel <program>`) and `a` (standalone
 * programs built from the source with `std::cpp` and a C++ compiler). A form is a property of the
 * install and the programs, not of the measured program itself; forms for later installs join when
 * those installs exist.
 *
 * Form `a` does not use the `camel-cpp` driver here: at this revision that driver runs
 * `camel <program> std::cpp` without a scheduling pass, so the translation pass hands the graph
 * to `std::run` and the program's stdout lands in the generated C++ file. The gauge performs the
 * two steps the driver is meant to hide: `camel <program> std::cpp std::nop` for the source, then
 * the same `$CXX` command line the driver uses.
 *
 * The incremental-build gauge appends an uncalled function to each of four source files in turn,
 * measures `cmake --build` for Debug and Release, and can measure the fast test layer's wall time. It restores every source file after every reading and rebuilds the
 * restored tree before the next reading, so every reading starts from the same source state.
 *
 * The baseline file records the medians, the per-round ratios, the memory medians, and the raw
 * samples. Both rounds must agree: timings within the larger of the two rounds' noise (IQR/median,
 * with a 3% floor) and memory within max(2%, 1 MB) of the smaller reading.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { performance } from 'node:perf_hooks'
import { fileURLToPath } from 'node:url'
import { parseOptions } from './lib/args.mjs'
import { spawnSync } from './lib/child-process.mjs'
import { anchorDrift, anchorOf, anchorReading, median, windowOf } from './lib/perf-ratio.mjs'

const ROOT = path.dirname(path.dirname(fileURLToPath(import.meta.url)))
const IS_WINDOWS = process.platform === 'win32'
const PYTHON = process.env.PYTHON || (IS_WINDOWS ? 'python' : 'python3')
const CHILD_HELPER = path.join(ROOT, 'scripts', 'lib', 'load-reading-child.py')
const ANCHOR_SOURCE = path.join(ROOT, 'test', 'tools', 'perf-ratio', 'anchor.c')
const PERF_TABLE = path.join(ROOT, 'test', 'selection', 'perf-ratios.json')
const PROGRAMS = {
    empty: 'test/cases/runtime/load/empty.cml',
    import_math: 'test/cases/modules/load/import_math.cml',
    import_nn: 'test/cases/modules/load/import_nn.cml',
    fib: 'test/cases/linear/load/fib.cml',
}
const FORMS = ['baseline', 'a']
const EXECUTORS = ['nvm', 'fvm', 'jit', 'prl']
const PHASE_PROGRAMS = ['empty', 'import_math', 'import_nn']
const INCREMENTAL_PROBES = {
    ops: 'src/kernel/builtin/operators/ops.cpp',
    fastvm: 'src/stdlib/std/fvm/fastvm.cpp',
    module_source: 'src/compile/src/module_source.cpp',
    graph: 'src/kernel/runtime/graph.cpp',
}
const TEST_PROGRAMS = PROGRAMS
const CHILD_TIMEOUT_MS = 180000
const COMPILE_TIMEOUT_MS = 300000
const BUILD_TIMEOUT_MS = 1800000
const NOISE_FLOOR = 0.03
const MEMORY_RATIO = 0.02
const MEMORY_FLOOR_BYTES = 1048576

const USAGE = [
    'usage:',
    '  node scripts/load-readings.mjs --camel <install>/bin/camel [options]',
    '  node scripts/load-readings.mjs --incremental [options]',
    '',
    'reading options:',
    '  --camel <path>            camel executable of the install to read (required)',
    '  --form <name>             repeatable: baseline, a (default: both)',
    '  --rounds <n>              rounds to read (default: 2; a baseline needs 2)',
    '  --samples <n>             measured runs per reading (default: 21; a baseline needs 21)',
    '  --warmups <n>             warm-up runs per reading (default: 3; a baseline needs 3)',
    '  --anchor-runs <n>         anchor runs at each side of a round (default: 5)',
    '  --round-attempts <n>      attempts for a round whose window is not comparable (default: 3)',
    '  --json <file>             write the complete readings as JSON; default is stdout',
    '  --write-baseline <file>   write the baseline view after both rounds agree',
    '',
    'incremental-build gauge options:',
    '  --incremental             measure incremental builds rather than loader readings',
    '  --build-dir <dir>         configured CMake build directory (default: build/)',
    '  --config <name>           repeatable: Debug, Release (default: Debug and Release)',
    '  --repeats <n>             measured builds per probe (default: 5)',
    '  --probe <name>            repeatable: ops, fastvm, module_source, graph (default: all)',
    '  --fast-layer              measure node scripts/test.js after the builds (default on)',
    '  --no-fast-layer           do not measure the fast layer',
    '  --fast-repeats <n>        fast-layer measurements (default: 1)',
    '  --fast-jobs <n>           parallel width passed to scripts/test.js (default: available CPUs)',
    '  --no-warm                 skip the full build before the measured builds',
    '  --dry-run                 append and restore each probe without building or testing',
    '',
    'common options:',
    '  --help                    print this help',
].join('\n')

const readJsonMaybe = (file) => {
    try {
        return JSON.parse(fs.readFileSync(file, 'utf8'))
    } catch {
        return null
    }
}

const writeJson = (file, value) => {
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, `${JSON.stringify(value, null, 2)}\n`, 'utf8')
}

const nowIso = () => new Date().toISOString()

const tailOf = (text, limit = 4000) => {
    const value = String(text ?? '')
    return value.length > limit ? value.slice(-limit) : value
}

const formatMs = (value) => (Number.isFinite(value) ? value.toFixed(2) : '-')
const formatRatio = (value) => (Number.isFinite(value) ? value.toFixed(4) : '-')
const formatPercent = (value) => (Number.isFinite(value) ? `${(value * 100).toFixed(2)}%` : '-')
const formatBytes = (value) => (Number.isFinite(value) ? `${(value / 1048576).toFixed(2)} MiB` : '-')
const formatNs = (value) => (Number.isFinite(value) ? `${(value / 1e6).toFixed(3)} ms` : '-')

function fail(message, code = 1) {
    process.stderr.write(`load-readings: ${message}\n`)
    process.exit(code)
}

function warning(message) {
    process.stderr.write(`load-readings: ${message}\n`)
}

function unique(values) {
    const seen = new Set()
    return values.filter((value) => {
        if (seen.has(value)) return false
        seen.add(value)
        return true
    })
}

function listOption(cli, name, fallback) {
    const values = cli.values(name)
    if (values.length === 0) return [...fallback]
    return unique(
        values
            .flatMap((value) => value.split(','))
            .map((value) => value.trim())
            .filter(Boolean),
    )
}

function integerOption(cli, name, fallback, { min = 1 } = {}) {
    const raw = cli.value(name, '')
    if (raw === '') return fallback
    const value = Number(raw)
    if (!Number.isInteger(value) || value < min) fail(`${name} wants an integer >= ${min}, got '${raw}'`, 2)
    return value
}

function rotate(values, by) {
    if (values.length === 0) return []
    const at = ((by % values.length) + values.length) % values.length
    return [...values.slice(at), ...values.slice(0, at)]
}

function hinges(values) {
    const sorted = [...values].sort((a, b) => a - b)
    const mid = Math.floor(sorted.length / 2)
    return {
        q1: median(sorted.slice(0, mid)),
        q3: median(sorted.slice(sorted.length - mid)),
    }
}

function summarize(values) {
    const clean = values.filter((value) => typeof value === 'number' && Number.isFinite(value))
    if (clean.length === 0) return null
    const middle = median(clean)
    const { q1, q3 } = hinges(clean)
    const iqr = q3 - q1
    const magnitude = Math.abs(middle)
    return {
        median: middle,
        iqr,
        noise: magnitude > 0 ? Math.max(iqr / magnitude, NOISE_FLOOR) : NOISE_FLOOR,
        min: Math.min(...clean),
        max: Math.max(...clean),
        n: clean.length,
    }
}

function readingMedian(values, label, { allowNonPositive = false } = {}) {
    const summary = summarize(values)
    if (summary === null) throw new Error(`${label} has no samples`)
    if (!allowNonPositive && !(summary.median > 0)) {
        throw new Error(`${label} has a non-positive median (${summary.median} ms); the reading is not usable`)
    }
    return summary
}

function git(args) {
    const result = spawnSync('git', ['-C', ROOT, ...args], {
        encoding: 'utf8',
        timeout: 60000,
        maxBuffer: 16 * 1024 * 1024,
    })
    return {
        ok: !result.error && result.status === 0,
        stdout: String(result.stdout ?? ''),
        stderr: String(result.stderr ?? ''),
        error: result.error ?? null,
    }
}

function gitState() {
    const head = git(['rev-parse', 'HEAD'])
    const status = git(['status', '--porcelain'])
    return {
        head: head.ok ? head.stdout.trim() : null,
        porcelain: status.ok ? status.stdout : null,
        clean: status.ok && status.stdout.trim() === '',
        headError: head.ok ? null : tailOf(head.stderr || head.error?.message || 'git rev-parse failed'),
        statusError: status.ok ? null : tailOf(status.stderr || status.error?.message || 'git status failed'),
    }
}

function withInstallEnvironment(installRoot) {
    const env = { ...process.env }
    const pathKey = Object.keys(env).find((key) => key.toLowerCase() === 'path') ?? 'PATH'
    const extra = [path.join(installRoot, 'bin'), path.join(installRoot, 'libs'), path.join(installRoot, 'lib')]
    env[pathKey] = [...extra, env[pathKey] || ''].filter(Boolean).join(path.delimiter)
    env.CAMEL_HOME = installRoot
    return env
}

function resolveExecutable(input) {
    const resolved = path.resolve(input)
    const candidates = [resolved]
    if (IS_WINDOWS && !/\.exe$/i.test(resolved)) candidates.push(`${resolved}.exe`)
    for (const candidate of candidates) {
        if (fs.existsSync(candidate) && fs.statSync(candidate).isFile()) return candidate
    }
    fail(`executable not found: ${input}`, 2)
}

function installRootOf(camel) {
    let directory = path.dirname(camel)
    for (let level = 0; level < 4; level += 1) {
        if (fs.existsSync(path.join(directory, 'build-info.json'))) return directory
        const parent = path.dirname(directory)
        if (parent === directory) break
        directory = parent
    }
    return path.dirname(path.dirname(camel))
}

function powerShellNumber(script) {
    if (!IS_WINDOWS) return null
    const result = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script], {
        encoding: 'utf8',
        timeout: 20000,
        maxBuffer: 1024 * 1024,
    })
    if (result.error || result.status !== 0) return null
    const value = Number(String(result.stdout ?? '').trim())
    return Number.isFinite(value) ? value : null
}

function physicalCores() {
    if (IS_WINDOWS) {
        return powerShellNumber('(Get-CimInstance Win32_Processor | Measure-Object -Property NumberOfCores -Sum).Sum')
    }
    if (process.platform === 'linux') {
        try {
            const text = fs.readFileSync('/proc/cpuinfo', 'utf8')
            const pairs = new Set()
            let physical = null
            let core = null
            for (const line of text.split('\n')) {
                const field = line.split(':')[0].trim()
                if (field === 'physical id') physical = line.split(':')[1]?.trim() ?? null
                else if (field === 'core id') core = line.split(':')[1]?.trim() ?? null
                else if (field === '') {
                    if (physical !== null && core !== null) pairs.add(`${physical}:${core}`)
                    physical = null
                    core = null
                }
            }
            return pairs.size > 0 ? pairs.size : null
        } catch {
            return null
        }
    }
    return null
}

function hostInfo() {
    const cpus = os.cpus()
    const available = typeof os.availableParallelism === 'function' ? os.availableParallelism() : cpus.length
    return {
        hostname: os.hostname(),
        platform: process.platform,
        arch: process.arch,
        os: {
            type: os.type(),
            release: os.release(),
            version: os.version(),
        },
        cpu: {
            model: cpus[0]?.model?.trim() ?? null,
            logicalCores: cpus.length,
            physicalCores: physicalCores(),
            availableParallelism: available,
        },
        node: process.version,
        loadNote: process.platform === 'win32' ? 'no 1-minute load average on Windows' : null,
    }
}

function readLoadSample() {
    const sample = { load1: null, cpuPercent: null, note: null }
    if (process.platform === 'linux') {
        try {
            const fields = fs.readFileSync('/proc/loadavg', 'utf8').trim().split(/\s+/)
            const value = Number(fields[0])
            sample.load1 = Number.isFinite(value) ? value : null
        } catch {
            sample.note = '/proc/loadavg is not readable'
        }
    } else if (IS_WINDOWS) {
        sample.cpuPercent = powerShellNumber(
            '(Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage -Average).Average',
        )
        sample.note = 'no 1-minute load average on Windows; the processor load percentage is recorded'
    } else {
        sample.note = 'no 1-minute load average on this platform'
    }
    return sample
}

function invokeChild(command, env, { timeoutMs = CHILD_TIMEOUT_MS, requirePeak = true } = {}) {
    const args = [
        '--timeout-ms',
        String(timeoutMs),
        '--',
        command.exe,
        ...command.args,
    ]
    const result = spawnSync(PYTHON, [CHILD_HELPER, ...args], {
        cwd: ROOT,
        env,
        encoding: 'utf8',
        timeout: timeoutMs + 30000,
        maxBuffer: 4 * 1024 * 1024,
    })
    const described = `${command.exe} ${command.args.join(' ')}`
    if (result.error) throw new Error(`could not start the child measurement for ${described}: ${result.error.message}`)
    const stdout = String(result.stdout ?? '').trim()
    let parsed
    try {
        parsed = JSON.parse(stdout)
    } catch {
        throw new Error(
            `the child measurement for ${described} did not print JSON (status ${result.status}): ${tailOf(result.stderr || stdout)}`,
        )
    }
    if (result.status !== 0 || parsed.error) {
        throw new Error(`the command failed: ${described}: ${parsed.error ?? tailOf(result.stderr || parsed.stderr || '')}`)
    }
    if (parsed.exit !== 0) {
        throw new Error(
            `the command exited ${parsed.exit}: ${described}: ${tailOf(parsed.stderr || parsed.stdout || '')}`,
        )
    }
    if (!(typeof parsed.wall_ms === 'number' && parsed.wall_ms > 0)) {
        throw new Error(`the child measurement for ${described} has no wall time`)
    }
    if (requirePeak && !(typeof parsed.peak_bytes === 'number' && parsed.peak_bytes > 0)) {
        throw new Error(`the child measurement for ${described} has no peak resident memory`)
    }
    return {
        wallMs: parsed.wall_ms,
        peakBytes: parsed.peak_bytes ?? null,
        cpuMs: parsed.cpu_ms ?? null,
    }
}

function childCommandDescription(command) {
    return [command.exe, ...command.args]
        .map((part) => (/\s/.test(part) ? JSON.stringify(part) : part))
        .join(' ')
}

function compileAnchor(compiler, env, scratch) {
    const output = path.join(scratch, IS_WINDOWS ? 'anchor.exe' : 'anchor')
    const result = spawnSync(compiler, ['-O2', '-o', output, ANCHOR_SOURCE], {
        cwd: ROOT,
        env,
        encoding: 'utf8',
        timeout: COMPILE_TIMEOUT_MS,
        maxBuffer: 16 * 1024 * 1024,
    })
    if (result.error) throw new Error(`could not start the anchor compiler "${compiler}": ${result.error.message}`)
    if (result.status !== 0) {
        throw new Error(`the anchor did not compile with "${compiler}": ${tailOf(result.stderr || result.stdout)}`)
    }
    return output
}

function formACommandSet(builds) {
    const commands = {}
    for (const name of ['empty', 'import_math', 'import_nn', 'fib']) {
        commands[name] = { exe: builds[name].exe, args: [] }
    }
    return commands
}

function buildFormA({ camel, installRoot, env, scratch, cxx }) {
    const directory = path.join(scratch, 'form-a')
    fs.mkdirSync(directory, { recursive: true })
    const builds = {}
    for (const [name, relative] of Object.entries(PROGRAMS)) {
        const source = path.join(ROOT, relative)
        const cpp = path.join(directory, `${name}.cpp`)
        const executable = path.join(directory, `${name}${IS_WINDOWS ? '.exe' : ''}`)
        const translation = spawnSync(camel, [source, 'std::cpp', 'std::nop'], {
            cwd: ROOT,
            env,
            encoding: 'utf8',
            timeout: COMPILE_TIMEOUT_MS,
            maxBuffer: 128 * 1024 * 1024,
        })
        if (translation.error) {
            throw new Error(`could not start "${camel} ${relative} std::cpp std::nop": ${translation.error.message}`)
        }
        if (translation.status !== 0) {
            throw new Error(
                `camel did not translate ${relative} with std::cpp: ${tailOf(translation.stderr || translation.stdout)}`,
            )
        }
        if (!String(translation.stdout ?? '').trim()) {
            throw new Error(`camel produced no C++ for ${relative}`)
        }
        fs.writeFileSync(cpp, translation.stdout, 'utf8')
        const bridged = String(translation.stdout).includes('camel/standalone/bridge.h')
        const compileArgs = [
            '-std=c++20',
            '-O2',
            '-ffp-contract=off',
            `-I${path.join(installRoot, 'include')}`,
            cpp,
            '-o',
            executable,
        ]
        if (bridged) {
            if (IS_WINDOWS) {
                compileArgs.push(path.join(installRoot, 'libs', 'libcamel.lib'))
            } else {
                compileArgs.push('-L' + path.join(installRoot, 'libs'), '-lcamel', '-Wl,-rpath,' + path.join(installRoot, 'libs'))
            }
        }
        const compilation = spawnSync(cxx, compileArgs, {
            cwd: ROOT,
            env,
            encoding: 'utf8',
            timeout: COMPILE_TIMEOUT_MS,
            maxBuffer: 16 * 1024 * 1024,
        })
        if (compilation.error) {
            throw new Error(`could not start the C++ compiler "${cxx}": ${compilation.error.message}`)
        }
        if (compilation.status !== 0) {
            throw new Error(
                `the C++ compiler failed on the form-a build of ${relative}: ${tailOf(compilation.stderr || compilation.stdout)}`,
            )
        }
        builds[name] = {
            source: relative,
            sourcePath: source,
            cpp,
            exe: executable,
            bridged,
            builder: 'camel std::cpp std::nop, then CXX with the camel-cpp flags',
            compileArgs,
        }
    }
    return builds
}

function commandSets({ form, camel, formABuilds }) {
    if (form === 'a') {
        return {
            commands: formACommandSet(formABuilds),
            order: ['empty', 'import_math', 'import_nn', 'fib'],
        }
    }
    const source = (name) => path.join(ROOT, PROGRAMS[name])
    const commands = {
        empty: { exe: camel, args: [source('empty')] },
        import_math: { exe: camel, args: [source('import_math')] },
        import_nn: { exe: camel, args: [source('import_nn')] },
        nop: { exe: camel, args: [source('empty'), 'std::nop'] },
        nvm: { exe: camel, args: [source('empty'), 'std::nvm'] },
        fvm: { exe: camel, args: [source('empty'), 'std::fvm'] },
        jit: { exe: camel, args: [source('empty'), 'std::jit'] },
        prl: { exe: camel, args: [source('empty'), 'std::prl'] },
        fib: { exe: camel, args: [source('fib')] },
    }
    return {
        commands,
        order: ['empty', 'import_math', 'import_nn', 'nop', 'nvm', 'fvm', 'jit', 'prl', 'fib'],
    }
}

function initRaw(forms, commandSetsByForm) {
    const raw = {}
    for (const form of forms) {
        raw[form] = {}
        for (const name of commandSetsByForm[form].order) raw[form][name] = { wallMs: [], peakBytes: [] }
    }
    return raw
}

function runTimingCycle({ cycle, forms, commandSetsByForm, raw, env, store }) {
    const formOrder = rotate(forms, cycle)
    for (const form of formOrder) {
        const { commands, order } = commandSetsByForm[form]
        const commandOrder = rotate(order, cycle + forms.indexOf(form))
        for (const name of commandOrder) {
            const reading = invokeChild(commands[name], env)
            if (store) {
                raw[form][name].wallMs.push(reading.wallMs)
                raw[form][name].peakBytes.push(reading.peakBytes)
            }
        }
    }
}

function phaseNumbers(report) {
    if (!report || !Array.isArray(report.phases)) return null
    const sum = (name) => {
        const rows = report.phases.filter((row) => row.name === name)
        if (rows.length === 0) return null
        return rows.reduce((total, row) => total + (Number(row.wall_ns) || 0), 0)
    }
    return {
        compilerLoadNs: sum('compiler_load'),
        cmoLoadNs: sum('cmo_load'),
        modules: report.phases
            .filter((row) => row.name === 'cmo_load')
            .map((row) => String(row.detail || ''))
            .filter(Boolean),
    }
}

function runPhaseProbes({ forms, warmups, samples, camel, env, scratch }) {
    const probeForms = forms.filter((form) => form !== 'a')
    if (probeForms.length === 0) return {}
    const directory = path.join(scratch, 'phases')
    fs.mkdirSync(directory, { recursive: true })
    const raw = {}
    for (const form of probeForms) {
        raw[form] = {}
        for (const name of PHASE_PROGRAMS) {
            raw[form][name] = { compilerLoadNs: [], cmoLoadNs: [], modules: new Set() }
        }
    }
    let sequence = 0
    for (let cycle = 0; cycle < warmups + samples; cycle += 1) {
        const formOrder = rotate(probeForms, cycle)
        const programOrder = rotate(PHASE_PROGRAMS, cycle)
        for (const form of formOrder) {
            for (const name of programOrder) {
                const phaseFile = path.join(directory, `${form}-${name}-${sequence}.json`)
                sequence += 1
                const command = {
                    exe: camel,
                    args: [`--time-phases=${phaseFile}`, path.join(ROOT, PROGRAMS[name])],
                }
                invokeChild(command, env, { requirePeak: false })
                if (cycle < warmups) continue
                const report = readJsonMaybe(phaseFile)
                const numbers = phaseNumbers(report)
                raw[form][name].compilerLoadNs.push(numbers?.compilerLoadNs ?? null)
                raw[form][name].cmoLoadNs.push(numbers?.cmoLoadNs ?? null)
                for (const moduleName of numbers?.modules ?? []) raw[form][name].modules.add(moduleName)
            }
        }
    }
    for (const form of probeForms) {
        for (const name of PHASE_PROGRAMS) {
            raw[form][name].modules = [...raw[form][name].modules].sort()
        }
    }
    return raw
}

function anchorReadingOf(anchorTimes) {
    const value = anchorReading(anchorTimes)
    if (value === null) throw new Error('the anchor produced no positive reading')
    return value
}

function measureOneRound({
    roundNumber,
    forms,
    commandSetsByForm,
    warmups,
    samples,
    anchorRuns,
    anchorExe,
    env,
    scratch,
    camel,
    driftLimit,
    host,
}) {
    const startLoad = readLoadSample()
    const startAnchorTimes = Array.from({ length: anchorRuns }, () => invokeChild({ exe: anchorExe, args: [] }, env).wallMs)
    const startAnchor = anchorReadingOf(startAnchorTimes)

    const raw = initRaw(forms, commandSetsByForm)
    for (let cycle = 0; cycle < warmups; cycle += 1) {
        runTimingCycle({ cycle, forms, commandSetsByForm, raw, env, store: false })
    }
    for (let cycle = 0; cycle < samples; cycle += 1) {
        runTimingCycle({ cycle, forms, commandSetsByForm, raw, env, store: true })
    }

    const phases = runPhaseProbes({ forms, warmups, samples, camel, env, scratch })

    const endLoad = readLoadSample()
    const endAnchorTimes = Array.from({ length: anchorRuns }, () => invokeChild({ exe: anchorExe, args: [] }, env).wallMs)
    const endAnchor = anchorReadingOf(endAnchorTimes)

    const drift = anchorDrift(startAnchor, endAnchor)
    const anchorMs = anchorOf(startAnchor, endAnchor)
    const loads = [startLoad.load1, endLoad.load1].filter((value) => typeof value === 'number' && Number.isFinite(value))
    const loadBlock = {
        load1: loads.length > 0 ? Math.max(...loads) : null,
        nproc: host.cpu.logicalCores,
        availableCores: host.cpu.availableParallelism,
    }
    const window = windowOf(loadBlock, {
        drift,
        limit: driftLimit,
        host: { now: host.hostname, table: null },
    })

    return {
        round: roundNumber,
        comparable: window.comparable !== false,
        anchor: {
            startMs: startAnchor,
            endMs: endAnchor,
            ms: anchorMs,
            drift,
            driftLimit,
            startTimes: startAnchorTimes,
            endTimes: endAnchorTimes,
        },
        load: {
            start: startLoad,
            end: endLoad,
            block: loadBlock,
            window,
        },
        raw: { forms: raw, phases },
    }
}

function timingSummaries(form, round) {
    const raw = round.raw.forms[form]
    const anchorMs = round.anchor.ms
    const summary = (label, values, { allowNonPositive = false } = {}) => {
        const item = readingMedian(values, `${form}/${label}`, { allowNonPositive })
        return { ...item, ratio: item.median / anchorMs }
    }
    const empty = summary('empty', raw.empty.wallMs)
    const resolutionMs = empty.iqr
    const delta = (label, values) => {
        const item = summary(label, values, { allowNonPositive: true })
        return {
            ...item,
            nearZero: Math.abs(item.median) < resolutionMs,
            resolutionMs,
        }
    }
    const result = {
        empty: { ...empty, nearZero: false, resolutionMs },
        import_math: delta(
            'import_math',
            raw.import_math.wallMs.map((value, index) => value - raw.empty.wallMs[index]),
        ),
        import_nn: delta(
            'import_nn',
            raw.import_nn.wallMs.map((value, index) => value - raw.empty.wallMs[index]),
        ),
    }
    if (form !== 'a') {
        for (const executor of EXECUTORS) {
            result[`first_${executor}`] = delta(
                `first_${executor}`,
                raw[executor].wallMs.map((value, index) => value - raw.nop.wallMs[index]),
            )
        }
    }
    return result
}

function memorySummaries(form, round) {
    const raw = round.raw.forms[form]
    const result = {}
    for (const [name, readings] of Object.entries(raw)) {
        const item = summarize(readings.peakBytes)
        result[name] = item
            ? { bytes: item.median, iqr: item.iqr, n: item.n, min: item.min, max: item.max }
            : null
    }
    return result
}

function phaseSummaries(form, round) {
    const raw = round.raw.phases[form]
    if (!raw) return null
    const result = {}
    for (const name of PHASE_PROGRAMS) {
        const item = raw[name]
        result[name] = {
            compilerLoadNs: summarize(item.compilerLoadNs),
            cmoLoadNs: summarize(item.cmoLoadNs),
            modules: item.modules,
        }
    }
    return result
}

function attachSummaries(round, forms) {
    const formsOut = {}
    for (const form of forms) {
        formsOut[form] = {
            timing: timingSummaries(form, round),
            memory: memorySummaries(form, round),
            phases: form === 'a' ? null : phaseSummaries(form, round),
            raw: { commands: round.raw.forms[form] },
        }
        if (form !== 'a') formsOut[form].raw.phases = round.raw.phases[form]
    }
    round.forms = formsOut
    delete round.raw
    return round
}

function compareTwoRounds(rounds, forms) {
    if (rounds.length !== 2) return null
    const [first, second] = rounds
    const timing = []
    const memory = []
    const phases = []

    for (const form of forms) {
        const names = unique([
            ...Object.keys(first.forms[form].timing),
            ...Object.keys(second.forms[form].timing),
        ])
        for (const item of names) {
            const a = first.forms[form].timing[item]
            const b = second.forms[form].timing[item]
            if (!a || !b) {
                timing.push({ form, item, checked: false, reason: 'missing in one round' })
                continue
            }
            const noise = Math.max(a.noise, b.noise, NOISE_FLOOR)
            const difference = Math.abs(a.ratio - b.ratio)
            const relativeDifference = difference / Math.min(Math.abs(a.ratio), Math.abs(b.ratio))
            timing.push({
                form,
                item,
                round1: { ms: a.median, ratio: a.ratio, noise: a.noise },
                round2: { ms: b.median, ratio: b.ratio, noise: b.noise },
                nearZero: Boolean(a.nearZero || b.nearZero),
                difference,
                relativeDifference,
                noise,
                passed: relativeDifference <= noise,
            })
        }

        const commands = unique([
            ...Object.keys(first.forms[form].memory),
            ...Object.keys(second.forms[form].memory),
        ])
        for (const command of commands) {
            const a = first.forms[form].memory[command]
            const b = second.forms[form].memory[command]
            if (!a || !b) {
                memory.push({ form, command, checked: false, reason: 'missing in one round' })
                continue
            }
            const difference = Math.abs(a.bytes - b.bytes)
            const limitBytes = Math.max(MEMORY_RATIO * Math.min(a.bytes, b.bytes), MEMORY_FLOOR_BYTES)
            memory.push({
                form,
                command,
                round1: a.bytes,
                round2: b.bytes,
                difference,
                relativeDifference: difference / Math.min(a.bytes, b.bytes),
                noise: Math.max(a.iqr / a.bytes, b.iqr / b.bytes, MEMORY_RATIO),
                limitBytes,
                passed: difference <= limitBytes,
            })
        }

        if (form !== 'a' && first.forms[form].phases && second.forms[form].phases) {
            for (const name of PHASE_PROGRAMS) {
                for (const metric of ['compilerLoadNs', 'cmoLoadNs']) {
                    const a = first.forms[form].phases[name][metric]
                    const b = second.forms[form].phases[name][metric]
                    if (!a || !b) {
                        phases.push({ form, program: name, metric, checked: false, reason: 'missing in one round' })
                        continue
                    }
                    const timingNoise =
                        Math.max(
                            first.forms[form].timing[name]?.noise ?? NOISE_FLOOR,
                            second.forms[form].timing[name]?.noise ?? NOISE_FLOOR,
                            NOISE_FLOOR,
                        )
                    const relativeDifference =
                        Math.abs(a.median - b.median) / Math.min(a.median, b.median)
                    phases.push({
                        form,
                        program: name,
                        metric,
                        round1Ns: a.median,
                        round2Ns: b.median,
                        relativeDifference,
                        noise: timingNoise,
                        passed: relativeDifference <= timingNoise,
                        decides: false,
                    })
                }
            }
        }
    }

    const timingOk = timing.every((check) => check.passed === true)
    const memoryOk = memory.every((check) => check.passed === true)
    return {
        policy: {
            timing: 'relative difference of the two round ratios <= max(round1 noise, round2 noise, 3%); divided by the smaller magnitude',
            memory: 'absolute difference of the two round byte medians <= max(2% of the smaller, 1 MiB)',
            phases: 'reported, does not decide',
        },
        ok: timingOk && memoryOk,
        timing,
        memory,
        phases,
    }
}

function finalForms(rounds, forms) {
    const result = {}
    for (const form of forms) {
        const timing = {}
        const names = unique([
            ...Object.keys(rounds[0].forms[form].timing),
            ...(rounds[1] ? Object.keys(rounds[1].forms[form].timing) : []),
        ])
        for (const item of names) {
            const values = rounds.map((round) => round.forms[form].timing[item]).filter(Boolean)
            if (values.length === 0) continue
            timing[item] = {
                ratio: values.reduce((total, value) => total + value.ratio, 0) / values.length,
                ms: values.reduce((total, value) => total + value.median, 0) / values.length,
                noise: Math.max(...values.map((value) => value.noise)),
                iqr: Math.max(...values.map((value) => value.iqr)),
                nearZero: values.some((value) => value.nearZero),
                resolutionMs: Math.max(...values.map((value) => value.resolutionMs ?? 0)),
                rounds: values.map((value) => value.ratio),
            }
        }
        const memory = {}
        const commands = unique([
            ...Object.keys(rounds[0].forms[form].memory),
            ...(rounds[1] ? Object.keys(rounds[1].forms[form].memory) : []),
        ])
        for (const command of commands) {
            const values = rounds.map((round) => round.forms[form].memory[command]).filter(Boolean)
            if (values.length === 0) continue
            memory[command] = {
                bytes: Math.round(values.reduce((total, value) => total + value.bytes, 0) / values.length),
                iqr: Math.max(...values.map((value) => value.iqr)),
                rounds: values.map((value) => Math.round(value.bytes)),
            }
        }
        const phases = {}
        if (form !== 'a' && rounds[0].forms[form].phases) {
            for (const name of PHASE_PROGRAMS) {
                phases[name] = { modules: rounds[0].forms[form].phases[name].modules }
                for (const metric of ['compilerLoadNs', 'cmoLoadNs']) {
                    const values = rounds
                        .map((round) => round.forms[form].phases?.[name]?.[metric])
                        .filter(Boolean)
                    if (values.length === 0) {
                        phases[name][metric] = null
                    } else {
                        phases[name][metric] = {
                            medianNs: values.reduce((total, value) => total + value.median, 0) / values.length,
                            iqr: Math.max(...values.map((value) => value.iqr)),
                            rounds: values.map((value) => value.median),
                        }
                    }
                }
            }
        }
        result[form] = { timing, memory, phases: form === 'a' ? null : phases }
    }
    return result
}

function printHeader({ host, provenance, settings, camel, anchorCompiler, cxx, driftLimit }) {
    const build = provenance.build
    console.log('load readings')
    console.log(`  host:      ${host.hostname}  ${host.cpu.model ?? 'unknown CPU'}  ${host.cpu.logicalCores} logical / ${host.cpu.physicalCores ?? '?'} physical cores  ${host.os.version} ${host.os.release}`)
    console.log(`  commit:    ${provenance.head ?? '(unreadable)'}  tree clean: ${provenance.treeClean ? 'yes' : 'no'}`)
    console.log(`  build:     ${build?.config ?? '(no build-info)'} ${build?.revision ?? '(no revision)'} dirty=${build?.dirty ?? '?'} via ${camel}`)
    console.log(`  forms:     ${settings.forms.join(', ')}`)
    console.log(`  sampling:  ${settings.warmups} warm-up + ${settings.samples} measured runs per reading, ${settings.rounds} round(s), anchor ${settings.anchorRuns} runs each side, drift limit ${driftLimit}`)
    console.log(`  compilers: anchor=${anchorCompiler}${provenance.anchorCompilerIsDefault ? ' (default)' : ' (CC)'}  CXX=${cxx}${provenance.cxxIsDefault ? ' (default)' : ''}`)
    console.log(`  programs:  ${Object.values(PROGRAMS).join(', ')}`)
    console.log('')
}

function printTables(rounds, twoRound, forms) {
    console.log('timing (wall; median ms and ratio to the round anchor; noise = max(IQR/median, 3%))')
    console.log(
        'form      item          r1 ms    r1 ratio  r1 noise  r2 ms    r2 ratio  r2 noise  diff%    noise%   two-round',
    )
    for (const form of forms) {
        for (const item of Object.keys(rounds[0].forms[form].timing)) {
            const first = rounds[0].forms[form].timing[item]
            const second = rounds[1]?.forms[form].timing[item]
            const check = twoRound?.timing.find((entry) => entry.form === form && entry.item === item)
            const verdictBase = check ? (check.checked === false ? 'unchecked' : check.passed ? 'ok' : 'fail') : 'n/a'
            const nearZero = first.nearZero || second?.nearZero
            const verdict = `${verdictBase}${nearZero ? ' [near-zero]' : ''}`
            console.log(
                [
                    form.padEnd(9),
                    item.padEnd(13),
                    formatMs(first.median).padStart(8),
                    formatRatio(first.ratio).padStart(10),
                    formatPercent(first.noise).padStart(9),
                    formatMs(second?.median).padStart(8),
                    formatRatio(second?.ratio).padStart(10),
                    formatPercent(second?.noise).padStart(9),
                    formatPercent(check?.relativeDifference).padStart(8),
                    formatPercent(check?.noise).padStart(8),
                    verdict,
                ].join('  '),
            )
        }
    }
    console.log('')
    console.log('memory (peak resident, median; bytes)')
    console.log('form      program       r1 bytes     r2 bytes     diff%     limit      two-round')
    for (const form of forms) {
        for (const command of Object.keys(rounds[0].forms[form].memory)) {
            const first = rounds[0].forms[form].memory[command]
            const second = rounds[1]?.forms[form].memory[command]
            const check = twoRound?.memory.find((entry) => entry.form === form && entry.command === command)
            console.log(
                [
                    form.padEnd(9),
                    command.padEnd(12),
                    String(Math.round(first?.bytes ?? NaN)).padStart(12),
                    String(second ? Math.round(second.bytes) : '-').padStart(12),
                    formatPercent(check?.relativeDifference).padStart(8),
                    formatBytes(check?.limitBytes).padStart(10),
                    check ? (check.passed ? 'ok' : 'fail') : 'n/a',
                ].join('  '),
            )
        }
    }
    console.log('')
    console.log('phases (median; --time-phases runs separate from the timed runs)')
    console.log('form      program       compiler_load (r1 / r2)      cmo_load (r1 / r2)               modules')
    for (const form of forms) {
        const phases = rounds[0].forms[form].phases
        if (!phases) continue
        for (const name of PHASE_PROGRAMS) {
            const first = phases[name]
            const second = rounds[1]?.forms[form].phases?.[name]
            const part = (metric) => `${formatNs(first?.[metric]?.median)}${second ? ' / ' + formatNs(second[metric]?.median) : ''}`
            console.log(
                [
                    form.padEnd(9),
                    name.padEnd(12),
                    part('compilerLoadNs').padEnd(30),
                    part('cmoLoadNs').padEnd(32),
                    (first?.modules ?? []).join(','),
                ].join('  '),
            )
        }
    }
    console.log('')
}

function runReadings(cli) {
    const forms = listOption(cli, '--form', ['baseline', 'a'])
    for (const form of forms) {
        if (!FORMS.includes(form)) fail(`unknown form '${form}'; known forms: ${FORMS.join(', ')}`, 2)
    }
    const camelArgument = cli.value('--camel', '')
    if (camelArgument === '') fail('--camel <install>/bin/camel is required', 2)
    const roundsRequested = integerOption(cli, '--rounds', 2)
    const samples = integerOption(cli, '--samples', 21)
    const warmups = integerOption(cli, '--warmups', 3, { min: 0 })
    const anchorRuns = integerOption(cli, '--anchor-runs', 5)
    const roundAttempts = integerOption(cli, '--round-attempts', 3)
    const writeBaselineArgument = cli.value('--write-baseline', '')
    const writeBaselinePath = writeBaselineArgument === '' ? null : path.resolve(writeBaselineArgument)
    const jsonArgument = cli.value('--json', '')
    const jsonPath = jsonArgument === '' ? null : path.resolve(jsonArgument)
    if (writeBaselinePath && jsonPath && path.resolve(writeBaselinePath) === path.resolve(jsonPath)) {
        fail('--json and --write-baseline must name different files', 2)
    }
    if (writeBaselinePath) {
        if (roundsRequested !== 2) fail('--write-baseline requires exactly 2 rounds', 2)
        if (samples !== 21) fail('--write-baseline requires exactly 21 measured runs', 2)
        if (warmups !== 3) fail('--write-baseline requires exactly 3 warm-up runs', 2)
        if (anchorRuns < 5) fail('--write-baseline requires at least 5 anchor runs each side', 2)
        if (!forms.includes('baseline') || !forms.includes('a')) {
            fail('--write-baseline requires both the baseline and the standalone form', 2)
        }
    }

    const camel = resolveExecutable(camelArgument)
    const installRoot = installRootOf(camel)
    const env = withInstallEnvironment(installRoot)
    const buildInfoPath = path.join(installRoot, 'build-info.json')
    const buildInfo = readJsonMaybe(buildInfoPath)
    const host = hostInfo()
    const cxxArgument = process.env.CXX || ''
    const cxx = cxxArgument || (IS_WINDOWS ? 'clang++' : 'c++')
    const anchorCompilerArgument = process.env.CC || ''
    const anchorCompiler = anchorCompilerArgument || (IS_WINDOWS ? 'clang' : 'cc')
    const perfTable = readJsonMaybe(PERF_TABLE)
    const driftLimit =
        typeof perfTable?.limits?.anchorDrift === 'number' && Number.isFinite(perfTable.limits.anchorDrift)
            ? perfTable.limits.anchorDrift
            : 0.2
    if (typeof perfTable?.limits?.anchorDrift !== 'number') {
        warning(`no anchorDrift in ${path.relative(ROOT, PERF_TABLE)}; using ${driftLimit}`)
    }

    const startedAt = nowIso()
    const startState = gitState()
    const provenance = {
        head: startState.head,
        treeClean: startState.clean,
        headAtStart: startState.head,
        headAtEnd: null,
        treeCleanAtEnd: null,
        headUnchanged: null,
        buildInfoPath,
        build: buildInfo
            ? {
                  config: buildInfo.config ?? null,
                  revision: buildInfo.revision ?? null,
                  dirty: buildInfo.dirty ?? null,
                  dirtyCount: buildInfo.dirtyCount ?? null,
                  builtAt: buildInfo.builtAt ?? null,
                  tag: buildInfo.tag ?? null,
                  git: buildInfo.git ?? null,
              }
            : null,
        matchesHead: Boolean(buildInfo && buildInfo.revision && startState.head && buildInfo.revision === startState.head),
        anchorCompilerIsDefault: anchorCompilerArgument === '',
        cxxIsDefault: cxxArgument === '',
        anchorCompiler,
        cxx,
    }

    if (writeBaselinePath) {
        const problems = []
        if (!startState.clean) problems.push('working tree is not clean')
        if (!startState.head) problems.push(`HEAD is unreadable: ${startState.headError ?? 'unknown error'}`)
        if (!buildInfo) problems.push(`no usable ${path.join(installRoot, 'build-info.json')}`)
        if (buildInfo && buildInfo.config !== 'Release') problems.push(`build config is ${buildInfo.config}, not Release`)
        if (buildInfo && buildInfo.dirty !== false) problems.push(`build is dirty (dirty=${buildInfo.dirty})`)
        if (buildInfo && buildInfo.revision !== startState.head) {
            problems.push(`build revision ${buildInfo.revision} is not HEAD ${startState.head}`)
        }
        if (problems.length > 0) fail(`refusing to write a baseline: ${problems.join('; ')}`, 1)
    } else if (!provenance.matchesHead || !provenance.treeClean || provenance.build?.config !== 'Release' || provenance.build?.dirty !== false) {
        warning(
            `provenance is not baseline-clean (clean=${provenance.treeClean}, config=${provenance.build?.config}, dirty=${provenance.build?.dirty}, revision=${provenance.build?.revision}, head=${provenance.head}); this is a reading, not a baseline`,
        )
    }

    printHeader({
        host,
        provenance,
        settings: { forms, warmups, samples, rounds: roundsRequested, anchorRuns },
        camel,
        anchorCompiler,
        cxx,
        driftLimit,
    })

    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-load-readings-'))
    try {
        const anchorExe = compileAnchor(anchorCompiler, env, scratch)
        let formABuilds = null
        let formABuildSummary = null
        if (forms.includes('a')) {
            formABuilds = buildFormA({ camel, installRoot, env, scratch, cxx })
            formABuildSummary = {
                builder: 'camel <file> std::cpp std::nop, then CXX with the camel-cpp flags',
                cxx,
                bridged: Object.fromEntries(Object.entries(formABuilds).map(([name, build]) => [name, build.bridged])),
                sources: Object.fromEntries(Object.entries(formABuilds).map(([name, build]) => [name, build.source])),
            }
        }
        const commandSetsByForm = Object.fromEntries(forms.map((form) => [form, commandSets({ form, camel, formABuilds })]))

        const rounds = []
        const discarded = []
        for (let roundNumber = 1; roundNumber <= roundsRequested; roundNumber += 1) {
            let accepted = null
            for (let attempt = 1; attempt <= roundAttempts; attempt += 1) {
                warning(`round ${roundNumber}/${roundsRequested}, attempt ${attempt}/${roundAttempts} ...`)
                const candidate = measureOneRound({
                    roundNumber,
                    forms,
                    commandSetsByForm,
                    warmups,
                    samples,
                    anchorRuns,
                    anchorExe,
                    env,
                    scratch,
                    camel,
                    driftLimit,
                    host,
                })
                if (candidate.comparable) {
                    accepted = attachSummaries(candidate, forms)
                    break
                }
                discarded.push({
                    round: roundNumber,
                    attempt,
                    anchor: {
                        startMs: candidate.anchor.startMs,
                        endMs: candidate.anchor.endMs,
                        drift: candidate.anchor.drift,
                        driftLimit: candidate.anchor.driftLimit,
                    },
                    load: candidate.load,
                    window: candidate.load.window,
                })
                warning(
                    `round ${roundNumber} attempt ${attempt} not comparable: ${candidate.load.window.sentence ?? 'anchor drift'}`,
                )
            }
            if (!accepted) fail(`round ${roundNumber} had no comparable window in ${roundAttempts} attempt(s)`, 1)
            rounds.push(accepted)
            warning(
                `round ${roundNumber} accepted: anchor ${formatMs(accepted.anchor.ms)} ms, drift ${formatPercent(accepted.anchor.drift)}`,
            )
        }

        const twoRound = compareTwoRounds(rounds, forms)
        if (writeBaselinePath && !twoRound?.ok) {
            warning('the two rounds do not agree within the noise; baseline not written')
        }

        const finishedAt = nowIso()
        const endState = gitState()
        provenance.headAtEnd = endState.head
        provenance.treeCleanAtEnd = endState.clean
        provenance.headUnchanged = Boolean(startState.head && endState.head === startState.head)
        if (!provenance.headUnchanged) {
            fail(`HEAD changed during the reading (${startState.head} -> ${endState.head}); the reading is invalid`, 1)
        }
        if (writeBaselinePath && !endState.clean) {
            // The raw JSON may be inside the tree; it must be an ignored path when a baseline is written.
            const statusLine = tailOf(endState.porcelain ?? '', 500)
            fail(`the working tree is not clean after the reading; baseline not written (${statusLine})`, 1)
        }

        const final = finalForms(rounds, forms)
        const readings = {
            schema: 'camel-load-readings/1',
            metric: 'wall',
            startedAt,
            finishedAt,
            hostname: host.hostname,
            machine: host,
            anchor: {
                ms:
                    rounds.reduce((total, round) => total + round.anchor.ms, 0) / rounds.length,
                host: host.hostname,
                compiler: anchorCompiler,
                runsPerSide: anchorRuns,
                driftLimit,
            },
            provenance,
            settings: {
                forms,
                rounds: roundsRequested,
                warmups,
                samples,
                anchorRuns,
                roundAttempts,
                driftLimit,
                noiseFloor: NOISE_FLOOR,
                memoryRatio: MEMORY_RATIO,
                memoryFloorBytes: MEMORY_FLOOR_BYTES,
                childTimeoutMs: CHILD_TIMEOUT_MS,
                testPrograms: TEST_PROGRAMS,
                formABuilder: formABuildSummary,
                commands: Object.fromEntries(
                    forms.map((form) => [
                        form,
                        Object.fromEntries(
                            Object.entries(commandSetsByForm[form].commands).map(([name, command]) => [
                                name,
                                { exe: command.exe, args: command.args, description: childCommandDescription(command) },
                            ]),
                        ),
                    ]),
                ),
            },
            forms: final,
            rounds,
            discarded,
            twoRound,
            unavailable: {
                linux:
                    '缺: no quiet Linux measurement host was available; the build host is not used for these timing readings',
            },
        }

        printTables(rounds, twoRound, forms)
        if (writeBaselinePath) {
            console.log(
                `two-round verdict: ${twoRound?.ok ? 'within noise' : 'NOT within noise'}; baseline ${twoRound?.ok ? 'written' : 'not written'}`,
            )
        }

        if (jsonPath) {
            writeJson(jsonPath, readings)
            console.log(`raw readings: ${jsonPath}`)
        } else {
            console.log('')
            console.log(JSON.stringify(readings, null, 2))
        }

        if (writeBaselinePath && twoRound?.ok) {
            const baseline = {
                schema: 'camel-load-baseline/1',
                metric: 'wall',
                createdBy: 'scripts/load-readings.mjs',
                startedAt,
                finishedAt,
                limits: {
                    noiseFloor: NOISE_FLOOR,
                    memoryRatio: MEMORY_RATIO,
                    memoryFloorBytes: MEMORY_FLOOR_BYTES,
                    anchorDrift: driftLimit,
                },
                anchor: readings.anchor,
                hostname: host.hostname,
                machine: host,
                revision: provenance.head,
                measuredTree: provenance.head,
                build: provenance.build,
                target: {
                    camel,
                    install: installRoot,
                    buildInfo: path.relative(installRoot, buildInfoPath),
                    forms,
                },
                testPrograms: TEST_PROGRAMS,
                formABuilder: formABuildSummary,
                forms: final,
                rounds,
                twoRound,
                discarded,
                unavailable: readings.unavailable,
                note:
                    'Timing deltas are import minus empty and executor minus std::nop. Memory is peak resident per program. ' +
                    'Each round is normalised by its own anchor; the baseline records the mean of the two round ratios, ' +
                    'the larger of the two round noises, and the memory medians. A timing item is nearZero when its absolute ' +
                    'median is below the same round empty run\'s interquartile range, the process-start variation; its relative ' +
                    'noise is still recorded literally, but it is not a meaningful relative figure for such a delta. Form a is ' +
                    'built with camel std::cpp std::nop and CXX, because camel-cpp at this revision runs the program during ' +
                    'translation and appends its stdout to the generated C++ file.',
            }
            writeJson(writeBaselinePath, baseline)
            console.log(`baseline: ${writeBaselinePath}`)
        }

        if (!writeBaselinePath && !twoRound) {
            console.log('two-round verdict: n/a (not two rounds)')
        }
        if (twoRound && !twoRound.ok) process.exitCode = 1
        if (writeBaselinePath && !twoRound?.ok) process.exitCode = 1
    } finally {
        try {
            fs.rmSync(scratch, { recursive: true, force: true })
        } catch {
            // A leftover temporary directory is not a reading.
        }
    }
}

// ---- incremental-build gauge -------------------------------------------------------------

function probeFile(probe) {
    const relative = INCREMENTAL_PROBES[probe]
    if (!relative) fail(`unknown probe '${probe}'; known probes: ${Object.keys(INCREMENTAL_PROBES).join(', ')}`, 2)
    return path.join(ROOT, relative)
}

function probeFunctionName(probe) {
    return `camelLoadReadingProbe${probe.charAt(0).toUpperCase()}${probe.slice(1)}`
}

function probeText(probe) {
    return `\n[[maybe_unused]] static int ${probeFunctionName(probe)}() { return 0; }\n`
}

function runIncremental(cli) {
    const buildDirArgument = cli.value('--build-dir', '')
    const buildDir = path.resolve(buildDirArgument || path.join(ROOT, 'build'))
    const configs = listOption(cli, '--config', ['Debug', 'Release'])
    const repeats = integerOption(cli, '--repeats', 5)
    const probes = listOption(cli, '--probe', Object.keys(INCREMENTAL_PROBES)).flatMap((probe) =>
        probe === 'all' ? Object.keys(INCREMENTAL_PROBES) : [probe],
    )
    const probeList = unique(probes)
    for (const probe of probeList) probeFile(probe)
    const fastLayer = cli.has('--fast-layer') || !cli.has('--no-fast-layer')
    if (cli.has('--fast-layer') && cli.has('--no-fast-layer')) fail('choose at most one of --fast-layer and --no-fast-layer', 2)
    const fastRepeats = integerOption(cli, '--fast-repeats', 1)
    const fastJobs = integerOption(
        cli,
        '--fast-jobs',
        typeof os.availableParallelism === 'function' ? os.availableParallelism() : os.cpus().length,
    )
    const noWarm = cli.has('--no-warm')
    const dryRun = cli.has('--dry-run')
    const jsonArgument = cli.value('--json', '')
    const jsonPath = jsonArgument === '' ? null : path.resolve(jsonArgument)

    const startState = gitState()
    if (!startState.clean) fail('the working tree must be clean before an incremental-build reading', 1)
    if (!dryRun && !fs.existsSync(path.join(buildDir, 'CMakeCache.txt'))) {
        fail(`no configured CMake build at ${buildDir}; configure or pass --build-dir`, 1)
    }

    const host = hostInfo()
    const startedAt = nowIso()
    const provenance = {
        head: startState.head,
        treeClean: startState.clean,
        headAtStart: startState.head,
        headAtEnd: null,
        treeCleanAtEnd: null,
        headUnchanged: null,
    }
    console.log('incremental-build gauge')
    console.log(`  host:    ${host.hostname}  ${host.cpu.model ?? 'unknown CPU'}  ${host.cpu.logicalCores} logical / ${host.cpu.physicalCores ?? '?'} physical cores`)
    console.log(`  commit:  ${provenance.head ?? '(unreadable)'}  tree clean: ${provenance.treeClean ? 'yes' : 'no'}`)
    console.log(`  build:   ${buildDir}  configs: ${configs.join(', ')}  repeats: ${repeats}`)
    console.log(`  probes:  ${probeList.join(', ')}`)
    console.log(`  fast:    ${fastLayer && !dryRun ? `node scripts/test.js --jobs ${fastJobs}` : 'not measured'}`)
    console.log('')

    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-load-incremental-'))
    const active = { file: null, original: null, probe: null }
    const restore = () => {
        if (active.file || active.original) {
            if (active.file && active.original) fs.writeFileSync(active.file, active.original)
            active.file = null
            active.original = null
            active.probe = null
        }
    }
    const onSignal = (signal) => {
        try {
            restore()
        } finally {
            process.exit(signal === 'SIGINT' ? 130 : 143)
        }
    }
    process.on('SIGINT', onSignal)
    process.on('SIGTERM', onSignal)

    const runLogged = (command, args, logName) => {
        const logPath = path.join(scratch, logName)
        const fd = fs.openSync(logPath, 'w')
        const start = performance.now()
        const result = spawnSync(command, args, {
            cwd: ROOT,
            env: process.env,
            stdio: ['ignore', fd, fd],
            timeout: BUILD_TIMEOUT_MS,
        })
        const wallMs = performance.now() - start
        fs.closeSync(fd)
        if (result.error) {
            throw new Error(`could not run ${command} ${args.join(' ')}: ${result.error.message}`)
        }
        if (result.status !== 0) {
            throw new Error(`${command} ${args.join(' ')} exited ${result.status}: ${tailOf(fs.readFileSync(logPath, 'utf8'))}`)
        }
        return { wallMs, log: logPath }
    }

    const buildArgs = (config) => ['--build', buildDir, '--config', config]
    const applyProbe = (probe) => {
        const file = probeFile(probe)
        if (active.file) throw new Error(`an earlier probe is still active at ${active.file}`)
        const original = fs.readFileSync(file)
        active.file = file
        active.original = original
        active.probe = probe
        const prefix = original.length > 0 && original[original.length - 1] === 0x0a ? '' : '\n'
        fs.writeFileSync(file, Buffer.concat([original, Buffer.from(prefix + probeText(probe))]))
        const current = fs.readFileSync(file)
        if (!current.includes(Buffer.from(probeFunctionName(probe)))) {
            throw new Error(`the probe was not written into ${path.relative(ROOT, file)}`)
        }
    }
    const restoreProbe = () => {
        if (!active.file) return
        const file = active.file
        const original = active.original
        fs.writeFileSync(file, original)
        const restored = fs.readFileSync(file)
        active.file = null
        active.original = null
        active.probe = null
        if (Buffer.compare(restored, original) !== 0) {
            throw new Error(`the probe file ${path.relative(ROOT, file)} was not restored byte for byte`)
        }
    }

    const readings = {
        schema: 'camel-load-incremental/1',
        startedAt,
        hostname: host.hostname,
        machine: host,
        provenance,
        settings: {
            buildDir,
            configs,
            repeats,
            probes: probeList,
            fastLayer: fastLayer && !dryRun,
            fastRepeats,
            fastJobs,
            warmBuilds: !noWarm,
            dryRun,
            probeFiles: Object.fromEntries(probeList.map((probe) => [probe, INCREMENTAL_PROBES[probe]])),
            buildCommand: 'cmake --build <buildDir> --config <config>',
            fastCommand: fastLayer && !dryRun ? `node scripts/test.js --jobs ${fastJobs}` : null,
            buildTimeoutMs: BUILD_TIMEOUT_MS,
        },
        incremental: {
            warmBuilds: {},
            results: {},
            restoreBuilds: [],
        },
        fastLayer: null,
        dryRun,
    }

    try {
        if (dryRun) {
            const checked = []
            for (const probe of probeList) {
                applyProbe(probe)
                checked.push({ probe, file: INCREMENTAL_PROBES[probe], functionName: probeFunctionName(probe), restored: true })
                restoreProbe()
            }
            readings.incremental.dryRun = { probes: checked, note: 'probes were appended and restored; nothing was built or run' }
            console.log('dry run: probes appended and restored, nothing built or tested')
            for (const item of checked) console.log(`  ${item.probe.padEnd(13)} ${item.file}`)
        } else {
            if (!noWarm) {
                for (const config of configs) {
                    warning(`warming ${config} ...`)
                    const result = runLogged('cmake', buildArgs(config), `warm-${config}.log`)
                    readings.incremental.warmBuilds[config] = { wallMs: result.wallMs }
                }
            }
            for (const config of configs) {
                readings.incremental.results[config] = {}
                for (const probe of probeList) {
                    const repetitions = []
                    for (let repeat = 1; repeat <= repeats; repeat += 1) {
                        warning(`${config} ${probe} ${repeat}/${repeats} ...`)
                        applyProbe(probe)
                        let measured
                        try {
                            measured = runLogged('cmake', buildArgs(config), `build-${config}-${probe}-${repeat}.log`)
                        } finally {
                            restoreProbe()
                        }
                        repetitions.push({
                            repeat,
                            wallMs: measured.wallMs,
                        })
                        const restored = runLogged('cmake', buildArgs(config), `restore-${config}-${probe}-${repeat}.log`)
                        readings.incremental.restoreBuilds.push({
                            config,
                            probe,
                            repeat,
                            wallMs: restored.wallMs,
                        })
                    }
                    readings.incremental.results[config][probe] = {
                        repetitions,
                        summary: summarize(repetitions.map((entry) => entry.wallMs)),
                    }
                }
            }
            if (fastLayer) {
                const times = []
                for (let repeat = 1; repeat <= fastRepeats; repeat += 1) {
                    warning(`fast layer ${repeat}/${fastRepeats} ...`)
                    const result = runLogged(process.execPath, ['scripts/test.js', '--jobs', String(fastJobs)], `fast-${repeat}.log`)
                    times.push(result.wallMs)
                }
                readings.fastLayer = {
                    command: `node scripts/test.js --jobs ${fastJobs}`,
                    jobs: fastJobs,
                    times,
                    medianMs: median(times),
                }
            }
        }

        const finishedAt = nowIso()
        const endState = gitState()
        provenance.headAtEnd = endState.head
        provenance.treeCleanAtEnd = endState.clean
        provenance.headUnchanged = Boolean(startState.head && endState.head === startState.head)
        readings.finishedAt = finishedAt
        if (!provenance.headUnchanged) fail(`HEAD changed during the incremental reading (${startState.head} -> ${endState.head})`, 1)
        if (!endState.clean) fail(`the working tree is not clean after the incremental reading: ${tailOf(endState.porcelain, 500)}`, 1)

        if (dryRun) {
            // The probe mechanics were checked; the summary table below is intentionally empty.
        } else {
            console.log('incremental builds (wall ms)')
            console.log(
                [
                    'config'.padEnd(8),
                    'probe'.padEnd(13),
                    ...Array.from({ length: repeats }, (_, index) => `r${index + 1}`.padStart(8)),
                    'median'.padStart(8),
                    'IQR'.padStart(8),
                ].join('  '),
            )
            for (const config of configs) {
                for (const probe of probeList) {
                    const rows = readings.incremental.results[config][probe]
                    const times = rows.repetitions.map((row) => row.wallMs)
                    const summary = rows.summary
                    const cells = times.map((time) => formatMs(time).padStart(8)).join('  ')
                    console.log(
                        [
                            config.padEnd(8),
                            probe.padEnd(13),
                            cells,
                            formatMs(summary?.median).padStart(8),
                            formatMs(summary?.iqr).padStart(8),
                        ].join('  '),
                    )
                }
            }
            if (readings.incremental.warmBuilds && Object.keys(readings.incremental.warmBuilds).length > 0) {
                console.log('warm builds (uncounted): ' + Object.entries(readings.incremental.warmBuilds).map(([config, value]) => `${config} ${formatMs(value.wallMs)} ms`).join(', '))
            }
            if (readings.fastLayer) {
                console.log(
                    `fast layer: ${readings.fastLayer.command}; median ${formatMs(readings.fastLayer.medianMs)} ms; runs ${readings.fastLayer.times.map(formatMs).join(', ')}`,
                )
            }
            console.log('')
        }

        if (jsonPath) {
            writeJson(jsonPath, readings)
            console.log(`readings: ${jsonPath}`)
        } else {
            console.log(JSON.stringify(readings, null, 2))
        }
    } finally {
        restore()
        process.off('SIGINT', onSignal)
        process.off('SIGTERM', onSignal)
        try {
            fs.rmSync(scratch, { recursive: true, force: true })
        } catch {
            // A leftover temporary directory is not a reading.
        }
    }
}

// ---- entry ---------------------------------------------------------------------------------

const cli = parseOptions(process.argv.slice(2), {
    label: 'load-readings',
    usage: USAGE,
    options: [
        { name: '--camel', value: true },
        { name: '--form', value: true },
        { name: '--rounds', value: true },
        { name: '--samples', value: true },
        { name: '--warmups', value: true },
        { name: '--anchor-runs', value: true },
        { name: '--round-attempts', value: true },
        { name: '--json', value: true },
        { name: '--write-baseline', value: true },
        { name: '--incremental' },
        { name: '--build-dir', value: true },
        { name: '--config', value: true },
        { name: '--repeats', value: true },
        { name: '--probe', value: true },
        { name: '--fast-layer' },
        { name: '--no-fast-layer' },
        { name: '--fast-repeats', value: true },
        { name: '--fast-jobs', value: true },
        { name: '--no-warm' },
        { name: '--dry-run' },
        { name: '--help' },
    ],
})

if (cli.has('--help')) {
    console.log(USAGE)
    process.exit(0)
}

const incremental = cli.has('--incremental')
if (incremental) {
    if (cli.has('--camel')) fail('--incremental and --camel are different modes; give one', 2)
    if (cli.has('--write-baseline')) fail('--write-baseline belongs to the reading mode', 2)
    if (cli.has('--form')) fail('--form belongs to the reading mode', 2)
    runIncremental(cli)
} else {
    const incrementalOnly = [
        '--build-dir',
        '--config',
        '--repeats',
        '--probe',
        '--fast-layer',
        '--no-fast-layer',
        '--fast-repeats',
        '--fast-jobs',
        '--no-warm',
        '--dry-run',
    ]
    const stray = incrementalOnly.find((name) => cli.has(name))
    if (stray) fail(`${stray} belongs to --incremental mode`, 2)
    runReadings(cli)
}