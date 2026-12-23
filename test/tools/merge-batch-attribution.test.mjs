// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` names the lane that turns a failing check red, over a throwaway remote.
 *
 *   a generated entry   four lanes merge cleanly; the third brings a file that makes the entry's check
 *                       fail, and its regenerate does not repair it. The run stops with exit 2, nothing
 *                       is pushed, and the output and the result line name that lane and its commit.
 *   a stale entry       a lane that only makes the entry stale is not blamed: the regenerate repairs it,
 *                       and the batch is pushed with no attribution.
 *   a red arrival       the cheap check fails on what arrived on integration while the batch built, with
 *                       no lane involved: the result says the arrival is to blame and names no lane.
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
const repo = path.resolve(here, '..', '..')
const tool = process.env.MERGE_BATCH_TOOL ? path.resolve(process.env.MERGE_BATCH_TOOL) : path.join(repo, 'scripts', 'merge-batch.mjs')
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
    git(dir, ['config', 'user.name', 'merge-batch attribution test'])
    git(dir, ['config', 'user.email', 'merge-batch-attribution@example.invalid'])
    git(dir, ['config', 'core.autocrlf', 'false'])
    git(dir, ['config', 'commit.gpgsign', 'false'])
}

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-attribution-'))
const RECORD = 'gen/record.txt'

