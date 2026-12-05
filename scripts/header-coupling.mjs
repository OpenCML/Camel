#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// How coupled this tree's headers are: for each header, the number of translation units whose
// compile reads it. That number is also what one edit to the header rebuilds -- one object per unit
// -- which is the cost docs/design/architecture/README.cn.md section 9 names (`graph.h` read by 359
// units, six or seven minutes for a real change) and what "header coupling halved" is measured
// against.
//
// The reading is the compiler's dependency list, the same list a build writes into
// `<build>/.ninja_deps`. There are two ways to read it and one table:
//
//   node scripts/header-coupling.mjs --build-dir <dir>        ask the compiler for every unit's list,
//                                                             with the flags the build itself uses
//                                                             (compile_commands.json of a configured
//                                                             CMake build tree)
//   node scripts/header-coupling.mjs --from-ninja-deps <file> read `ninja -t deps` output, for a
//                                                             build tree that has been built
//
// The second is the authority when a full build exists. The first reads the same list without a
// build: `-M` stops after the preprocessor, so the tree needs no objects and no code generation,
// which is what lets the reading be taken on a checkout that has never compiled this tree, and
// `--from-ninja-deps` check it against a built one. A unit whose scan fails is counted and named,
// never dropped: a table over some of the units is a table of another tree.
//
// A build tree for the first source is any configured one of this checkout -- the same tree
// `npm run build` configures, or a scratch one outside it:
//
//   cmake -S <tree> -B <scratch> -G "Ninja Multi-Config" -DCMAKE_CXX_COMPILER=clang++ \
//         -DCMAKE_C_COMPILER=clang -DCMAKE_PREFIX_PATH=<the directory holding the dependency
//         configs, as the machine's own build sets it>
//
// Configuration runs the compiler checks; it compiles nothing, and nothing is installed.
//
// Two facts that decide how the reading is taken:
//
//   * `ninja -t deps` with no target prints nothing at all (ninja 1.12.1) -- not a warning, not an
//     empty table, just no output, which reads like a tree with no dependencies. It prints per
//     target, so a dump of a whole tree is one `-t deps <object>` per built output, and the object
//     names come from the build graph (`-t targets all`).
//   * `-M` stops after the preprocessor. A configured build tree is therefore enough and nothing has
//     to be compiled first: the flags come from the build's own database, but no object, no
//     generated code and no link is produced. That is what turns this reading from a full build into
//     less than a minute.
//
// Where the reading is recorded: `docs/design/architecture/header-coupling.txt`, beside the
// section of the architecture that cites it -- the file is this command's output unedited, so a
// later reading is `diff`ed against it.
//
// Output is the shape `scripts/code-size.mjs` prints (so both read alike, and a recorded baseline is
// a file to `diff` against):
//
//    359 TUs   12.4k bytes   1830 lines  src/kernel/graph/graph.h
//
// with a closing line naming what was read, and --json for the same rows as data. Two runs over one
// tree print the same bytes: rows are sorted by the count and then the path, paths are relative to
// the tree, and nothing in the table depends on time, ordering of the walk, or the machine.
//
//   --config <name>  which configuration to scan (default Release; a multi-config build's database
//                    holds every configuration once)
//   --top <n>        rows to print (default 20; 0 prints every header some unit reads)
//   --jobs <n>       scans in flight (default: the cores, capped at 16)
//   --quiet          the table only, without the closing line
//
// Exit status: 0 when every unit was scanned, 1 when one could not be, 2 when the input is wrong.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFile } from 'node:child_process'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const HEADER_EXT = /\.(?:h|hpp|hh|hxx|inl|inc|ipp|def|cuh)$/

function usage(message) {
    if (message) process.stderr.write(`header-coupling: ${message}\n`)
    process.stderr.write(
        'usage: node scripts/header-coupling.mjs --build-dir <dir> [--config Release] [--top 20] [--jobs N] [--json] [--quiet]\n' +
            '       node scripts/header-coupling.mjs --from-ninja-deps <file> [--top 20] [--json]\n',
    )
    process.exit(2)
}

