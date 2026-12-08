// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` must not let a per-case times table into the tree it pushes.
 *
 * The times are a reading, not a record: a promotion commits them above its record branch, and the
 * merge that lands a promotion's records on `integration` carries the record and the red list only.
 * A record branch handed to the merge seat and merged as a lane would put the table in the tree
 * anyway -- so the merge step takes any `-durations.tsv` the merge ADDS out of the merged tree, by
 * the file's shape and not by the branch's name, and says how many and which.
 *
 * Fixture: one bare remote, a maker and a seat. The lane adds a record, a red list and a table; the
 * batch merges it, and the table is gone from the seat's tree while the record and the red list are
 * there and the branch still answers `git show`. A second batch with a lane that adds a record only
 * prints no trimming line at all -- the rule is the file, and a merge that carries no table is left
 * alone.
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
    git(dir, ['config', 'user.name', 'merge-batch durations test']);
    git(dir, ['config', 'user.email', 'merge-batch-durations@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-durations-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` + `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` + `process.exit(0);\n`,
);

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'internal/work/page.md', 'the integration tip\n');
const root0 = commit(maker, 'the integration tip the lanes branched from');
git(maker, ['push', '--quiet', 'origin', 'integration']);

const times = 'case\tms\nalpha\t7\n';
const timesFile = 'internal/reports/2026-12-09-promotion-9-durations.tsv';
const recordFile = 'internal/reports/2026-12-09-promotion-9.record.json';
const redsFile = 'internal/reports/2026-12-09-promotion-9-reds.tsv';

// The lane that is a record branch: a record, a red list and a per-case times table.
git(maker, ['checkout', '--quiet', '-b', 'lane/with-times', root0]);
write(maker, recordFile, '{}\n');
write(maker, redsFile, 'case\tstatus\n');
write(maker, timesFile, times);
commit(maker, 'promotion 9: the record, the red list and the per-case times');
git(maker, ['push', '--quiet', 'origin', 'lane/with-times']);

// A lane that adds a record and nothing else: the second batch must not print a trimming line.
git(maker, ['checkout', '--quiet', '-b', 'lane/plain', root0]);
write(maker, 'internal/reports/2026-12-10-promotion-10.record.json', '{}\n');
commit(maker, 'promotion 10: the record');
git(maker, ['push', '--quiet', 'origin', 'lane/plain']);

// A lane whose only addition is the table: the merge is still made and lands nothing in the tree.
git(maker, ['checkout', '--quiet', '-b', 'lane/times-only', root0]);
write(maker, 'internal/reports/2026-12-11-promotion-11-durations.tsv', 'case\tms\nbeta\t9\n');
commit(maker, 'promotion 11: the per-case times only');
git(maker, ['push', '--quiet', 'origin', 'lane/times-only']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/with-times', 'lane/plain', 'lane/times-only']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);

function run(branches) {
    fs.rmSync(buildLog, { force: true });
    const lanesFile = path.join(root, `lanes-${branches.join('-').replace(/\//g, '_')}.json`);
    fs.writeFileSync(lanesFile, JSON.stringify(branches.map((branch) => ({ branch }))));
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`], {
        encoding: 'utf8',
    });
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return {
        status: result.status ?? -1,
        out,
        result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null,
    };
}

const trimmed = run(['lane/with-times']);
const trimLine = trimmed.out
    .split('\n')
    .find((one) => one.startsWith('merge-batch: 1 per-case-times file(s) taken out of the merge of lane/with-times'));
check('the batch finishes without error (exit 0)', trimmed.status === 0, trimmed.out.slice(0, 4000));
check('the lane is merged', trimmed.result?.merged?.some((one) => one.branch === 'lane/with-times'), JSON.stringify(trimmed.result?.merged ?? null));
check('the run names how many tables it took out and which', Boolean(trimLine) && trimLine.includes(timesFile), trimLine ?? trimmed.out.slice(0, 4000));

const seatTree = git(seat, ['ls-tree', '-r', '--name-only', 'HEAD']).split('\n').filter(Boolean);
check('the merged tree carries no per-case times', !seatTree.some((file) => /-durations\.tsv$/.test(file)), seatTree.join(', '));
check('the record and the red list did land', seatTree.includes(recordFile) && seatTree.includes(redsFile), seatTree.join(', '));
check('the table is still on the lane it came from', showed(seat, ['show', `lane/with-times:${timesFile}`]).out.includes('alpha\t7'));
check('the checkout the batch left is clean', git(seat, ['status', '--porcelain']) === '');
const parents = git(seat, ['rev-list', '--parents', '-n', '1', 'HEAD']).split(' ').filter(Boolean);
check('the landing is a merge commit with two parents', parents.length === 3, `fields ${parents.length}`);

const plain = run(['lane/plain']);
const plainTrim = plain.out.split('\n').find((one) => one.includes('per-case-times file(s) taken out'));
check('a lane that adds no table is merged', plain.status === 0 && plain.result?.merged?.some((one) => one.branch === 'lane/plain'), plain.out.slice(0, 2000));
check('and the run prints no trimming line at all', plainTrim === undefined, plainTrim ?? 'no line');
check('the second merge also carries no per-case times', !git(seat, ['ls-tree', '-r', '--name-only', 'HEAD']).split('\n').some((file) => /-durations\.tsv$/.test(file)));

// A lane whose only addition is a table: trimmed, the merge lands nothing in the tree, and the
// merge commit is still made -- a later merge of that lane must not find the table waiting.
const onlyTimes = run(['lane/times-only']);
check('a lane that adds only a table still lands (exit 0)', onlyTimes.status === 0 && onlyTimes.result?.merged?.some((one) => one.branch === 'lane/times-only'), onlyTimes.out.slice(0, 2000));
check('and the tree it lands is unchanged by it', !git(seat, ['ls-tree', '-r', '--name-only', 'HEAD']).split('\n').some((file) => /-durations\.tsv$/.test(file)));
check('the landing is a merge commit with two parents', git(seat, ['rev-list', '--parents', '-n', '1', 'HEAD']).split(' ').filter(Boolean).length === 3);

const failed = checks.filter((one) => !one.holds);
for (const one of checks) console.log(`${one.holds ? 'ok  ' : 'FAIL'} ${one.name}${one.holds ? '' : `  [${one.detail}]`}`);
console.log(`\nmerge-batch durations: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);