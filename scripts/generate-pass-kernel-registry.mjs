// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The pass kernels one loader registers, collected from the sources that write them.
//
// A pass's C++ side used to be one namespace-scope `const PassKernel` object, whose constructor
// registered the kernel while the library loaded. What a library contributes then depended on the
// linker: a static library takes only the object files something references, so a pass nobody calls
// by name contributed nothing, and nothing said so.
//
// The registration is now a macro (`CAMEL_PASS_KERNEL`, camel/execute/pass/registration.h) that
// defines one function per kernel and nothing at load time. This script turns the macros under a
// root into that root's table: it reads every `CAMEL_PASS_KERNEL(name, ...)` and writes
// `pass_kernels.<id>.generated.h` (one declaration per kernel, and `installAll()`) and
// `pass_kernels.<id>.generated.cpp` (the definition of `installAll()`).
//
// **One table per loader.** A table is compiled into whatever the kernels' sources are compiled
// into, and its `installAll()` is called by that loader: `camel::runtime::install()` walks the
// table of the library's own sources, and a module's table is walked by the module's own load
// entry (`load()` for a built-in module, `camel_module_create` for a `.cmo`). The two cannot be one
// table: a table naming kernels from another library does not link, and a module's kernels are not
// the library's to register.
//
// There is no hand-written list to keep in step: the input is the macros themselves. `--check`
// writes nothing and compares what it would write with what is in the tree, so a source that gains
// a kernel without regenerating its table is reported instead of silently contributing nothing.
//
//   node scripts/generate-pass-kernel-registry.mjs [--check]

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const MACRO = /^[ \t]*CAMEL_PASS_KERNEL\(\s*([A-Za-z_]\w*)\s*,/gm

/**
 * The loaders, one table each.
 *
 * `id` names the table (and the namespace the generated code uses under `camel::pass_kernels`);
 * `root` is the sources' root, so the table holds exactly the kernels compiled into that unit;
 * `called` says, in the generated files, what walks the table -- the fact worth writing down, since
 * the point of the change is that the caller decides what a library contributes.
 */
const TABLES = [
    {
        id: 'kernel',
        root: 'src/kernel',
        header: 'src/kernel/include/camel/execute/pass_kernels.kernel.generated.h',
        source: 'src/kernel/execute/pass_kernels.kernel.generated.cpp',
        called: 'camel::runtime::install()',
    },
    {
        id: 'std_module',
        root: 'src/stdlib/std',
        // Beside the load entry that calls it (`builtin/modules/globals.cpp`): the table is the
        // module's, and both files are compiled into the module's block by the glob over
        // `src/stdlib/std/builtin`.
        header: 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h',
        source: 'src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp',
        called: "the std module's load entry (GlobalsBuiltinModule::load)",
    },
]

const argv = process.argv.slice(2)
let check = false
for (const a of argv) {
    if (a === '--check') check = true
    else {
        console.error(`[pass-kernels] unknown argument '${a}'`)
        process.exit(2)
    }
}

function sources(dir, out) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name)
        if (entry.isDirectory()) sources(full, out)
        else if (/\.(cpp|h)$/.test(entry.name)) out.push(full)
    }
    return out
}

/** The kernels one table carries, in name order: the tree's own order stays out of the file. */
function collect(table) {
    const kernels = []
    for (const file of sources(path.join(ROOT, table.root), [])) {
        const rel = path.relative(ROOT, file).split(path.sep).join('/')
        if (rel.includes('pass_kernels.')) continue
        const text = fs.readFileSync(file, 'utf8')
        MACRO.lastIndex = 0
        let match
        while ((match = MACRO.exec(text)) !== null) kernels.push({ name: match[1], file: rel })
    }
    return kernels.sort((a, b) => (a.name < b.name ? -1 : a.name > b.name ? 1 : 0))
}

// `// clang-format off` is the line the diagnostic tables carry for the same reason: the note below
// it is wider than the column the tree is formatted at, and a formatter that rewrapped it would make
// every generated table differ from what this script emits -- `--check` would then fail on a tree
// nobody edited. It sits above the note and not below it because a formatter leaves alone only what
// follows the marker: written after the note, the note itself was reflowed at commit time.
function banner(table) {
    return `// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// clang-format off

// GENERATED by scripts/generate-pass-kernel-registry.mjs from the CAMEL_PASS_KERNEL macros under
// ${table.root}. Do not edit: change the macro and run the script. Called from ${table.called}:
// the kernels register nothing while the library loads.
// \`node scripts/generate-pass-kernel-registry.mjs --check\` re-runs the collection and fails when
// any table in the tree is not what the sources say.
`
}

function files(table, kernels) {
    const include = path
        .relative(path.dirname(table.source), table.header)
        .split(path.sep)
        .join('/')

    const header = `${banner(table)}
#pragma once

#include <cstddef>

namespace camel::pass_kernels {

// The registration function each macro of this table defines.
${kernels.map((k) => `void camelRegisterPass_${k.name}(); // ${k.file}`).join('\n')}

namespace ${table.id} {

/// The number of kernels this table carries.
constexpr std::size_t kernelCount() { return ${kernels.length}; }

/// Registers, in one call, every pass kernel this table carries, and returns how many that was.
/// Called from ${table.called}; the kernels register nothing while the library loads.
std::size_t installAll();

} // namespace ${table.id}

} // namespace camel::pass_kernels
`

    const source = `${banner(table)}
#include "${include}"

namespace camel::pass_kernels::${table.id} {

std::size_t installAll() {
${kernels.map((k) => `    camelRegisterPass_${k.name}();`).join('\n')}
    return kernelCount();
}

} // namespace camel::pass_kernels::${table.id}
`

    return { header, source }
}

const tables = TABLES.map((table) => {
    const kernels = collect(table)
    console.log(`[pass-kernels] ${kernels.length} kernel(s) from ${table.root} (table '${table.id}')`)
    return { table, kernels, ...files(table, kernels) }
})

// One kernel is one registration: the macro defines exactly one function per name, so a name in two
// tables would be two definitions of one registration function.
const owner = new Map()
for (const { table, kernels } of tables) {
    for (const k of kernels) {
        if (owner.has(k.name)) {
            console.error(
                `[pass-kernels] '${k.name}' is a kernel of two tables ('${owner.get(k.name)}' and ` +
                    `'${table.id}'); one kernel is one registration`
            )
            process.exit(2)
        }
        owner.set(k.name, table.id)
    }
}
const total = tables.reduce((n, t) => n + t.kernels.length, 0)
console.log(`[pass-kernels] ${total} kernel(s) in ${tables.length} table(s)`)

if (check) {
    let ok = true
    for (const { table, header, source } of tables) {
        for (const [rel, want] of [
            [table.header, header],
            [table.source, source],
        ]) {
            const file = path.join(ROOT, rel)
            const have = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null
            if (have !== want) {
                console.error(`[pass-kernels] ${rel} is not what the sources say`)
                ok = false
            }
        }
    }
    if (!ok) process.exit(1)
    console.log('[pass-kernels] every table in the tree matches the sources')
} else {
    for (const { table, header, source } of tables) {
        for (const [rel, text] of [
            [table.header, header],
            [table.source, source],
        ]) {
            const file = path.join(ROOT, rel)
            fs.mkdirSync(path.dirname(file), { recursive: true })
            fs.writeFileSync(file, text)
            console.log(`[pass-kernels] wrote ${rel}`)
        }
    }
}