function parseArgs(argv) {
    const flags = { config: 'Release', top: 20, jobs: Math.min(os.cpus().length, 16), json: false, quiet: false }
    for (let i = 0; i < argv.length; i++) {
        const one = argv[i]
        const value = () => {
            const next = argv[++i]
            if (next === undefined) usage(`${one} needs a value`)
            return next
        }
        if (one === '--build-dir') flags.buildDir = value()
        else if (one === '--from-ninja-deps') flags.ninjaDeps = value()
        else if (one === '--config') flags.config = value()
        else if (one === '--top') flags.top = Number(value())
        else if (one === '--jobs') flags.jobs = Math.max(1, Number(value()))
        else if (one === '--json') flags.json = true
        else if (one === '--quiet') flags.quiet = true
        else if (one === '--help' || one === '-h') usage()
        else usage(`unknown argument ${one}`)
    }
    if (!flags.buildDir && !flags.ninjaDeps) usage('one of --build-dir or --from-ninja-deps is needed')
    if (flags.buildDir && flags.ninjaDeps) usage('--build-dir and --from-ninja-deps are alternatives')
    if (!Number.isFinite(flags.top) || flags.top < 0) usage('--top takes a number of rows')
    return flags
}

// A path as the table spells it: relative to the tree, forward slashes. A file on another drive or
// under a `..` stays absolute or dotted -- it is a dependency of the build, not of this checkout --
// and the caller keeps it out of the table.
function relative(file) {
    return path.relative(ROOT, path.resolve(file)).split(path.sep).join('/')
}

function isInside(file) {
    const rel = relative(file)
    return !path.isAbsolute(rel) && !rel.startsWith('../')
}

// The configuration an entry belongs to: a multi-config build writes `-DCMAKE_INTDIR="Release"`, and
// the database may keep the quotes escaped.
function configurationOf(command) {
    const match = /-DCMAKE_INTDIR=\\?"([A-Za-z]+)\\?"/.exec(command)
    return match ? match[1] : 'single'
}

// One entry per source file: the database holds every configuration of a multi-config build, and a
// unit compiled three times is still one unit to rebuild.
function unitsFromCompileDatabase(buildDir, config) {
    const file = path.join(buildDir, 'compile_commands.json')
    if (!fs.existsSync(file)) usage(`no compile_commands.json under ${buildDir}: configure the build tree first`)
    const entries = JSON.parse(fs.readFileSync(file, 'utf8'))
    const chosen = new Map()
    for (const entry of entries) {
        const name = configurationOf(entry.command)
        if (name !== config && name !== 'single') continue
        if (!chosen.has(entry.file)) chosen.set(entry.file, { file: entry.file, directory: entry.directory, command: entry.command })
    }
    return [...chosen.values()]
}

