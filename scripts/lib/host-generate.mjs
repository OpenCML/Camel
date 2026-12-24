// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The host half of the generated-file step, as the merge seat runs it (`scripts/merge-batch.mjs`):
 * one command that checks every `host` entry, regenerates a stale one and sends the files back in the
 * same run, through `internal/tools/camel-remote.ps1 -Generate`.
 *
 * `-NoBuild` is passed when the batch changed nothing the build reads, because then the install the
 * seat holds is already the one this tree's sources build. That claim is about the seat's own tree,
 * and it can be false for a tree the seat did not build: an install collected by another tree's run,
 * or replaced under this one, is not this tree's build even when no build input changed. The guard
 * inside `camel-remote.ps1` is what answers the claim, and it is the only thing that can: it reads the
 * products, their recorded hashes and the sources sent, on the host, at the moment of the run. So the
 * step asks with `-NoBuild` and, when that guard refuses, asks again with the build the guard asked
 * for. Comparing a recorded tree sha or an mtime here instead would be a second opinion that can be
 * wrong between the comparison and the run, and it would still need the build the guard is asking for.
 *
 * The refusal is told apart from every other failure by what it says, not by its exit code: the code
 * for a refused guard (4) is also the code for a seat checkout another run holds, and building again
 * on that one would queue behind the run that holds it for no reason.
 */

/** The marker and the line the `-NoBuild` guard prints when the install is not this tree's build. */
const STALE_MARKER = '__CAMEL_REMOTE_STALE_BINARY__'
const STALE_LINE = /-NoBuild refused/

/**
 * The command that runs the step on the host. `noBuild` is the difference between the two asks, and
 * `buildConfig` is the configuration the batch built: a step that left it out would build the tool's
 * default instead, a second compile of the same sources.
 */
export function hostGenerateCommand({ tool, seat, noBuild, buildConfig = 'release' }) {
    const build = `${noBuild ? ' -NoBuild' : ''} -Build ${buildConfig}`
    // `-Jobs 4` stays: this step runs generators on the host, not a build and not the plan layer, so
    // it belongs to neither slot class whose width `-Reserved` now names -- keep the one width it had.
    return `pwsh -NoProfile -File "${tool}" -Path "${seat}"${build} -Generate -Jobs 4 -Reserved`
}

/** Whether this output is the guard saying "this install was not built from the sources you sent". */
export function staleInstallRefusal(text) {
    const said = String(text ?? '')
    return said.includes(STALE_MARKER) || STALE_LINE.test(said)
}

/**
 * Ask with `-NoBuild` if the caller says the install stands for this tree, and ask again with the
 * build when the guard refuses that. `run` is the spawn (`(command) => { status, stdout, stderr }`);
 * `say` is where the reason for the second ask goes. Returns the last result, so a failure other than
 * the guard's is the caller's to report exactly as before.
 */
export function hostGenerateWithFallback({ noBuild, tool, seat, buildConfig, run, say = () => {} }) {
    const first = run(hostGenerateCommand({ tool, seat, noBuild, buildConfig }))
    if (!noBuild || first.status === 0) return { done: first, built: false }
    if (!staleInstallRefusal(`${first.stdout ?? ''}${first.stderr ?? ''}`)) return { done: first, built: false }
    say('the install here was not built from the sources this run sent (the -NoBuild guard refused it); building it once and regenerating with that build')
    return { done: run(hostGenerateCommand({ tool, seat, noBuild: false, buildConfig })), built: true }
}