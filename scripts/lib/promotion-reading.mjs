// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What is wrong with a `summary.json` as a promotion reading, as a pure list of sentences.
 *
 * It is a function and not a block inside the worker so that the cheap question -- "does a reading
 * of another build get refused, and does the refusal touch the counts?" -- can be answered by a
 * test with a hand-written document, without a tree, a host or half an hour. The cost of measuring
 * a string branch should not be a layer run.
 *
 * Nothing here counts: `rows` is read and never changed, so a refused reading is not one red and
 * not one pass -- it is a reading of another configuration, which is a different kind of thing.
 *
 * @param {{ file: string, rows: unknown[] | null, tier: string | null, build: string | null }} reading
 * @returns {string[]}
 */
export function readingProblems({ file, rows, tier, build }) {
    const problems = []
    if (!rows) return problems
    if (!tier) problems.push(`${file} does not say which tier it measured, so the record could not name it`)
    // The reading has to be a release one. A profile build does not answer the same table: some
    // cases read green there that Release reports red, and the reverse. The refusal names the build
    // the run actually used.
    if (build !== null && build !== 'release') {
        problems.push(
            `this reading was taken with \`${build}\`, not release: a promotion takes release readings only ` +
                `(add \`-Build release\` to the layer command; the run is not counted as red or green)`,
        )
    }
    if (build === null) {
        problems.push(`${file} does not say which build it measured, so the record could not name the configuration`)
    }
    return problems
}