#!/usr/bin/env node
/**
 * The test-channel modules of `test/passes/impl_body` and `test/passes/impl_body_ok` are built where a
 * test imports them from and nowhere an install looks, and a run that is not given that root cannot
 * import them.
 *
 * The three parts are the readings of the channel itself:
 *
 *   1. the modules are built: `build/test-modules/impl_body.cmo` and
 *      `build/test-modules/impl_body_ok.cmo`, each with its declaration module beside it (a `.cmo` with
 *      no `.cml` beside it is a module that compiles and then answers no name);
 *   2. it is not on the release surface: the `.cmo` manifest this configure wrote
 *      (`build/camel-module-outputs-*.txt`) does not name it, and the installation the run measures
 *      (`CAMEL_HOME/stdlib`) does not hold it either. The manifest is read with a positive control --
 *      it must name a module of the library (`tensor.cmo`) and carry the module set's order of
 *      magnitude -- because "no line names `impl_body`" is also what an empty file says;
 *   3. the modules are loaded from that one root: the control program runs when the root the runner
 *      injects is there (`forward=1.0`, `jvp y=4.0 dy=4.0`) and is refused by name when it is not,
 *      and the beyond-declaration program is refused by the judgement through that root while the
 *      same program without the root never reaches it (`Module 'impl_body' not found`). The second
 *      half of each pair also checks that it removed something: a value it could not change is a
 *      control that says nothing.
 *
 * Each run is given a cache directory of its own (a fresh temporary directory, removed when the
 * script ends), so the records a run writes stay out of the tree the test-side modules are built
 * in and out of the reading of the next run of this test: every run here starts cold.
 *
 * Red direction: a module that is installed, or one whose `.cmo` is written without the `.cml` beside
 * it, or a run that finds it through the standard library's own roots rather than the test path, each
 * fails one of the checks above with the reading that says which.
 *
 * Usage: node test_module_not_installed.mjs <camel> (`--camel`, which the plan passes).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'


function usage(message) {
    process.stderr.write(`test_module_not_installed.mjs: ${message}\n`)
    process.exit(2)
}
const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the plan did not pass the camel executable')
    process.exit(1)
}

const TEST_MODULES = path.join(REPO_ROOT, 'build', 'test-modules')
const PROGRAM = path.join(REPO_ROOT, 'test', 'cases', 'modules', 'autodiff', 'impl_body_within_declaration.cml')

// 1. The modules are built, and each declaration module is beside its `.cmo`: the loader reads a
// module's declarations from that file, so a `.cmo` alone is a module a program cannot import.
for (const name of ['impl_body.cmo', 'impl_body.cml', 'impl_body_ok.cmo', 'impl_body_ok.cml']) {
    const file = path.join(TEST_MODULES, name)
    if (!fs.existsSync(file)) {
        console.log(`FAIL ${name} is not in ${TEST_MODULES}: the test channel wrote no module there`)
        process.exit(1)
    }
}
console.log(
    `PASS the test-side modules are built as pairs: ${path.join(TEST_MODULES, 'impl_body.cmo')} and ${path.join(TEST_MODULES, 'impl_body_ok.cmo')}, each with its .cml`
)

// 2. The release surface. The manifest is the one list an install copies from, so a module it does
// not name is not installed; the installation is read as well, because it may hold a `.cmo` an
// earlier manifest put there.
const buildDir = path.join(REPO_ROOT, 'build')
if (!fs.existsSync(buildDir)) {
    console.log(`FAIL there is no build directory at ${buildDir}: the manifest cannot be read, and an unread manifest is not a clean one`)
    process.exit(1)
}
const manifests = fs.readdirSync(buildDir).filter((name) => /^camel-module-outputs-.*\.txt$/.test(name))
if (manifests.length === 0) {
    console.log(`FAIL there is no .cmo manifest in ${buildDir}: the release surface cannot be read, and an unread manifest is not a clean one`)
    process.exit(1)
}
// Every manifest the build wrote, one per configuration: a module that is off the release surface is
// off it in each of them.
let manifestLines = 0
for (const name of manifests) {
    const manifest = fs
        .readFileSync(path.join(buildDir, name), 'utf8')
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter(Boolean)
    // The positive control: the file names the library's modules, so it is the list and not an empty read.
    if (manifest.length < 30) {
        console.log(`FAIL ${name} names ${manifest.length} module(s): too few to be the module set`)
        process.exit(1)
    }
    if (!manifest.some((line) => /(^|[\\/])tensor\.cmo$/.test(line))) {
        console.log(`FAIL ${name} does not name tensor.cmo, so it is not the module set it is read as`)
        process.exit(1)
    }
    const named = manifest.filter((line) => /(^|[\\/])impl_body(_ok)?\.cmo$/.test(line))
    if (named.length !== 0) {
        console.log(`FAIL ${name} names a test-side module: ${named.join(', ')}`)
        process.exit(1)
    }
    manifestLines += manifest.length
}
const home = process.env.CAMEL_HOME
if (!home) {
    console.log('FAIL the runner did not name an installation to read the installed modules from')
    process.exit(1)
}
const installedStdlib = path.join(home, 'stdlib')
if (!fs.existsSync(installedStdlib)) {
    console.log(`FAIL ${installedStdlib} does not exist: an installation without a stdlib is not the tree the run measures`)
    process.exit(1)
}
const installed = fs.readdirSync(installedStdlib).filter((name) => /^impl_body(_ok)?\.cmo$/.test(name))
if (installed.length !== 0) {
    console.log(`FAIL the installation holds a test-side module: ${installed.map((name) => path.join(installedStdlib, name)).join(', ')}`)
    process.exit(1)
}
console.log(
    `PASS the test-side modules are on no install: ${manifestLines} module line(s) in ${manifests.length} manifest(s), none of them impl_body, and none in ${installedStdlib}`
)

// 3. The modules are loaded from the one root the runner injects. Run as inherited first, then with
// that root taken out of `CAMEL_PACKAGES`: one variable, so what changes is the root and not the run.
const BEYOND = path.join(REPO_ROOT, 'test', 'cases', 'modules', 'autodiff', 'impl_body_beyond_declaration.cml')
const JUDGEMENT = 'not within what that operator declares'
// Each run gets a cache directory of its own, removed when this script ends: a run that compiled a
// test-side module writes its record there, not beside the module in the shared build tree, and
// the next run of the pair starts cold as well.
const cacheDirs = []
process.on('exit', () => {
    for (const dir of cacheDirs) {
        fs.rmSync(dir, { recursive: true, force: true })
    }
})
const run = (program, env) => {
    const cacheDir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-impl-body-module-'))
    cacheDirs.push(cacheDir)
    return spawnSync(camel, ['--cache-dir', cacheDir, '--diag-format', 'short', program], {
        encoding: 'utf8',
        env
    })
}
const ran = run(PROGRAM, { ...process.env })
const ranText = `${ran.stdout}${ran.stderr}`.trim()
if (ran.status !== 0 || !ran.stdout.includes('forward=1.0') || !ran.stdout.includes('jvp y=4.0 dy=4.0')) {
    console.log(
        `FAIL the program did not run through the injected module root: exit ${ran.status}\n` +
            `      output: ${JSON.stringify(ranText)}`
    )
    process.exit(1)
}
console.log('PASS the injected module root is what the program imports: forward=1.0 jvp y=4.0 dy=4.0')

// The refusal the first plan entry reads, through the same root: it is the judgement and not something
// else that ended that run.
const judged = run(BEYOND, { ...process.env })
const judgedText = `${judged.stdout}${judged.stderr}`.trim()
if (judged.status !== 1 || !judgedText.includes(JUDGEMENT)) {
    console.log(
        `FAIL the beyond-declaration program is not refused by the judgement through the injected root: exit ${judged.status}\n` +
            `      output: ${JSON.stringify(judgedText)}`
    )
    process.exit(1)
}
console.log(`PASS through the injected root the body is judged: ${judgedText.split(/\r?\n/)[0]}`)

const packages = process.env.CAMEL_PACKAGES || ''
const roots = packages.split(path.delimiter).filter(Boolean)
const kept = roots.filter((root) => path.resolve(root) !== path.resolve(TEST_MODULES))
if (kept.length === roots.length) {
    console.log(
        `FAIL CAMEL_PACKAGES does not name ${TEST_MODULES}, so removing it proves nothing: ${JSON.stringify(roots)}`
    )
    process.exit(1)
}
const without = run(PROGRAM, { ...process.env, CAMEL_PACKAGES: kept.join(path.delimiter) })
const withoutText = `${without.stdout}${without.stderr}`.trim()
if (without.status === 0 || !withoutText.includes('impl_body')) {
    console.log(
        `FAIL the program ran, or failed without naming the module, with the test root taken out: exit ${without.status}\n` +
            `      output: ${JSON.stringify(withoutText)}`
    )
    process.exit(1)
}
console.log(
    `PASS without the test module root the import is refused: ${withoutText.split(/\r?\n/)[0]}`
)

// The same pair for the judgement: with the root gone the beyond-declaration program does not reach it
// at all, so the three entries above are red for a run without this root as well -- it is the test
// module that is missing, not the judgement that stopped firing.
const judgedWithout = run(BEYOND, { ...process.env, CAMEL_PACKAGES: kept.join(path.delimiter) })
const judgedWithoutText = `${judgedWithout.stdout}${judgedWithout.stderr}`.trim()
if (
    judgedWithout.status === 0 ||
    judgedWithoutText.includes(JUDGEMENT) ||
    !judgedWithoutText.includes("Module 'impl_body' not found")
) {
    console.log(
        `FAIL the beyond-declaration program failed for another reason, or still reached the judgement, without the test root: exit ${judgedWithout.status}\n` +
            `      output: ${JSON.stringify(judgedWithoutText)}`
    )
    process.exit(1)
}
console.log(
    `PASS without the test module root the import is missing before any judgement: ${judgedWithoutText.split(/\r?\n/)[0]}`
)