/** lanes: [{ name, file, text }]; arrivalFile: a file another lane pushes to integration while the batch builds. */
function scenario(tag, lanes, { arrivalFile = '' } = {}) {
    const root = path.join(top, tag)
    const remote = path.join(root, 'remote.git')
    const maker = path.join(root, 'maker')
    const seat = path.join(root, 'seat')
    const buildStub = path.join(root, 'stub-build.mjs')
    fs.mkdirSync(root, { recursive: true })
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote])
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker])
    identity(maker)
    git(maker, ['remote', 'add', 'origin', remote])
    write(
        maker,
        'scripts/test.js',
        `const argv = process.argv.slice(2);\n` +
            `if (argv.includes('--list-backends')) { process.stdout.write('(the selection file sets no limit)\\n'); process.exit(0); }\n` +
            `if (argv.includes('--list')) { process.stdout.write('test/plans/feat/x.plan.toml\\n'); process.exit(0); }\n` +
            `process.exit(0);\n`,
    )
    // The record is made from the fixture's `in.txt`; `bad.txt` makes the check fail whatever the record holds.
    write(
        maker,
        'gen.mjs',
        `import fs from 'node:fs';\nconst want = 'from ' + fs.readFileSync('src/in.txt', 'utf8');\n` +
            `if (process.argv[2] === 'write') { fs.writeFileSync(${JSON.stringify(RECORD)}, want); process.exit(0); }\n` +
            `process.exit(!fs.existsSync('src/bad.txt') && fs.readFileSync(${JSON.stringify(RECORD)}, 'utf8') === want ? 0 : 1);\n`,
    )
    write(maker, 'scripts/generated-files.json', JSON.stringify({ generated: [{ file: RECORD, regenerate: 'node gen.mjs write', check: 'node gen.mjs check' }] }) + '\n')
    write(maker, 'scripts/check-doc-links.mjs', `import fs from 'node:fs';\nprocess.exit(fs.existsSync('docs/arrival-bad.md') || fs.existsSync('src/link-bad.txt') ? 1 : 0);\n`)
    write(maker, 'src/in.txt', '1\n')
    write(maker, RECORD, 'from 1\n')
    write(maker, 'docs/.gitkeep', '')
    const root0 = commit(maker, 'the integration tip the lanes branched from')
    const shas = {}
    for (const lane of lanes) {
        git(maker, ['checkout', '--quiet', '-b', lane.name, root0])
        write(maker, lane.file, lane.text)
        shas[lane.name] = commit(maker, `lane ${lane.name}`)
        git(maker, ['push', '--quiet', 'origin', lane.name])
    }
    git(maker, ['checkout', '--quiet', 'integration'])
    git(maker, ['push', '--quiet', 'origin', 'integration'])
    fs.writeFileSync(
        buildStub,
        `import fs from 'node:fs';import { execFileSync } from 'node:child_process';\n` +
            `fs.writeFileSync(${JSON.stringify(path.join(root, 'built'))}, '1');\n` +
            `const flag = ${JSON.stringify(path.join(root, 'arrived'))};\nif (${JSON.stringify(arrivalFile)} && !fs.existsSync(flag)) {\n  fs.writeFileSync(flag, '1');\n` +
            `  const g = (a) => execFileSync('git', ['-C', ${JSON.stringify(maker)}, ...a]);\n` +
            `  fs.writeFileSync(${JSON.stringify(path.join(maker, arrivalFile || 'none'))}, 'x\\n');\n` +
            `  g(['add', '-A']); g(['commit', '--quiet', '-m', 'another lane adds a page']); g(['push', '--quiet', 'origin', 'integration']);\n}\n`,
    )
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat])
    identity(seat)
    for (const lane of lanes) git(seat, ['fetch', '--quiet', 'origin', `${lane.name}:${lane.name}`])
    const laneArgs = lanes.flatMap((lane) => ['--lane', lane.name])
    const result = spawnSync(process.execPath, [tool, '--seat', seat, ...laneArgs, '--push', '--build', `node "${buildStub}"`], { encoding: 'utf8' })
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`
    const line = out.split('\n').filter((one) => one.startsWith('MERGE_BATCH_RESULT ')).pop()
    const parsed = line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null
    return { status: result.status ?? -1, out, remote, shas, parsed, integration: git(remote, ['rev-parse', 'integration']), root0, built: fs.existsSync(path.join(root, 'built')) }
}

const four = [
    { name: 'lane/a', file: 'src/a.txt', text: 'a\n' },
    { name: 'lane/b', file: 'docs/b.md', text: 'b\n' },
    { name: 'lane/c', file: 'src/bad.txt', text: 'bad\n' },
    { name: 'lane/d', file: 'src/d.txt', text: 'd\n' },
]
const red = scenario('red', four)
check('a generated entry that stays red: the run stops and nothing is pushed', red.status === 2 && red.integration === red.root0, `${red.status}\n${red.out}`)
check('the result line names the check, the lane and its commit', red.parsed?.attribution?.firstFailingLane === 'lane/c' && red.parsed.attribution.sha === red.shas['lane/c'] && /gen\.mjs check/.test(red.parsed.attribution.check ?? ''), JSON.stringify(red.parsed?.attribution))
check('the output says it too', red.out.includes('first failing lane: lane/c'), red.out)
check('the result line says nothing was pushed', red.parsed?.pushed === false, JSON.stringify(red.parsed))

const stale = scenario('stale', [
    { name: 'lane/a', file: 'src/in.txt', text: '2\n' },
    { name: 'lane/b', file: 'docs/b.md', text: 'b\n' },
])
check('a lane that only makes the entry stale is not blamed', stale.status === 0 && !stale.out.includes('first failing lane') && (stale.parsed?.attribution ?? null) === null, `${stale.status}\n${stale.out}`)

const arrival = scenario('arrival', [{ name: 'lane/a', file: 'src/in.txt', text: '2\n' }], { arrivalFile: 'docs/arrival-bad.md' })
check('a red arrival: nothing is pushed over it', arrival.status !== 0 && arrival.integration !== arrival.root0 && !(arrival.parsed?.pushed ?? false), arrival.out)
check('the arrival is blamed and no lane is named', arrival.parsed?.attribution && arrival.parsed.attribution.firstFailingLane === null && /the arrival itself/.test(arrival.parsed.attribution.note), JSON.stringify(arrival.parsed?.attribution) + '\n' + arrival.out)

const link = scenario('link', [{ name: 'lane/b', file: 'src/link-bad.txt', text: 'b\n' }])
check('a merged tree with a broken doc link: refused before the build, nothing pushed', link.status === 2 && !link.built && link.integration === link.root0 && /doc-links check fails on the merged tree, before the build/.test(link.out), `built ${link.built}\n${link.out}`)
check('a clean batch does build', stale.built, stale.out)

fs.rmSync(top, { recursive: true, force: true })
const failed = checks.filter((one) => !one.holds)
for (const one of failed) {
    console.log(`FAIL  ${one.name}`)
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 14).join('\n      ')}`)
}
console.log(`merge-batch-attribution: ${checks.length} checks, ${failed.length} failed`)
process.exit(failed.length ? 1 : 0)
