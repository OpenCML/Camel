#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The home ownership table: which files are one home, read from one place.
 *
 * A guard that derives a file's home from its name is guessing. `scripts/check-edge-kind-layer.mjs`
 * did that: it paired `graph.h` with `graph.cpp` by stem, which was right until `graph.cpp` was
 * split into `graph_edges.cpp` and `control.cpp`; the fragments then read the class's own state
 * from outside the home the pairing knew, and sixteen true readers were reported as crossings.
 *
 * The table in `scripts/home-ownership.json` says the pedigree instead of guessing it:
 *
 *   splits          the file a fragment came from, and every fragment of it. A split is the
 *                   statement "these files are the file they came from", so a reader inside any
 *                   of them is inside the same home, and a later split is a row here rather than
 *                   a new rule in a guard.
 *   directoryHomes  which directory a directory belongs to. The split-library design keeps one of
 *                   these; it is the same question, so it is the same file.
 *   scannedRoots    the directories a guard reads, named one by one. A guard that scanned "the
 *                   repository minus some suffixes" would count a code block in a markdown page
 *                   as an arm of a switch; the list is positive for that reason.
 *   extensions      the source extensions the guards read: `src/**\/*.{cpp,h}`.
 *
 * Loading never trusts the table. A row naming a file, a fragment or a directory the tree does not
 * hold is refused (exit 2 through `loadOwnership`'s caller): a table that quietly drops a row is
 * the same failure as a guard that quietly scans nothing.
 */

import fs from 'node:fs'
import path from 'node:path'

export const TABLE_PATH = 'scripts/home-ownership.json'

const fail = (message) => {
    const error = new Error(`${TABLE_PATH}: ${message}`)
    error.ownershipTable = true
    throw error
}

/** Whether `rel` is a POSIX-shaped path relative to the repository root. */
function isRepoRelative(rel) {
    return (
        typeof rel === 'string' &&
        rel.length > 0 &&
        !path.isAbsolute(rel) &&
        !rel.includes('\\') &&
        !rel.split('/').includes('..')
    )
}

/**
 * Reads and validates the table. `root` is the repository root; paths in the table are relative to
 * it and are reported as written, so a finding names the same path the table does.
 */
export function loadOwnership(root) {
    const full = path.join(root, TABLE_PATH)
    let raw
    try {
        raw = JSON.parse(fs.readFileSync(full, 'utf8'))
    } catch (error) {
        fail(`cannot be read (${error.message})`)
    }

    if (raw.schema !== 1) fail(`names schema ${JSON.stringify(raw.schema)}; this reader knows schema 1`)

    const scannedRoots = Array.isArray(raw.scannedRoots) ? raw.scannedRoots : []
    if (scannedRoots.length === 0) fail('names no scannedRoots, so a guard reading it would scan nothing')
    for (const root_ of scannedRoots) {
        if (!isRepoRelative(root_)) fail(`scannedRoots holds ${JSON.stringify(root_)}, which is not a repository-relative path`)
        if (!fs.existsSync(path.join(root, root_))) fail(`scannedRoots names ${root_}, which this tree does not have`)
    }

    const extensions = Array.isArray(raw.extensions) ? raw.extensions : []
    if (extensions.length === 0) fail('names no extensions, so a guard reading it would match nothing')
    for (const extension of extensions) {
        if (typeof extension !== 'string' || !/^\.[A-Za-z0-9]+$/.test(extension))
            fail(`extensions holds ${JSON.stringify(extension)}, which is not a suffix such as '.cpp'`)
    }

    const splits = raw.splits && typeof raw.splits === 'object' ? raw.splits : {}
    /** @type {Map<string, string[]>} fragment -> every file of its lineage, itself included */
    const lineage = new Map()
    /** @type {Map<string, string>} original -> its fragments */
    const fragmentsOf = new Map()
    for (const [original, entry] of Object.entries(splits)) {
        if (!isRepoRelative(original)) fail(`splits names ${JSON.stringify(original)}, which is not a repository-relative path`)
        if (!fs.existsSync(path.join(root, original)))
            fail(`splits names ${original} as a file that was split, and this tree does not have it`)
        const fragments = entry && Array.isArray(entry.fragments) ? entry.fragments : null
        if (fragments === null || fragments.length === 0)
            fail(`splits['${original}'] names no fragments, so the row says nothing`)
        for (const fragment of fragments) {
            if (!isRepoRelative(fragment))
                fail(`splits['${original}'] holds ${JSON.stringify(fragment)}, which is not a repository-relative path`)
            if (!fs.existsSync(path.join(root, fragment)))
                fail(`splits['${original}'] names the fragment ${fragment}, and this tree does not have it`)
            if (fragment === original) fail(`splits['${original}'] names itself as a fragment`)
        }
        fragmentsOf.set(original, [...fragments])
    }
    for (const [original, fragments] of fragmentsOf) {
        const all = [original, ...fragments]
        for (const file of all) {
            const known = lineage.get(file) ?? []
            const union = new Set([...known, ...all])
            lineage.set(file, [...union])
        }
    }

    const directoryHomes = raw.directoryHomes && typeof raw.directoryHomes === 'object' ? raw.directoryHomes : {}
    /** @type {Map<string, string>} directory -> the directory it is part of */
    const dirHome = new Map()
    for (const [directory, entry] of Object.entries(directoryHomes)) {
        if (!isRepoRelative(directory))
            fail(`directoryHomes names ${JSON.stringify(directory)}, which is not a repository-relative path`)
        if (!fs.existsSync(path.join(root, directory)))
            fail(`directoryHomes names ${directory}, which this tree does not have`)
        const home = entry && typeof entry.home === 'string' ? entry.home : null
        if (home === null) fail(`directoryHomes['${directory}'] names no home`)
        if (!isRepoRelative(home))
            fail(`directoryHomes['${directory}'].home is ${JSON.stringify(home)}, which is not a repository-relative path`)
        if (!fs.existsSync(path.join(root, home)))
            fail(`directoryHomes['${directory}'] points at ${home}, which this tree does not have`)
        dirHome.set(directory, home)
    }

    const enumHomes = raw.enumHomes && typeof raw.enumHomes === 'object' ? raw.enumHomes : {}
    /** @type {Map<string, {files: Set<string>, dirs: Set<string>}>} */
    const enumHome = new Map()
    for (const [name, entry] of Object.entries(enumHomes)) {
        const declaredIn = entry && Array.isArray(entry.declaredIn) ? entry.declaredIn : []
        if (declaredIn.length === 0) fail(`enumHomes['${name}'] names no declaredIn, so the row says nothing`)
        const files = new Set()
        const dirs = new Set()
        for (const file of declaredIn) {
            if (!isRepoRelative(file))
                fail(`enumHomes['${name}'] holds ${JSON.stringify(file)}, which is not a repository-relative path`)
            if (!fs.existsSync(path.join(root, file)))
                fail(`enumHomes['${name}'] names ${file}, which this tree does not have`)
            files.add(file)
            dirs.add(path.posix.dirname(file))
        }
        enumHome.set(name, { files, dirs })
    }

    const knownOutside = raw.knownOutside && typeof raw.knownOutside === 'object' ? raw.knownOutside : {}
    /** @type {Map<string, {reason: string, migration: string}>} */
    const outsideRows = new Map()
    for (const [file, entry] of Object.entries(knownOutside)) {
        if (!isRepoRelative(file))
            fail(`knownOutside names ${JSON.stringify(file)}, which is not a repository-relative path`)
        if (!fs.existsSync(path.join(root, file))) fail(`knownOutside names ${file}, which this tree does not have`)
        const reason = entry && typeof entry.reason === 'string' ? entry.reason.trim() : ''
        const migration = entry && typeof entry.migration === 'string' ? entry.migration.trim() : ''
        if (reason.length === 0)
            fail(`knownOutside['${file}'] gives no reason, and a row without one is a silent permission`)
        if (migration.length === 0) fail(`knownOutside['${file}'] names no migration, so nothing says how the row ends`)
        outsideRows.set(file, { reason, migration })
    }

    const matchesScan = (rel) => {
        if (!scannedRoots.some((scanned) => rel === scanned || rel.startsWith(`${scanned}/`))) return false
        const suffix = path.extname(rel)
        return extensions.includes(suffix)
    }

    return {
        scannedRoots,
        extensions,
        /** Every file that shares `rel`'s home: it and its split lineage. */
        homeOf(rel) {
            const key = rel.split(path.sep).join('/')
            return new Set(lineage.get(key) ?? [key])
        },
        /** The fragments recorded for `rel`, when it is the file a split came from. */
        fragmentsOf(rel) {
            const key = rel.split(path.sep).join('/')
            return [...(fragmentsOf.get(key) ?? [])]
        },
        /** The directory that `directory` belongs to, or the directory itself when no row says. */
        directoryHomeOf(directory) {
            const key = directory.split(path.sep).join('/')
            const home = dirHome.get(key)
            return home === undefined ? key : home
        },
        /**
         * Whether `rel` belongs to the family that declares `enumName`: the directory tree of the
         * declaring file, the declaring file itself, and the fragments of any split of it. This is
         * the "the kinds are enumerated in one place" side of the invariant; a switch over the
         * stored kind anywhere else is outside its home.
         */
        inEnumHome(rel, enumName) {
            const entry = enumHome.get(enumName)
            if (entry === undefined) fail(`enumHomes has no row for '${enumName}', so 'home' would mean nothing`)
            const key = rel.split(path.sep).join('/')
            for (const file of this.homeOf(key)) {
                if (entry.files.has(file)) return true
                const directory = path.posix.dirname(file)
                if ([...entry.dirs].some((declaring) => directory === declaring || directory.startsWith(`${declaring}/`)))
                    return true
            }
            return false
        },
        matchesScan,
        /**
         * The row that records a file as knowingly outside the home, when the table has one. A row
         * carries a reason and the migration that ends it: it is a debt with a name, not a switch
         * that permits any crossing.
         */
        knownOutsideOf(rel) {
            return outsideRows.get(rel.split(path.sep).join('/')) ?? null
        },
        /** How many such rows the table holds: the number must not grow. */
        knownOutsideCount() {
            return outsideRows.size
        },
    }
}