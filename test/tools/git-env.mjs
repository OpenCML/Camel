// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A tool test that builds its own scratch repositories must not be steered by the checkout that
 * happens to be running it.
 *
 * When one of these tests is started from a git hook, git exports `GIT_DIR` (and often
 * `GIT_WORK_TREE`, `GIT_INDEX_FILE`) pointing at the *real* repository. Those variables beat `-C`:
 * `git -C <scratch dir> config user.name ...` writes into the real `.git/config`, and a test that
 * only meant to name its own fixture edits the repository every lane shares. That has happened --
 * a test identity (`merge-batch test / merge-batch@example.invalid`) was written into the shared
 * checkout's config by a run started from a hook.
 *
 * Importing this module scrubs the variables from this process before the first child starts, so
 * every `execFileSync('git', ...)` and `spawnSync('git', ...)` below inherits a clean environment
 * and `-C` decides which repository is meant. A test that wants to point git at a repository on
 * purpose passes the variable to that one child itself.
 */

export const GIT_LOCATION_VARS = [
    'GIT_DIR',
    'GIT_WORK_TREE',
    'GIT_INDEX_FILE',
    'GIT_COMMON_DIR',
    'GIT_OBJECT_DIRECTORY',
    'GIT_ALTERNATE_OBJECT_DIRECTORIES',
    'GIT_NAMESPACE',
    'GIT_PREFIX',
];

/** `process.env` without the variables that redirect git at a repository it was not told about. */
export function gitEnv(extra = {}) {
    const env = { ...process.env, ...extra };
    for (const key of GIT_LOCATION_VARS) {
        if (!(key in extra)) delete env[key];
    }
    return env;
}

/** Called once per process: a child started later can only see what is left here. */
export function scrubGitLocation() {
    for (const key of GIT_LOCATION_VARS) delete process.env[key];
}

scrubGitLocation();