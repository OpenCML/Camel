#!/usr/bin/env node
/**
 * A `.cmo` is loaded through the entry named after the module it is, not through a name every module
 * carries. Two runs, because either half alone is satisfied by a loader that does too little or too
 * much:
 *
 *   * a module of the installation still loads and runs (the entry name the loader asks for is the
 *     one the modules of this build export), and
 *   * a `.cmo` that carries another module's entry is refused by the name it lacks: the reason names
 *     `camel_module_create_<module>`, the module and the path. A loader that falls back to a
 *     same-named routine, or reports a null factory, fails here.
 *
 * The second run needs a loadable library whose entry is missing, so it copies one of the
 * installation's own `.cmo` files under the name of a module that does not exist. Nothing is
 * committed as a fixture: the copy lives in a temporary directory and the program is written beside
 * it, so the lookup resolves the module to that copy.
 *
 * Usage: node named_entry_is_required.mjs (`--camel`, which the plan passes).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`named_entry_is_required.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const home = process.env.CAMEL_HOME
if (!home) {
    console.log('FAIL the runner did not name an installation')
    process.exit(1)
}

const run = (program) =>
    spawnSync(camel, ['--diag-format', 'short', program], {
        encoding: 'utf8',
        env: { ...process.env },
    })

const loads = path.join(HERE, 'named_entry', 'loads.cml')
const loaded = run(loads)
if (loaded.status !== 0 || loaded.stdout.trim() !== '3') {
    console.log(
        `FAIL a module of the installation did not load through its entry: exit ${loaded.status}\n` +
            `      output: ${JSON.stringify(`${loaded.stdout}${loaded.stderr}`.trim())}`
    )
    process.exit(1)
}
console.log(`PASS a module of the installation loads through its own entry and prints ${loaded.stdout.trim()}`)

// The .cmo to copy: any module file of the installation, found under CAMEL_HOME.
const findCmo = (dir, depth) => {
    if (depth > 3) return null
    let entries
    try {
        entries = fs.readdirSync(dir, { withFileTypes: true })
    } catch {
        return null
    }
    for (const entry of entries) {
        const full = path.join(dir, entry.name)
        if (entry.isFile() && entry.name.endsWith('.cmo')) return full
    }
    for (const entry of entries) {
        if (!entry.isDirectory()) continue
        const found = findCmo(path.join(dir, entry.name), depth + 1)
        if (found) return found
    }
    return null
}
const source = findCmo(home, 0)
if (!source) {
    console.log(`FAIL no .cmo file under the installation ${home}`)
    process.exit(1)
}

const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-entry-'))
const borrowed = path.join(tmp, 'borrowed.cmo')
fs.copyFileSync(source, borrowed)
const program = path.join(tmp, 'main.cml')
fs.writeFileSync(program, 'import borrowed\n\nfunc main() sync {\n    println(1)\n}\n')

const refused = run(program)
const said = `${refused.stdout}${refused.stderr}`.trim()
if (refused.status !== 1) {
    console.log(
        `FAIL a .cmo with another module's entry was not refused: exit ${refused.status}\n` +
            `      output: ${JSON.stringify(said)}`
    )
    process.exit(1)
}
for (const wanted of ['camel_module_create_borrowed', 'borrowed.cmo']) {
    if (!said.includes(wanted)) {
        console.log(`FAIL the refusal does not name ${wanted}: ${JSON.stringify(said)}`)
        process.exit(1)
    }
}
if (refused.stdout.includes('1')) {
    console.log('FAIL the program ran although its module was not the module the name asked for')
    process.exit(1)
}
console.log(`PASS a .cmo with another module's entry is refused by name: ${said.split('\n')[0]}`)