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
 *   2. when the binary names itself a Release build (`--version` says `(Build …)`) the answer is a
 *      skip whose reason names the plan's declaration and says `this build is Release`;
 *   3. when the binary names itself a Profile build the answer is `null` -- the entry may run;
 *   4. a plan that does not declare it answers `null` on any build, so nothing that never asked for
 *      a Profile build is skipped.
 *
 * The word a binary answers is named here rather than probed (`options.buildWord`), so this test
 * reads the decision and not a build's instrumentation; the readings of a real Profile build are the
 * plan's own.
 *
 * Usage: node test/tools/profile-build-plan.test.mjs
 * Exit: 0 when all four hold, 1 otherwise.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildWordOfVersion, loadPlanEntries, profileBuildAnswer } from './run-tests.mjs';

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

const releaseAnswer = profileBuildAnswer(markedEntries[0], { buildWord: 'Build' });
check(
    'a binary that names itself a Release build skips the entry, and the reason says so',
    releaseAnswer?.skip !== undefined &&
        /profile_build = true/.test(releaseAnswer.skip) &&
        /this build is Release/.test(releaseAnswer.skip),
    JSON.stringify(releaseAnswer),
);

const profileAnswer = profileBuildAnswer(markedEntries[0], { buildWord: 'Profile' });
check('a binary that names itself a Profile build may run', profileAnswer === null, JSON.stringify(profileAnswer));

const unknownAnswer = profileBuildAnswer(markedEntries[0], { buildWord: null });
check(
    'a binary whose version line names no kind of build is not read as a Profile build',
    unknownAnswer?.skip !== undefined && /names no kind of build/.test(unknownAnswer.skip),
    JSON.stringify(unknownAnswer),
);

check(
    'the version line is read for the word that names the build',
    buildWordOfVersion('Camel v0.3.0 (Profile 2026-1-1)') === 'Profile' &&
        buildWordOfVersion('Camel v0.3.0 (Build abc)') === 'Build' &&
        buildWordOfVersion('Camel v0.3.0 (Debug abc)') === 'Debug' &&
        buildWordOfVersion('Camel v0.3.0') === null,
    'a line that names none is not read as one',
);

const plainEntries = loadPlanEntries(plain).entries;
check(
    'a plan that does not declare it is not skipped on Release',
    plainEntries.every((one) => one.__profileBuild === undefined) &&
        profileBuildAnswer(plainEntries[0], { buildWord: 'Build' }) === null,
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