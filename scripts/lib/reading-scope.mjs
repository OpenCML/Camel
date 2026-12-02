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

/** `corpus.HANDOVER`: the language author's drafts, not the repository's language surface. */
export const AST_HANDOVER = 'internal/'

/** `corpus.SKIP_DIRS`, and `corpus.walk`'s `out_lr` prefix rule below. */
const AST_SKIP_DIRS = new Set(['.git', 'node_modules', 'build', 'out', 'tmp', 'third_party', 'dist', 'vendor', '.cache', '__pycache__', 'tmp_q', 'results'])

/**
 * Whether a path is part of the corpus the AST record covers (`test/tools/parsecheck/corpus.py`'s walk,
 * which `scripts/check-ast-hashes.mjs` counts with this same function): every `.cml` of the repository
 * outside the drafts and the skipped directories.
 */
export function inAstScope(file) {
    if (!file.endsWith('.cml') || file.startsWith(AST_HANDOVER)) return false
    return !file.split('/').some((part) => AST_SKIP_DIRS.has(part) || part.startsWith('out_lr'))
}

/**
 * Whether any of the files is a `.cml` the AST record has a line for. Adding, changing or deleting one
 * leaves the record stale unless it is updated, wherever the file lives: `benchmarks/` is not a case,
 * yet its `.cml` files are in the record.
 */
export function reachesAstRecord(files) {
    return files.some(inAstScope)
}

/** Whether any of the files is a case, a plan or a page a plan reads, or a `.cml` the AST record covers. */
export function reachesCases(files) {
    return files.some((file) => /^(test|examples|docs)\//.test(file)) || reachesAstRecord(files)
}

/**
 * Whether every changed file is a page or an internal record: `docs/` anywhere, and `internal/`
 * outside `internal/tools/`, because those tools run the plans and a change there can move a reading.
 *
 * A batch of this shape has no plan to read (the selector names plans whose cases are another layer,
 * so a fast run of them starts nothing and exits 2) and changes nothing the build reads, so the merge
 * lands it as a documentation merge -- `Lane-Reading: docs-only`, which the push hook documents -- and
 * neither builds nor reads. The reports a promotion lands are the shape this exists for: a batch that only added
 * reports used to schedule a reading that had nothing to read.
 */
export function docsOnly(files) {
    return (
        files.length > 0 &&
        files.every((file) => file.startsWith('docs/') || (file.startsWith('internal/') && !file.startsWith('internal/tools/')))
    )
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
