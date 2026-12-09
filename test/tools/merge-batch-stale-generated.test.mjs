// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for a batch that changes the input of a generated
 * file and does not regenerate it: the table is made current by the tool, in the one generated-file
 * commit the batch carries, and the tree that is pushed passes the file's own check.
 *
 * The fixture's generated file is a listing of `data/` (the entry's `inputs` is `data/**`), made by a
 * script under `scripts/`; the second entry lists `docs/` the same way, so a batch of pages only is
 * covered too.
 *
 *   the data lane  adds a file under data/ and leaves the listing alone   -> the push tree's check
 *                                                                           passes, one extra commit;
 *   the docs lane  adds a page under docs/ (a documentation merge)         -> the same, with no build;
 *   the clean lane adds a page under notes/, which no entry reads          -> no generated commit.
 *
 *   a stale tip    integration itself carries a stale listing (a push that
 *                  did not go through the tool); a batch no entry reads lands on it
 *                  and leaves the pushed tree current, in one generated-file commit.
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
const check = (name, holds, detail) => checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })
const git = (dir, args) => execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '')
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
    git(dir, ['config', 'user.name', 'merge-batch stale-generated test'])
    git(dir, ['config', 'user.email', 'merge-batch-stale@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-stale-'))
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

write(maker, 'scripts/test.js', `const a = process.argv.slice(2);\nif (a.includes('--list-backends')) process.stdout.write('(the selection file sets no limit)\\n');\nelse if (a.includes('--list')) process.stdout.write('test/plans/feat/x.plan.toml\\n');\nprocess.exit(0);\n`)
// One script lists a directory into a file (`--check` compares, otherwise it writes).
write(
    maker,
    'scripts/list-dir.mjs',
    `import fs from 'node:fs';\nimport path from 'node:path';\n` +
        `const [dir, out, flag] = process.argv.slice(2);\n` +
        `const want = fs.existsSync(dir) ? fs.readdirSync(dir).sort().join('\\n') + '\\n' : '\\n';\n` +
        `if (flag === '--check') process.exit(fs.existsSync(out) && fs.readFileSync(out, 'utf8') === want ? 0 : 1);\n` +
        `fs.mkdirSync(path.dirname(out), { recursive: true });\nfs.writeFileSync(out, want);\n`,
)
write(
    maker,
    'scripts/generated-files.json',
    JSON.stringify(
        {
            generated: [
                { file: 'gen/data-table.txt', regenerate: 'node scripts/list-dir.mjs data gen/data-table.txt', check: 'node scripts/list-dir.mjs data gen/data-table.txt --check', inputs: ['data/**'] },
                { file: 'gen/docs-table.txt', regenerate: 'node scripts/list-dir.mjs docs gen/docs-table.txt', check: 'node scripts/list-dir.mjs docs gen/docs-table.txt --check', inputs: ['docs/**'] },
            ],
        },
        null,
        4,
    ) + '\n',
)
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'data/a.txt', 'a\n')
write(maker, 'docs/a.md', 'a\n')
write(maker, 'gen/data-table.txt', 'a.txt\n')
write(maker, 'gen/docs-table.txt', 'a.md\n')
const root0 = commit(maker, 'the integration tip the lanes branched from')

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0])
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text)
    commit(maker, note)
    git(maker, ['push', '--quiet', 'origin', name])
}
lane('lane/data', { 'data/b.txt': 'b\n' }, 'add a data file and leave the listing alone')
lane('lane/docs', { 'docs/b.md': 'b\n' }, 'add a page and leave the listing alone')
lane('lane/clean', { 'notes/n.md': 'n\n' }, 'add a note nothing lists')
lane('lane/clean2', { 'notes/m.md': 'm\n' }, 'add another note nothing lists')
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
for (const name of ['lane/data', 'lane/docs', 'lane/clean', 'lane/clean2']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`])

function run(laneName) {
    fs.rmSync(buildLog, { force: true })
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lane', laneName, '--build', `node "${buildStub}"`, '--push'], { encoding: 'utf8' })
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null }
}
const pushedTree = () => git(remote, ['rev-parse', 'integration'])
const listingHolds = (sha, file, dir) => {
    const names = git(seat, ['ls-tree', '--name-only', sha, `${dir}/`]).split('\n').map((one) => path.basename(one)).sort().join('\n')
    return git(seat, ['show', `${sha}:${file}`]).trim() === names
}
const generatedCommits = (from, to) => git(seat, ['log', '--merges', '--format=%s', `${from}..${to}`]).split('\n').filter((one) => /generated files checked and regenerated|tree the batch pushes is checked/.test(one))

for (const [name, dir, file] of [['lane/data', 'data', 'gen/data-table.txt'], ['lane/docs', 'docs', 'gen/docs-table.txt']]) {
    const before = pushedTree()
    const done = run(name)
    git(seat, ['fetch', '--quiet', 'origin', 'integration'])
    const after = pushedTree()
    check(`${name}: the batch finishes with exit 0 and pushes`, done.status === 0 && done.result?.pushed === true, done.out)
    check(`${name}: the pushed tree's own check for ${file} passes`, after !== before && listingHolds(after, file, dir), done.out)
    const extra = generatedCommits(before, after)
    check(`${name}: exactly one generated-file commit comes with it`, extra.length === 1, extra.join(' | ') || done.out)
}

const before = pushedTree()
const clean = run('lane/clean')
const after = pushedTree()
check('lane/clean: a batch no entry reads lands with no generated-file commit', clean.status === 0 && clean.result?.pushed === true && generatedCommits(before, after).length === 0, clean.out)

// A tip that is already stale: the next batch is not stopped by it, and leaves a current tree.
git(maker, ['fetch', '--quiet', 'origin', 'integration'])
git(maker, ['checkout', '--quiet', '--detach', 'origin/integration'])
write(maker, 'data/z.txt', 'z\n')
commit(maker, 'a push that did not regenerate the listing')
git(maker, ['push', '--quiet', 'origin', 'HEAD:refs/heads/integration'])
git(seat, ['fetch', '--quiet', 'origin', 'integration'])
const staleBefore = pushedTree()
const onStale = run('lane/clean2')
const staleAfter = pushedTree()
check('a stale tip does not stop the next batch', onStale.status === 0 && onStale.result?.pushed === true, onStale.out)
check('the tree it pushes has the listing current, in one generated-file commit', listingHolds(staleAfter, 'gen/data-table.txt', 'data') && generatedCommits(staleBefore, staleAfter).length === 1, onStale.out)

fs.rmSync(root, { recursive: true, force: true })
const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 12).join('\n      ')}`)
}
console.log(`merge-batch-stale-generated: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
