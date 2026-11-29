// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a reading of the fast layer depends on, as two predicates over changed paths. The merge seat
 * decides from them what to read after a batch, and a promotion decides from them whether a reading
 * taken earlier still stands: a range that changes neither kind of path leaves a reading as it was.
 */

import { BUILD_INFO_ROOT_FILES, BUILD_INFO_ROOTS } from '../common.js'

/** Whether any of the files is one the build reads; the list is the one the build's stamp hashes. */
export function reachesBuild(files) {
    return files.some((file) => BUILD_INFO_ROOT_FILES.includes(file) || BUILD_INFO_ROOTS.includes(file.split('/')[0]))
}

/**
 * Whether any of the files is part of what builds the program under test or runs the plans and
 * carries their readings back: the npm entry points and the scripts they load, and the host-side tools.
 * Such a change can move a reading without touching a source or a case, so it is read like a change
 * the build reads.
 */
export function reachesMachinery(files) {
    return files.some((file) => file === 'package.json' || file.startsWith('scripts/') || file.startsWith('internal/tools/'))
}

/** Whether any of the files is a case, a plan or a page a plan reads. */
export function reachesCases(files) {
    return files.some((file) => /^(test|examples|docs)\//.test(file))
}

/**
 * How a change that arrives on integration after a batch was read bears on that reading. 'build':
 * the build reads it. 'read': it is a case, a plan or part of the machinery that runs them, so the
 * reading no longer holds. 'cheap': it is only pages, internal records and the generated files named
 * by the caller; no plan reads those, and the cheap checks (links, the reports index, each generated
 * file's check) are the only readers, so the reading stands once those pass. 'none': nothing above.
 * A generated file counts as cheap even where it lives under a path a plan reads.
 */
export function arrivalClass(files, generatedFiles = []) {
    if (reachesBuild(files)) return 'build'
    const cheap = (file) => generatedFiles.includes(file) || file.startsWith('docs/') || (file.startsWith('internal/') && !file.startsWith('internal/tools/'))
    const rest = files.filter((file) => !cheap(file))
    if (reachesMachinery(rest) || reachesCases(rest)) return 'read'
    return files.some(cheap) ? 'cheap' : 'none'
}
