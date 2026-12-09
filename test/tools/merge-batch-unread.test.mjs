// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` says what it could not read instead of reading it as "nothing found".
 *
 * Two lanes branch from the integration tip: one adds a record, the other is an orphan branch with no
 * common ancestor with the tip, so `git merge-base` gives nothing. The orphan lane's revert risk is
 * unknown, so it is skipped with the reason and git's words printed, and the lane that could be read
 * still lands. The seat tree has no `scripts/format.js`, and the run prints a line saying so.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs');
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}
function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}
function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
}
function commit(dir, note) {
    git(dir, ['add', '-A']);
    git(dir, ['commit', '--quiet', '-m', note]);
}
function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch unread test']);
    git(dir, ['config', 'user.email', 'merge-batch-unread@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-unread-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
fs.writeFileSync(buildStub, 'process.exit(0);\n');

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'internal/work/page.md', 'page\n');
commit(maker, 'the integration tip');
git(maker, ['push', '--quiet', 'origin', 'integration']);

git(maker, ['checkout', '--quiet', '-b', 'lane/ok', 'integration']);
write(maker, 'internal/work/ok.md', 'ok\n');
write(maker, 'src/ok.cpp', 'int ok;\n');
commit(maker, 'records: add ok');
git(maker, ['push', '--quiet', 'origin', 'lane/ok']);

git(maker, ['checkout', '--quiet', '--orphan', 'lane/orphan']);
git(maker, ['rm', '-rf', '--quiet', '.']);
write(maker, 'internal/work/orphan.md', 'orphan\n');
commit(maker, 'records: an unrelated history');
git(maker, ['push', '--quiet', 'origin', 'lane/orphan']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/ok', 'lane/orphan']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);

const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/orphan' }, { branch: 'lane/ok' }]));

const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`], { encoding: 'utf8' });
const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const parsed = line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null;

const skip = parsed?.skipped?.find((one) => one.branch === 'lane/orphan');
check('the lane with no common ancestor is skipped, not merged', skip && !(parsed.merged ?? []).some((one) => one.branch === 'lane/orphan'), out.slice(0, 3000));
check('its reason says the revert risk could not be read', skip && skip.reason.includes('revert risk') && skip.reason.includes('could not be read'), JSON.stringify(skip ?? null));
check('the printed line names both references', out.split('\n').some((one) => one.startsWith('merge-batch: revert risk not read for lane/orphan: git merge-base HEAD ')), out.slice(0, 3000));
check('the lane that could be read still lands', (parsed?.merged ?? []).some((one) => one.branch === 'lane/ok'), JSON.stringify(parsed?.merged ?? null));
check('the missing formatter is said', out.includes('merge-batch: the seat tree has no scripts/format.js, so this batch is not formatted'), out.slice(0, 3000));

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });
const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch unread: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
