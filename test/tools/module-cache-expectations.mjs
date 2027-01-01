// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The cache expectations a fixture program's run is held to, shared by the tests that read a cache
 * report's rows and hold the program to them.
 *
 * A unit the program builds and writes is taken from the cache on the next run: a `cache.hit` and
 * no `cache.miss` or `cache.keymismatch`. Two units are not the program's to cache. The entry
 * module is never cached, so its miss names the entry. The ambient prelude is compiled from its
 * source; a program that builds none of the bodies of the prelude's declared functions does not
 * build its record either (a record of declarations alone is not the whole unit), so every run
 * names that refusal as a `cache.miss`. So a warm run may name those two as misses, and any other
 * miss, or any key mismatch, is one to answer for.
 */

/** The last dotted part of a row's detail: the unit a cache fate names (`rulesets.jvp` -> `jvp`). */
export function unitOfDetail(detail) {
    return detail.split(' ')[0].split('.').pop()
}

/** The row the entry module's miss: the entry is not a cached unit. */
export function isEntryMiss(row) {
    return row.name === 'cache.miss' && row.detail.includes('the entry module is not cached')
}

/** The row the ambient prelude's refusal: the unit did not build the bodies of its declared functions here. */
export function isPreludeNotBuiltMiss(row) {
    return (
        row.name === 'cache.miss' &&
        unitOfDetail(row.detail) === 'prelude' &&
        row.detail.includes('its declared function graphs have bodies the unit did not build here')
    )
}

/** The rows a warm run names as a miss or a key mismatch other than the entry and the prelude's refusal. */
export function unexplainedMisses(rows) {
    return rows.filter(
        (row) =>
            (row.name === 'cache.miss' || row.name === 'cache.keymismatch') &&
            !isEntryMiss(row) &&
            !isPreludeNotBuiltMiss(row)
    )
}
