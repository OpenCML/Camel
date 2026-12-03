#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The configuration a promotion may read. A promotion's red table is what every lane compares its
 * own reading against, so it has to be the build Release users get: a profile build (RelWithDebInfo)
 * prints some of the diagnostics Release compiles out, and a case that is green there can be red or
 * silent in Release. The check is a file read, so a promotion that starts on a tree built for
 * something else stops before it spends an hour reading it.
 *
 * Usage: `import { releaseRefusal, RELEASE } from './lib/promotion-build.mjs'`
 */
import fs from 'node:fs'
import path from 'node:path'

/** The only configuration a promotion reads. */
export const RELEASE = 'Release'

/** Where a build leaves its stamp, relative to the tree root. */
export const STAMP = path.join('out', 'latest', 'build-info.json')

/**
 * The configuration the tree was built as, or null when nothing is built there yet (null is not a
 * refusal: a fresh tree is built by the run itself, with `-Build release`).
 */
export function buildConfigOf(tree) {
    let stamp
    try {
        stamp = JSON.parse(fs.readFileSync(path.join(tree, STAMP), 'utf8'))
    } catch (error) {
        if (error && error.code === 'ENOENT') return null
        return ''
    }
    return typeof stamp?.config === 'string' && stamp.config ? stamp.config : ''
}

/**
 * What is wrong with the tree a promotion is about to read, or null when it may read it. The refusal
 * names the configuration it found, because "not Release" alone leaves the reader to guess whether the
 * tree was built for another purpose or not built at all.
 */
export function releaseRefusal(tree) {
    const config = buildConfigOf(tree)
    if (config === null) return null
    if (config === RELEASE) return null
    const named = config || 'an unknown configuration'
    return (
        `promote: the reading tree was built as ${named}, not ${RELEASE}: a promotion reads a ${RELEASE} build, ` +
        `because the red table it writes is what every lane compares its own reading against. ` +
        `Build the tree with the release configuration and run the promotion again.`
    )
}