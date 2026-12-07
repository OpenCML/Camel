// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A tool test that builds a scratch repository must not write into the repository it is run from.
 *
 * The way it happened: `git -C <scratch> config user.name ...` was run from inside a hook, the hook
 * had exported `GIT_DIR` pointing at the real `.git`, and `GIT_DIR` beats `-C` -- so the scratch
 * test's identity landed in the shared checkout's config, once per run, unnoticed.
 *
 * `test/tools/git-env.mjs` scrubs the variables that would do this, and every tool test that spawns
 * git imports it. This file checks the mechanism itself, on two throwaway repositories:
 *
 *   1. with `GIT_DIR` set and inherited as-is, `git -C <b> config user.name x` writes into `<a>` --
 *      the leak, reproduced in a scratch pair so nothing shared is touched;
 *   2. with the environment `git-env.mjs` produces, the same command writes into `<b>` and leaves
 *      `<a>` alone;
 *   3. the repository this test is running in is unchanged by both (its `user.name` before is the
 *      one after).
 *
 * Usage: node test/tools/git-env.test.mjs
 * Exit: 0 when both readings hold and this repository's identity is unchanged, 1 otherwise.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';
import { gitEnv } from './git-env.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const checkout = path.resolve(here, '..', '..');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args, env) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8', env }).replace(/\n+$/, '');
}

function makeRepo(dir) {
    fs.mkdirSync(dir, { recursive: true });
    git(dir, ['init', '--quiet'], gitEnv());
    git(dir, ['config', 'user.email', 'a@example.invalid'], gitEnv());
    git(dir, ['config', 'user.name', 'a-before'], gitEnv());
    fs.writeFileSync(path.join(dir, 'a.txt'), 'a\n');
    git(dir, ['add', '-A'], gitEnv());
    git(dir, ['commit', '--quiet', '-m', 'a base'], gitEnv());
    return dir;
}

const read = (dir, key) => {
    const run = spawnSync('git', ['-C', dir, 'config', '--get', key], { encoding: 'utf8', env: gitEnv() });
    return run.status === 0 ? run.stdout.trim() : '';
};

const commonDir = git(checkout, ['rev-parse', '--git-common-dir'], gitEnv());
const configFile = path.resolve(checkout, commonDir, 'config');
const configBefore = fs.readFileSync(configFile);
const before = { name: read(checkout, 'user.name'), email: read(checkout, 'user.email') };

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'git-env-'));
const a = makeRepo(path.join(work, 'a'));
const b = makeRepo(path.join(work, 'b'));

// 1. The leak, in a scratch pair: `-C b` but `GIT_DIR=a` writes to a.
const leakEnv = { ...gitEnv(), GIT_DIR: path.join(a, '.git') };
git(b, ['config', 'user.name', 'written-with-git-dir'], leakEnv);
check(
    'a GIT_DIR inherited from the caller wins over -C, and writes into the other repository (the leak)',
    read(a, 'user.name') === 'written-with-git-dir' && read(b, 'user.name') === 'a-before',
    `a=${read(a, 'user.name')} b=${read(b, 'user.name')}`,
);

// 2. The fix: the same call with the environment git-env.mjs hands out writes to `-C`'s repository.
git(b, ['config', 'user.name', 'written-here'], gitEnv());
check(
    'with the environment git-env.mjs produces, -C decides and the other repository is untouched',
    read(a, 'user.name') === 'written-with-git-dir' && read(b, 'user.name') === 'written-here',
    `a=${read(a, 'user.name')} b=${read(b, 'user.name')}`,
);

// 3. Where the write landed, by origin: the fixture's own `.git/config`, never this checkout's.
//    `config --show-origin` names the file each value came from, which is the reading that tells a
//    `--local` write into a fixture apart from one that landed in the shared checkout.
const origin = (dir, key) => {
    const run = spawnSync('git', ['-C', dir, 'config', '--show-origin', '--get-all', key], { encoding: 'utf8', env: gitEnv() });
    return (run.stdout ?? '').trim().split(/\r?\n/).filter(Boolean);
};
const ours = origin(b, 'user.name');
const shared = origin(checkout, 'user.name');
check(
    "the identity written in the fixture is read from the fixture's own config",
    // git prints a `--local` origin relative to the repository (`file:.git/config`) and a global one
    // absolute (`file:D:/Home/.gitconfig`): the first form is the one a fixture may write.
    ours.some((line) => line.endsWith('written-here') && line.includes('.git/config')),
    `b: ${ours.join(' | ')}`,
);
check(
    'nothing the fixture wrote appears in this checkout config',
    origin(checkout, 'user.name').every((line) => !line.includes('written-here') && !line.includes('written-with-git-dir')),
    `checkout: ${shared.join(' | ')}`,
);

// 4. This checkout: the same identity before and after.
const after = { name: read(checkout, 'user.name'), email: read(checkout, 'user.email') };
check(
    "this checkout's own identity is what it was before the run",
    before.name === after.name && before.email === after.email,
    `before=${before.name} <${before.email}> after=${after.name} <${after.email}>`,
);
check(
    "this checkout's config file is byte for byte what it was before the run",
    configBefore.equals(fs.readFileSync(configFile)),
    `${configFile}: ${configBefore.length} bytes before, ${fs.readFileSync(configFile).length} after`,
);

fs.rmSync(work, { recursive: true, force: true });

let failed = 0;
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
    } else {
        failed += 1;
        console.log(`FAIL  ${one.name}`);
        if (one.detail) console.log(`      ${one.detail}`);
    }
}
console.log(`git-env: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);