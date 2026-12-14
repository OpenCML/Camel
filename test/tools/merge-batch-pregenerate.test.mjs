// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote, for a lane that changes the input of a generated
 * file the build itself checks (a file under a build root, made by a command that needs no built
 * compiler) and does not carry the regenerated file. The build stub fails when that file disagrees
 * with its input, as the real build's `--check` does, and never regenerates. The tool must make the
 * file current before the build, so the build is green and the lane merges, in one commit that is a
 * merge; the step after the build then finds the file current and adds nothing.
 *
 * The fixture's generated file is `table.txt`, a listing of the fixture's `data` directory.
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
    git(dir, ['config', 'user.name', 'merge-batch pregenerate test'])
    git(dir, ['config', 'user.email', 'merge-batch-pregenerate@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-pregen-'))
const remote = path.join(root, 'remote.git')
const maker = path.join(root, 'maker')
const seat = path.join(root, 'seat')
const buildStub = path.join(root, 'stub-build.mjs')
const buildLog = path.join(root, 'builds.log')
const generatorLog = path.join(root, 'generator.log')
// The stub is the build's freshness check: red (exit 1) when the listing disagrees with data/.
fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `const seat = process.argv[2];\n` +
        `const names = fs.readdirSync(seat + '/data').sort().join('\\n') + '\\n';\n` +
        `const have = fs.readFileSync(seat + '/src/gen/table.txt', 'utf8');\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, have === names ? 'build current\\n' : 'build stale\\n');\n` +
        `process.exit(have === names ? 0 : 1);\n`,
)

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
identity(maker)
git(maker, ['remote', 'add', 'origin', remote])

write(maker, 'scripts/test.js', `const a = process.argv.slice(2);\nif (a.includes('--list-backends')) process.stdout.write('(the selection file sets no limit)\\n');\nelse if (a.includes('--list')) process.stdout.write('test/plans/feat/x.plan.toml\\n');\nprocess.exit(0);\n`)
write(
    maker,
    'scripts/list-dir.mjs',
    `import fs from 'node:fs';\nimport path from 'node:path';\n` +
        `const [dir, out, flag] = process.argv.slice(2);\n` +
        `const want = fs.existsSync(dir) ? fs.readdirSync(dir).sort().join('\\n') + '\\n' : '\\n';\n` +
        `fs.appendFileSync(${JSON.stringify(generatorLog)}, (flag ?? 'write') + ' ' + out + '\\n');\n` +
        `if (flag === '--check') process.exit(fs.existsSync(out) && fs.readFileSync(out, 'utf8') === want ? 0 : 1);\n` +
        `fs.mkdirSync(path.dirname(out), { recursive: true });\nfs.writeFileSync(out, want);\n`,
)
write(
    maker,
    'scripts/generated-files.json',
    JSON.stringify(
        {
            generated: [
                { file: 'src/gen/table.txt', regenerate: 'node scripts/list-dir.mjs data src/gen/table.txt', check: 'node scripts/list-dir.mjs data src/gen/table.txt --check', inputs: ['data/**'] },
            ],
        },
        null,
        4,
    ) + '\n',
)
write(maker, '.gitignore', 'test/results/\n')
write(maker, 'data/a.txt', 'a\n')
write(maker, 'src/gen/table.txt', 'a.txt\n')
const root0 = commit(maker, 'the integration tip the lane branched from')

git(maker, ['checkout', '--quiet', '-b', 'lane/registry', root0])
write(maker, 'data/b.txt', 'b\n')
commit(maker, 'add an input and leave the generated table alone')
git(maker, ['push', '--quiet', 'origin', 'lane/registry'])
git(maker, ['checkout', '--quiet', 'integration'])
git(maker, ['push', '--quiet', 'origin', 'integration'])
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
identity(seat)
git(seat, ['fetch', '--quiet', 'origin', 'lane/registry:lane/registry'])

const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lane', 'lane/registry', '--build', `node "${buildStub}" "{seat}"`, '--push'], { encoding: 'utf8' })
const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '))
const parsed = line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null
git(seat, ['fetch', '--quiet', 'origin', 'integration'])
const after = git(remote, ['rev-parse', 'integration'])
const builds = fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean) : []
const generator = fs.existsSync(generatorLog) ? fs.readFileSync(generatorLog, 'utf8').split('\n').filter(Boolean) : []

check('the batch finishes with exit 0 and pushes', result.status === 0 && parsed?.pushed === true, out)
check('the build ran once and saw the table current', builds.length === 1 && builds[0] === 'build current', `${builds.join(' | ')}\n${out}`)
check('the lane merged and was not dropped', !/dropping lane\/registry/.test(out) && git(seat, ['branch', '-r', '--contains', 'lane/registry']).includes('origin/integration'), out)
check('the pushed table lists the lane input', git(seat, ['show', `${after}:src/gen/table.txt`]) === 'a.txt\nb.txt', out)
const commits = git(seat, ['log', '--merges', '--format=%s', `${root0}..${after}`]).split('\n')
check('exactly one commit regenerates build inputs, and it is a merge', commits.filter((one) => /generated build inputs checked and regenerated/.test(one)).length === 1, commits.join(' | '))
check('the table was regenerated once, before the build, and not again after it', generator.filter((one) => one === 'write src/gen/table.txt').length === 1, generator.join(' | '))

fs.rmSync(root, { recursive: true, force: true })
const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 12).join('\n      ')}`)
}
console.log(`merge-batch-pregenerate: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length === 0 ? 0 : 1)
