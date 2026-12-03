// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A plan that declares `profile_build = true` on Release: its entries are skipped with the reason,
 * not started and reported red for output a Release build cannot print.
 *
 * Four readings, on the runner's own functions:
 *
 *   1. `loadPlanEntries` marks every entry of the plan (`__profileBuild`), inherited from the plan's
 *      field rather than written on each test;
 *   2. on the Release build the answer is a skip whose reason names the plan's declaration and the
 *      build this run measures;
 *   3. on the Profile build the answer is `null` -- the entry may run;
 *   4. a plan that does not declare it answers `null` on Release, so nothing that never asked for a
 *      Profile build is skipped.
 *
 * Usage: node test/tools/profile-build-plan.test.mjs
 * Exit: 0 when all four hold, 1 otherwise.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadPlanEntries, profileBuildAnswer } from './run-tests.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'profile-build-'));

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function planFile(name, extra) {
    const file = path.join(work, name);
    fs.writeFileSync(
        file,
        `${extra}\n[[tests]]\nname = "one"\nkind = "behavior"\ncase = "test/cases/smoke/hello.cml"\n` +
            `\n[[tests]]\nname = "two"\nkind = "behavior"\ncase = "test/cases/smoke/hello.cml"\n`,
    );
    return file;
}

const marked = planFile('marked.plan.toml', 'profile_build = true');
const plain = planFile('plain.plan.toml', 'desc = "reads no instrumented output"');

const markedEntries = loadPlanEntries(marked).entries;
check(
    'every entry of a plan that declares profile_build carries it',
    markedEntries.length === 2 && markedEntries.every((one) => one.__profileBuild === true),
    `entries=${markedEntries.map((one) => `${one.name}:${one.__profileBuild}`).join(',')}`,
);

const releaseAnswer = profileBuildAnswer(markedEntries[0], { build: 'release' });
check(
    'on the Release build the entry is skipped, and the reason names the declaration and the build',
    releaseAnswer?.skip !== undefined && /profile_build = true/.test(releaseAnswer.skip) && /Release/.test(releaseAnswer.skip),
    JSON.stringify(releaseAnswer),
);

const profileAnswer = profileBuildAnswer(markedEntries[0], { build: 'profile' });
check('on the Profile build the entry may run', profileAnswer === null, JSON.stringify(profileAnswer));

const plainEntries = loadPlanEntries(plain).entries;
check(
    'a plan that does not declare it is not skipped on Release',
    plainEntries.every((one) => one.__profileBuild === undefined) && profileBuildAnswer(plainEntries[0], { build: 'release' }) === null,
    JSON.stringify(plainEntries.map((one) => one.__profileBuild)),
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
console.log(`profile-build plan: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);