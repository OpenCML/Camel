// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs`'s build decision, over a throwaway remote: a batch is built when a file
 * it changes is one a build could see, and not otherwise. A build sees the paths its stamp hashes
 * (`BUILD_INFO_ROOTS` and `BUILD_INFO_ROOT_FILES` in `scripts/common.js`) and it runs the entry
 * points under `scripts/` with whatever those load; a batch that touches neither would be compiled
 * into the tree it already had, so the compile is skipped and the decision is printed with the file
 * that sent a batch to a build and the set it was found in.
 *
 * Three lanes, one batch each:
 *
 *   the tools lane   `test/tools/*.mjs` + `internal/tools/*.ps1` -> no compile: nothing a build
 *                                                                reads or runs;
 *   the script lane  `scripts/common.js`, which `scripts/build.js` loads -> compile, and the line
 *                                                                names it as a build-script;
 *   the source lane  `src/*.cpp`                                  -> compile, named as a build-input.
 *
 * The script lane is the one that says the reading is a closure and not a list: `common.js` is not a
 * root the stamp hashes, it is a file `build.js` imports, and it must still send the batch to a
 * build.
 *
 * The build is a stub: it appends a line to a log. The seat's selector is a stub too
 * (`scripts/test.js`), answering one plan for `--list` and "no limit" for `--list-backends`.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')

delete process.env.CAMEL_TEST_BASE

const checks = []
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
}

function write(dir, rel, text) {
    const full = path.join(dir, rel)
    fs.mkdirSync(path.dirname(full), { recursive: true })
    fs.writeFileSync(full, text, 'utf8')
}

function commit(dir, note) {
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '-m', note])
    return git(dir, ['rev-parse', 'HEAD'])
}

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch build-touch test'])
    git(dir, ['config', 'user.email', 'merge-batch-build@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-build-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const buildLog = path.join(root, 'builds.log')

fs.writeFileSync(buildStub, `import fs from 'node:fs';\nfs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n`)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

// The seat's selector and its generated-file list: the fixture's own. The two scripts below are what
// the build runs -- `build.js` imports `common.js`, so a change to `common.js` is a change to a script
// a build runs even though no root the stamp hashes names it.
write(
    maker,
    'scripts/test.js',
    `const argv = process.argv.slice(2);\n` +
        `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
        `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
        `process.exit(0);\n`,
)
write(maker, 'scripts/build.js', "import { stamp } from './common.js'\nprocess.stdout.write(`${stamp}\\n`)\n")
write(maker, 'scripts/common.js', "export const stamp = 'a build'\n")
write(maker, 'scripts/collect-out.js', 'export const collected = 1\n')
write(maker, 'scripts/diagnostics-catalog.mjs', 'export const catalog = 1\n')
write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [] }, null, 4) + '\n')
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'internal/reports/2026-12-01-promotion-1.record.json', JSON.stringify({ pushed_develop_sha: '0000000000000000000000000000000000000001' }) + '\n')
write(maker, 'internal/reports/2026-12-01-promotion-1-reds.tsv', '# plan\ttest\n')
write(maker, 'docs/.gitkeep', '')
write(maker, 'internal/collab/README.md', 'the lanes\n')
write(maker, 'test/tools/placeholder.mjs', 'export const placeholder = 1\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}

lane('lane/tools', { 'test/tools/thing.mjs': 'export const thing = 1\n', 'internal/tools/other.ps1': '# a tool\n' }, 'a test tool and a host tool')
lane('lane/script', { 'scripts/common.js': "export const stamp = 'a build, rebranded'\n" }, 'the build script the entry point loads')
lane('lane/source', { 'src/thing.cpp': 'int thing() { return 1; }\n' }, 'a source file')
lane('lane/pass-test', { 'test/passes/test/facts_compare.cpp': 'int factsCompare() { return 1; }\n' }, 'a pass test compiled into the build')

git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['lane/tools', 'lane/script', 'lane/source', 'lane/pass-test']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])

function run(laneName, extra = []) {
    fs.rmSync(buildLog, { force: true })
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lane', laneName, '--build', `node "${buildStub}"`, ...extra], { encoding: 'utf8' })
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    const log = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8').split('\n').filter(Boolean).length : 0)
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null, builds: log(buildLog) }
}

// --- test tools and a host tool: nothing a build sees, so no compile ---------------------------
const tools = run('lane/tools', ['--push'])
check('a batch of test and host tools finishes with exit 0 and pushes', tools.status === 0 && tools.result?.pushed === true, tools.out)
check('it builds nothing', tools.builds === 0 && tools.result?.builds === 0, `${tools.builds} build(s): ${tools.out}`)
check(
    'it says no file it changes is one the build reads or runs',
    /no compile: none of the batch's 2 file\(s\) is a path the build reads or a script the build runs/.test(tools.out),
    tools.out,
)
check('it does not claim the documentation path', !/landing it as a documentation merge/.test(tools.out), tools.out)
const toolsNoCompile = tools.out.split('\n').find((one) => one.startsWith('merge-batch: no compile:')) || '(no no-compile line)'
console.log(`tools batch: build stub invocations ${tools.builds}; the tool's own counter ${tools.result?.builds}; ${toolsNoCompile}`)
const toolsTip = tools.result?.tip ? git(seat, ['rev-parse', tools.result.tip]) : ''
check('the remote integration moved to it', toolsTip !== '' && git(remote, ['rev-parse', 'integration']) === toolsTip, git(remote, ['rev-parse', 'integration']))

// --- a script the build runs: compiled, and named as a build script ---------------------------
const script = run('lane/script', [])
check('a batch that changes a script the build runs is compiled', script.status === 0 && script.builds > 0 && (script.result?.builds ?? 0) > 0, `${script.builds} build(s): ${script.out}`)
check(
    'it names the file and the set it was found in',
    /compile: 1 of the batch's 1 file\(s\) reach the build: scripts\/common\.js \(build-script\)/.test(script.out),
    script.out,
)

// --- a source file: compiled, and named as a build input --------------------------------------
const source = run('lane/source', [])
check('a batch that changes a src/ file is compiled', source.status === 0 && source.builds > 0, `${source.builds} build(s): ${source.out}`)
check('it names the source as a build input', /src\/thing\.cpp \(build-input\)/.test(source.out), source.out)

// --- a pass test under test/passes/: compiled into the build, so the batch is compiled -----------
const passTest = run('lane/pass-test', [])
check('a batch that changes only a test/passes/ C++ file is compiled', passTest.status === 0 && passTest.builds > 0 && (passTest.result?.builds ?? 0) > 0, `${passTest.builds} build(s): ${passTest.out}`)
check('it names the pass test as a build input', /test\/passes\/test\/facts_compare\.cpp \(build-input\)/.test(passTest.out), passTest.out)
check('it does not skip the compile', !/no compile:/.test(passTest.out), passTest.out)

fs.rmSync(root, { recursive: true, force: true })

const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`)
}
console.log(`merge-batch-build-touch: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)