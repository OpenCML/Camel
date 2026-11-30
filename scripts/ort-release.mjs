// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Where the pinned ONNX Runtime library is, once `npm run fetch-ort` has put it there.
 *
 * The pin (version, file, SHA-256 per platform) is `scripts/ort-release.json`; this module is the
 * only reader of it and the only place that says where the fetched copy lives. `fetch-ort.mjs`
 * writes the file, `collect-out.js` reads it.
 */
import fs from 'fs'
import path from 'path'
import { fileURLToPath } from 'url'

const SCRIPTS_DIR = path.dirname(fileURLToPath(import.meta.url))
export const ORT_PIN = JSON.parse(fs.readFileSync(path.join(SCRIPTS_DIR, 'ort-release.json'), 'utf8'))

/** `linux-x64`, `win32-arm64`, ...: the key of a platform in the pin. */
export const PLATFORM_KEY = `${process.platform}-${process.arch}`

/** The pin's entry for this machine, or `undefined` when no release is pinned for it. */
export const PLATFORM_ENTRY = ORT_PIN.platforms[PLATFORM_KEY]

/** `.cache/` is git-ignored and outside the source fingerprint, so a fetch never dirties the tree. */
export function fetchedLibraryPath(repoRoot) {
    if (PLATFORM_ENTRY === undefined) return null
    return path.join(repoRoot, '.cache', 'onnxruntime', ORT_PIN.version, PLATFORM_KEY, PLATFORM_ENTRY.install_as)
}

/** The fetched library when it is there, else `null`. */
export function findFetchedLibrary(repoRoot) {
    const p = fetchedLibraryPath(repoRoot)
    return p !== null && fs.existsSync(p) ? p : null
}