// `-M` writes the dependency list and nothing else: the target, a colon, then the inputs, with a
// backslash at the end of every line but the last and a backslash before a space or a `#` inside a
// name, the make spelling a dependency file uses (`C:/Program\ Files\ (x86)/...`).
function dependencyList(text) {
    const joined = text.replace(/\\\r?\n/g, ' ')
    const colon = joined.search(/:(?=\s)/)
    if (colon === -1) return []
    const names = []
    let current = ''
    for (let i = colon + 1; i < joined.length; ) {
        const c = joined[i]
        if (c === '\\' && i + 1 < joined.length && /[ #\\]/.test(joined[i + 1])) {
            current += joined[i + 1]
            i += 2
            continue
        }
        if (c === ' ' || c === '\t' || c === '\r' || c === '\n') {
            if (current) {
                names.push(current)
                current = ''
            }
            i++
            continue
        }
        current += c
        i++
    }
    if (current) names.push(current)
    return names
}

// The command line as the build would hand it to the compiler, split into arguments: quotes group,
// `\"` inside a quoted run is a literal quote, and a run of backslashes before a quote halves. Doing
// this here instead of leaving it to a shell is what keeps a path with a space in it (`CUDA Dev`) one
// argument.
function splitCommand(line) {
    const argv = []
    let current = ''
    let quoted = false
    let started = false
    for (let i = 0; i < line.length; ) {
        const c = line[i]
        if (c === '\\') {
            let count = 0
            while (line[i] === '\\') {
                count++
                i++
            }
            if (line[i] === '"') {
                current += '\\'.repeat(Math.floor(count / 2))
                if (count % 2 === 1) {
                    current += '"'
                    i++
                }
            } else current += '\\'.repeat(count)
            started = true
            continue
        }
        if (c === '"') {
            if (quoted && line[i + 1] === '"') {
                current += '"'
                i += 2
                continue
            }
            quoted = !quoted
            started = true
            i++
            continue
        }
        if (!quoted && (c === ' ' || c === '\t')) {
            if (started) {
                argv.push(current)
                current = ''
                started = false
            }
            i++
            continue
        }
        current += c
        started = true
        i++
    }
    if (started) argv.push(current)
    return argv
}

function scanUnit(unit) {
    return new Promise((resolve) => {
        // The flags are the build's. What is dropped is what makes it a compile -- the output file
        // and `-c`; what is added is the dependency question.
        const command = `${unit.command.replace(/\s-o\s+(?:"[^"]*"|\S+)/g, ' ').replace(/\s-c(\s|$)/, ' ').trim()} -M -MF -`
        const argv = splitCommand(command)
        execFile(argv[0], argv.slice(1), { cwd: unit.directory, encoding: 'utf8', maxBuffer: 1 << 28 }, (error, stdout, stderr) => {
            if (error) resolve({ unit, deps: null, error: (stderr || error.message || '').trim().split('\n')[0] })
            else resolve({ unit, deps: dependencyList(stdout), error: null })
        })
    })
}

// `ninja -t deps` prints one block per built output, the inputs indented under it:
//
//   out/build/Release/CMakeFiles/camel_core.dir/src/kernel/graph/graph.cpp.o: #deps 214, deps 12, restat 0, gen 0
//       D:/Projects/Camel/src/kernel/graph/graph.h
function unitsFromNinjaDeps(file) {
    if (!fs.existsSync(file)) usage(`no such file: ${file}`)
    const units = []
    let current = null
    for (const line of fs.readFileSync(file, 'utf8').split(/\r?\n/)) {
        if (!line.trim()) continue
        const head = /^(.*?): #deps \d+/.exec(line)
        if (head) {
            current = { unit: { file: head[1] }, deps: [], error: null }
            units.push(current)
        } else if (current && /^\s+\S/.test(line)) {
            current.deps.push(line.trim())
        }
    }
    return units
}

async function scanAll(units, jobs) {
    const results = new Array(units.length)
    let next = 0
    const workers = Array.from({ length: Math.min(jobs, units.length) }, async () => {
        for (;;) {
            const index = next++
            if (index >= units.length) return
            results[index] = await scanUnit(units[index])
        }
    })
    await Promise.all(workers)
    return results
}

function table(results) {
    const readers = new Map()
    const failed = []
    const outside = new Set()
    for (const result of results) {
        if (result.error) {
            failed.push({ unit: relative(result.unit.file), error: result.error })
            continue
        }
        const unitName = relative(result.unit.file)
        for (const dep of result.deps) {
            if (!HEADER_EXT.test(dep)) continue
            if (!isInside(dep)) {
                outside.add(relative(dep))
                continue
            }
            const name = relative(dep)
            if (!readers.has(name)) readers.set(name, new Set())
            readers.get(name).add(unitName)
        }
    }
    const rows = [...readers.entries()].map(([file, unitSet]) => {
        let bytes = null
        let lines = null
        try {
            const text = fs.readFileSync(path.resolve(ROOT, file))
            bytes = text.length
            lines = 0
            for (const byte of text) if (byte === 10) lines += 1
            if (bytes > 0 && text[bytes - 1] !== 10) lines += 1
        } catch {
            bytes = null
            lines = null
        }
        return { path: file, tus: unitSet.size, bytes, lines }
    })
    rows.sort((a, b) => b.tus - a.tus || (a.path < b.path ? -1 : a.path > b.path ? 1 : 0))
    return { rows, failed, outside }
}

function size(n) {
    if (n === null) return '-'
    if (n < 1000) return `${n}`
    if (n < 10000) return `${(n / 1000).toFixed(1)}k`
    return `${(n / 1000).toFixed(1)}k`
}

async function main() {
    const flags = parseArgs(process.argv.slice(2))
    const results = flags.ninjaDeps
        ? unitsFromNinjaDeps(flags.ninjaDeps)
        : await scanAll(unitsFromCompileDatabase(flags.buildDir, flags.config), Math.max(1, flags.jobs))
    const { rows, failed, outside } = table(results)
    const shown = flags.top === 0 ? rows : rows.slice(0, flags.top)
    if (flags.json) {
        process.stdout.write(`${JSON.stringify({ units: results.length, headers: rows, failed, top: shown }, null, 2)}\n`)
    } else {
        for (const row of shown) {
            process.stdout.write(
                `${String(row.tus).padStart(6)} TUs  ${size(row.bytes).padStart(8)} bytes  ${size(row.lines).padStart(7)} lines  ${row.path}\n`,
            )
        }
        if (!flags.quiet) {
            process.stdout.write(`${results.length} translation units, ${rows.length} headers in the tree read by at least one, ${outside.size} headers outside the tree\n`)
        }
    }
    if (failed.length > 0) {
        process.stderr.write(`header-coupling: ${failed.length} unit(s) could not be scanned; the table is of the rest\n`)
        for (const one of failed.slice(0, 10)) process.stderr.write(`  ${one.unit}: ${one.error}\n`)
        process.exit(1)
    }
}

main()