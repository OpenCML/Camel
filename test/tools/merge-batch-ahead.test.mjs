// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` must not call a lane a revert when it holds every line the tip added and
 * rewrites a line of its own: the merge keeps the lane's version whole, and that is the lane being
 * ahead, not the lane undoing the tip.
 *
 * The fixture: a base page; the tip changes its first and last lines; one lane, branched from the
 * base, carries those same two lines and rewrites a middle line. A merge keeps the lane's version
 * whole. The lane is merged without `--allow-revert`, and no `would revert:` line is printed.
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

// The scratch repositories are the whole world of this file: a base in the caller's environment would
// make `--changed` answer about a tree they never had.
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function showed(dir, args) {
    const run = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' });
    return { ok: run.status === 0, out: run.stdout ?? '', err: run.stderr ?? '' };
}

function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
}

function commit(dir, note) {
    git(dir, ['add', '-A']);
    git(dir, ['commit', '--quiet', '-m', note]);
    return git(dir, ['rev-parse', 'HEAD']);
}

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch revert test']);
    git(dir, ['config', 'user.email', 'merge-batch-revert@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}


const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-ahead-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
fs.writeFileSync(buildStub, `process.exit(0);\n`);

const page = (head, middle, foot) => `${head}\nalpha\nbeta\n${middle}\ngamma\ndelta\n${foot}\n`;

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'internal/work/page.md', page('old', 'middle', 'footer'));
const root0 = commit(maker, 'the base');
git(maker, ['push', '--quiet', 'origin', 'integration']);

git(maker, ['checkout', '--quiet', '-b', 'lane/ahead', root0]);
write(maker, 'internal/work/page.md', page('new head', 'a rewritten line', 'new footer'));
const aheadSha = commit(maker, 'records: the tip lines and a rewritten line');
git(maker, ['push', '--quiet', 'origin', 'lane/ahead']);

git(maker, ['checkout', '--quiet', 'integration']);
write(maker, 'internal/work/page.md', page('new head', 'middle', 'new footer'));
commit(maker, 'records: a new head and footer');
git(maker, ['push', '--quiet', 'origin', 'integration']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
git(seat, ['fetch', '--quiet', 'origin', 'lane/ahead:lane/ahead']);

const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/ahead' }]));

const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`], { encoding: 'utf8' });
const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const parsed = line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null;

check('the run finishes (exit 0)', result.status === 0, out.slice(0, 4000));
check('no would-revert line is printed', !out.split('\n').some((one) => one.startsWith('merge-batch: would revert:')), out.slice(0, 4000));
check('the lane is merged without --allow-revert', parsed?.merged?.some((one) => one.branch === 'lane/ahead'), JSON.stringify(parsed));
const merges = git(seat, ['rev-list', '--merges', 'HEAD']).split('\n').filter(Boolean);
check('a merge commit has the lane as its second parent', merges.some((sha) => git(seat, ['rev-parse', `${sha}^2`]) === aheadSha), merges.join(' '));
check('the page is the lane version', fs.readFileSync(path.join(seat, 'internal/work/page.md'), 'utf8') === page('new head', 'a rewritten line', 'new footer'), fs.readFileSync(path.join(seat, 'internal/work/page.md'), 'utf8'));

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch ahead: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
