// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A host that takes the connection and never answers does not hold `scripts/merge-batch.mjs`: the batch
 * is on integration by the time the host's mirror is moved, so the run says it could not move the mirror,
 * prints its result line and ends with the exit code of its own (8).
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

const git = (dir, args) => execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).trim();
const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-mirror-'));
const [remote, maker, seat] = ['remote.git', 'maker', 'seat'].map((name) => path.join(root, name));
const record = (name) => {
    fs.mkdirSync(path.join(maker, 'internal', 'work'), { recursive: true });
    fs.writeFileSync(path.join(maker, 'internal', 'work', name), `${name}\n`);
    git(maker, ['add', '-A']);
    git(maker, ['commit', '--quiet', '-m', `records: add ${name}`]);
};
const identity = (dir) => {
    git(dir, ['config', 'user.name', 'merge-batch mirror test']);
    git(dir, ['config', 'user.email', 'merge-batch-mirror@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
};

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
record('base.md');
git(maker, ['push', '--quiet', 'origin', 'integration']);
git(maker, ['checkout', '--quiet', '-b', 'lane/one']);
record('one.md');
git(maker, ['push', '--quiet', 'origin', 'lane/one']);
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);

// The host: a program that is started for every connection and says nothing.
const silent = path.join(root, 'silent.mjs');
fs.writeFileSync(silent, 'setTimeout(() => {}, 60000)\n');
const slashes = (file) => file.replace(/\\/g, '/');
const startedAt = Date.now();
const run = spawnSync(process.execPath, [tool, '--seat', seat, '--lane', 'lane/one', '--no-build', '--push'], {
    encoding: 'utf8',
    timeout: 50000,
    env: {
        ...process.env,
        CAMEL_STAGING_REMOTE: 'silent-host:/staging.git',
        CAMEL_STAGING_STEP_MS: '1500',
        GIT_SSH_COMMAND: `"${slashes(process.execPath)}" "${slashes(silent)}"`,
    },
});
const seconds = (Date.now() - startedAt) / 1000;
const out = `${run.stdout ?? ''}${run.stderr ?? ''}`;
const checks = [
    ['the batch is on integration', spawnSync('git', ['-C', remote, 'show', 'integration:internal/work/one.md'], { encoding: 'utf8' }).stdout === 'one.md\n'],
    ['the run says the host gave no answer', out.includes('no answer in 1.5 s')],
    ['the result line is printed', out.includes('MERGE_BATCH_RESULT')],
    ['the exit code is the mirror\'s own', run.status === 8],
    ['the run ends by itself, long before the host would', seconds < 40],
];
try {
    fs.rmSync(root, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
} catch {
    // A connection program that is still ending holds its directory; the system's temp cleaning takes it.
}
const failed = checks.filter(([, holds]) => !holds);
for (const [name] of failed) console.log(`FAIL  ${name}`);
if (failed.length > 0) console.log(`exit ${run.status}, ${seconds.toFixed(1)} s\n${out.slice(-3000)}`);
console.log(`merge-batch mirror timeout: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
