// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The base `node scripts/test.js --changed` measures a change against, in one place so the runner
 * and the case engine cannot pick different ones.
 *
 * Work branches start from `origin/integration`, so the change a branch makes is what differs from
 * the merge base of HEAD and `origin/integration`; `origin/develop` trails integration by many
 * commits and, taken as the base, would select every plan the gap touched. The order:
 *
 *   0. a base a caller names outright (`explicit`: `--base` on a command line), then
 *   1. `CAMEL_TEST_BASE`, when set: whatever it names, as given.
 *
 * A base that is named (0 or 1) is exact: when it does not resolve here the answer carries `refused`, the
 * sentence that says so, and nothing further down the list is tried -- reading another base than the one
 * that was asked for answers a different question under the same name. Only a caller that named nothing
 * gets the chain below.
 *   2. the merge base of HEAD and `origin/integration`.
 *   3. `origin/develop`, when `origin/integration` cannot be read.
 *
 * The answer carries the ref that was asked for and the commit it resolved to, so the first line a
 * run prints can name both.
 */
import { spawnSync } from './child-process.mjs'
import { fileURLToPath } from 'node:url'

export const INTEGRATION_REF = 'origin/integration'
export const FALLBACK_REF = 'origin/develop'

function git(args, cwd) {
    const ran = spawnSync('git', args, { cwd, encoding: 'utf8', windowsHide: true })
    return ran.error || ran.status !== 0 ? null : ran.stdout.trim()
}

/**
 * `{ ref, hash, how, kind, refused }`: `ref` is what `git diff` is given (the explicit value, the merge-base
 * commit, or the fallback ref), `hash` the commit it names or null when it names nothing here, `how` the
 * sentence that says why this base, `kind` the same answer as a name ('explicit', 'env', 'merge-base' or
 * 'fallback') for a caller that compares it rather than reads it, and `refused` the sentence for a named
 * base that does not resolve (null otherwise).
 */
export function resolveChangedBase({ env = process.env, cwd = process.cwd(), explicit = null } = {}) {
    const named = explicit || env.CAMEL_TEST_BASE
    if (named) {
        const how = explicit ? '--base' : 'CAMEL_TEST_BASE'
        const hash = git(['rev-parse', '--verify', '--quiet', `${named}^{commit}`], cwd)
        return {
            ref: named,
            hash,
            how,
            kind: explicit ? 'explicit' : 'env',
            refused: hash ? null : `${how} ${named} does not resolve to a commit here (\`git rev-parse --verify --quiet ${named}^{commit}\` answered nothing); name a commit that exists (a sha), or fetch the remote so the name exists, or give no base`,
        }
    }
    const common = git(['merge-base', 'HEAD', INTEGRATION_REF], cwd)
    if (common) return { ref: common, hash: common, how: `merge base of HEAD and ${INTEGRATION_REF}`, kind: 'merge-base', refused: null }
    return { ref: FALLBACK_REF, hash: git(['rev-parse', '--verify', '--quiet', `${FALLBACK_REF}^{commit}`], cwd), how: `${FALLBACK_REF}, because ${INTEGRATION_REF} cannot be read`, kind: 'fallback', refused: null }
}

/** The first line of a run: which base, and the commit. */
export function describeChangedBase(base) {
    return `--changed base: ${base.ref}${base.hash && base.hash !== base.ref ? ` (${base.hash})` : ''}${base.hash ? '' : ' (does not resolve)'} -- ${base.how}`
}

// `node scripts/lib/changed-base.mjs` prints the commit the base resolves to in the current directory,
// or an empty line when it names nothing here, so a caller outside node (camel-remote.ps1) asks the same
// question the runner does instead of deciding a base of its own.
if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
    const base = resolveChangedBase()
    if (base.refused) {
        process.stderr.write(`${base.refused}
`)
        process.exit(2)
    }
    process.stdout.write(`${base.hash ?? ''}\n`)
}
