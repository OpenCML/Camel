#!/usr/bin/env node
/**
 * A `.cmo` that exports the generic `camel_module_create` loads, and one that exports neither entry
 * is still refused.
 *
 * A module built into this tree exports `camel_module_create_<name>`, so the loader asks for the
 * symbol the module it was asked for provides. A module built outside the tree exports the generic
 * `camel_module_create`, the name a module carries wherever it is built. Both files here are built
 * from source in the case and differ in one thing only -- which entry they export -- so the two
 * answers are a reading of the loader's lookup rather than of two files:
 *
 *   * the file with the generic entry is loaded far enough to be called: the report is the one a
 *     null return produces, which is only written after the entry was found and invoked;
 *   * the file with neither entry is refused with the report that names the missing entry.
 *
 * The module returned by the generic entry is null, on purpose: the report that a `.cmo` does not
 * create a module is what says the entry was reached, and it needs nothing of the module's own
 * type -- so the source is three lines and links against no header of this tree.
 *
 * Usage: node plain_entry_loads.mjs <camel-installcheck> (the plan passes ${camel}; the tool sits
 * beside it).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'


function usage(message) {
    process.stderr.write(`plain_entry_loads.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const installcheck = path.join(path.dirname(camel), process.platform === 'win32' ? 'camel-installcheck.exe' : 'camel-installcheck')
if (!fs.existsSync(installcheck)) {
    console.log(`FAIL no camel-installcheck beside ${camel}: looked for ${installcheck}`)
    process.exit(1)
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-plain-entry-'))

// A Windows DLL exports only what it marks, and the loader finds the entries by exported name.
const EXPORT = `#ifdef _WIN32
#define CAMEL_TEST_EXPORT __declspec(dllexport)
#else
#define CAMEL_TEST_EXPORT
#endif
`
const GENERIC_ENTRY = `// A .cmo built outside this tree: the generic entry, and nothing of the tree's own headers.
${EXPORT}extern "C" CAMEL_TEST_EXPORT int camel_module_abi_version(void) { return 5; }
extern "C" CAMEL_TEST_EXPORT void *camel_module_create(void *) { return nullptr; }
`
const NO_ENTRY = `${EXPORT}extern "C" CAMEL_TEST_EXPORT int camel_module_abi_version(void) { return 5; }
`

const candidates =
    process.platform === 'win32'
        ? ['g++', 'clang++', 'cl', 'clang-cl']
        : ['c++', 'g++', 'clang++', 'cc']
const compiler = candidates.find((one) => {
    const probe = spawnSync(one, ['--version'], { encoding: 'utf8', windowsHide: true })
    if (probe.status === 0) return true
    // cl does not answer --version; its presence on PATH is the question.
    return (
        process.platform === 'win32' &&
        spawnSync('where', [one], { encoding: 'utf8', windowsHide: true }).status === 0
    )
})
if (!compiler) {
    console.log('FAIL no C++ compiler on this host, so the two .cmo files cannot be built')
    process.exit(1)
}
const compilerName = path.basename(compiler).toLowerCase()
const msvc = ['cl', 'cl.exe', 'clang-cl', 'clang-cl.exe'].includes(compilerName)

const build = (name, source) => {
    const file = path.join(tmp, `${name}.cpp`)
    const out = path.join(tmp, `${name}${process.platform === 'win32' ? '.dll' : '.so'}`)
    fs.writeFileSync(file, source)
    // `-fPIC` is a POSIX option: a link on Windows makes the module position independent
    // without it, and clang++ targeting x86_64-pc-windows-msvc refuses the option outright.
    const pic = process.platform === 'win32' ? [] : ['-fPIC']
    const args = msvc
        ? ['/nologo', '/LD', `/Fe:${out}`, file]
        : ['-shared', ...pic, '-o', out, file]
    const run = spawnSync(compiler, args, { encoding: 'utf8', cwd: tmp, windowsHide: true })
    if (run.status !== 0 || !fs.existsSync(out)) {
        console.log(`FAIL ${compiler} could not build ${name}: exit ${run.status}\n      ${JSON.stringify(`${run.stdout}${run.stderr}`.trim())}`)
        process.exit(1)
    }
    return out
}

const load = (file) => {
    const run = spawnSync(installcheck, ['--load-module', file], { encoding: 'utf8' })
    return { status: run.status, output: `${run.stdout}${run.stderr}`.trim() }
}

const generic = load(build('plainentry', GENERIC_ENTRY))
if (generic.status !== 0) {
    console.log(`FAIL the .cmo with the generic entry was refused: exit ${generic.status}\n      ${JSON.stringify(generic.output)}`)
    process.exit(1)
}
if (!/load: camel_module_create returned null/.test(generic.output)) {
    console.log(`FAIL the report does not say the generic entry was called: ${JSON.stringify(generic.output)}`)
    process.exit(1)
}

const neither = load(build('noentry', NO_ENTRY))
if (neither.status === 0) {
    console.log(`FAIL a .cmo with neither entry was accepted: ${JSON.stringify(neither.output)}`)
    process.exit(1)
}
if (!/has no entry camel_module_create_plainentry/.test(neither.output)) {
    console.log(`FAIL the refusal does not name the entry the module was asked for: ${JSON.stringify(neither.output)}`)
    process.exit(1)
}

console.log(`PASS the generic 'camel_module_create' was reached and called, and a .cmo with neither entry is still refused by name`)