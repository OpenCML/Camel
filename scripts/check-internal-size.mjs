#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * How much the internal tree holds: its file count and the number of lines in it.
 *
 * The internal tree is the one place where the repository keeps pages that no reader of the published
 * project needs: reports, reviews, plans, item records, the collaboration protocol. It is also the one
 * place nothing measured, so it only grew. These two counts are its size, and `scripts/guards-baseline.json`
 * holds the number each must not pass -- a cap, named in that file's `_caps`: a size that is only measured
 * when somebody remembers to look is a size that grows by default.
 *
 * Both numbers are read from the files a checkout tracks under the internal tree, not from whatever a disk
 * happens to hold: a developer's ignored local settings file is not content of the tree, and a count
 * that moves with a machine would be a count no batch could stand behind. A file with a NUL byte in
 * its first four kilobytes is counted as a file and contributes no lines (it is not text, and its
 * newlines would be a number about bytes).
 *
 * The cap is a fixed ceiling, not a ratchet, and a reading never moves it: `--update-baseline` does not
 * write one back, and the merge batch neither raises nor lowers it. When the tree reaches the cap, what
 * is lowered is the tree -- the retention rules of the internal tree -- never the number: the internal
 * tree reached 1.12 million lines under a baseline that was raised to the reading, and the records are
 * most of what grew it. Of the two caps the file count binds first: the caps were set from readings of
 * 243 of 300 files and 79 698 of 85 000 lines, so the tree runs out of files before it runs out of
 * lines.
 *
 * This script only reports the two counts; it is not a gate. The gate is `scripts/guards.mjs` (which
 * owns the caps and judges them) and the pre-push hook (which asks it about the tree a push sends). A
 * count at or over a cap is a red there, not here: this script exits 0 and prints the reading.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-internal-size.mjs                both counts, last lines `guard-count: …`
 *   node scripts/check-internal-size.mjs --root <dir>   read another tree
 *   node scripts/check-internal-size.mjs --rev <rev>    both counts of the tree at a revision, not the checkout
 *
 * The last two lines are `guard-count: check-internal-files <n>` and
 * `guard-count: check-internal-lines <n>`: `scripts/guards.mjs` reads one line per guard it lists, and
 * both names are served by this one measurement so that the two numbers cannot be taken from two
 * different walks of the tree. With `--rev`, that tree is read from the commit object, so a checkout
 * holding other work does not answer for the tree being sent.
 */

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync, execFileSync } from './lib/child-process.mjs'
import { parseOptions } from './lib/args.mjs'
import { fileURLToPath } from 'node:url'
import { printGuardCount } from './lib/guard-count.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const cli = parseOptions(process.argv.slice(2), {
    label: 'check-internal-size',
    usage: 'node scripts/check-internal-size.mjs [--root <dir>] [--rev <rev>]',
    options: [
        { name: '--root', value: true },
        { name: '--rev', value: true },
    ],
})
const root = path.resolve(cli.value('--root', path.join(HERE, '..')))
const rev = cli.value('--rev', '')
if (cli.has('--root') && !fs.existsSync(root)) {
    console.error('--root: no such directory')
    process.exit(2)
}
if (cli.has('--rev') && !rev) {
    console.error('--rev: no revision')
    process.exit(2)
}

/** The files a tree holds under the internal directory, as paths relative to `root`. */
export function internalFiles(root, rev = '') {
    if (rev) {
        const listed = spawnSync('git', ['-C', root, 'ls-tree', '-r', '--name-only', '-z', rev, '--', 'internal'], {
            encoding: 'utf8',
            maxBuffer: 256 * 1024 * 1024,
        })
        if (listed.status !== 0 || typeof listed.stdout !== 'string') {
            throw new Error(`git ls-tree ${rev} -- internal failed: ${(listed.stderr ?? '').trim() || `exit ${listed.status}`}`)
        }
        return listed.stdout.split('\0').filter(Boolean)
    }
    const run = spawnSync('git', ['-C', root, 'ls-files', '-z', '--', 'internal'], {
        encoding: 'utf8',
        maxBuffer: 256 * 1024 * 1024,
    })
    if (run.status === 0 && typeof run.stdout === 'string') {
        return run.stdout.split('\0').filter(Boolean)
    }
    // A tree that is not a checkout is read as it stands: the sample trees the guard's own test builds
    // have no index, and a count of what is there is still a count.
    return walk(path.join(root, 'internal')).map((full) => path.relative(root, full))
}

/** The bytes of every named file at `rev`, read in one `git cat-file --batch` rather than one process each. */
function blobsAt(root, rev, files) {
    const blobs = new Map()
    if (files.length === 0) return blobs
    if (files.some((file) => file.includes('\n'))) {
        throw new Error(`a path under internal at ${rev} holds a newline and cannot be read by cat-file --batch`)
    }
    const input = `${files.map((file) => `${rev}:${file}`).join('\n')}\n`
    const out = execFileSync('git', ['-C', root, 'cat-file', '--batch'], {
        input,
        maxBuffer: 256 * 1024 * 1024,
        windowsHide: true,
    })
    let position = 0
    for (const file of files) {
        const newline = out.indexOf(0x0a, position)
        if (newline < 0) throw new Error(`git cat-file --batch ended before ${rev}:${file}`)
        const header = out.toString('utf8', position, newline)
        position = newline + 1
        const fields = header.split(' ')
        const size = Number(fields[2])
        if (fields[1] !== 'blob' || !Number.isFinite(size)) {
            throw new Error(`git cat-file --batch could not read ${rev}:${file}: ${header}`)
        }
        blobs.set(file, out.subarray(position, position + size))
        position += size + 1
    }
    return blobs
}

function walk(directory) {
    if (!fs.existsSync(directory)) return []
    const files = []
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const full = path.join(directory, entry.name)
        if (entry.isDirectory()) files.push(...walk(full))
        else if (entry.isFile()) files.push(full)
    }
    return files
}

const BINARY_PROBE = 4096

/** How many lines `text` has: a last line without its newline is still a line, an empty file has none. */
export function lineCount(text) {
    if (text === '') return 0
    const breaks = text.split('\n').length - 1
    return text.endsWith('\n') ? breaks : breaks + 1
}

/** The two numbers: files in the internal tree, and the lines of the text ones. */
export function measure(root, rev = '') {
    const files = internalFiles(root, rev)
    const blobs = rev ? blobsAt(root, rev, files) : null
    let lines = 0
    let binary = 0
    for (const file of files) {
        let bytes
        if (rev) {
            bytes = blobs.get(file)
            if (!bytes) throw new Error(`git cat-file --batch returned no bytes for ${rev}:${file}`)
        } else {
            try {
                bytes = fs.readFileSync(path.join(root, file))
            } catch {
                continue // a tracked file missing from this checkout is not this measurement's question
            }
        }
        if (bytes.subarray(0, BINARY_PROBE).includes(0)) {
            binary += 1
            continue
        }
        lines += lineCount(bytes.toString('utf8'))
    }
    return { files: files.length, lines, binary }
}

function main() {
    try {
        const { files, lines, binary } = measure(root, rev)
        console.log(`internal: ${files} file(s), ${lines} line(s) of text, ${binary} binary file(s)`)
        printGuardCount('check-internal-files', files)
        printGuardCount('check-internal-lines', lines)
        return 0
    } catch (error) {
        console.error(`check-internal-size: ${error.message}`)
        return 2
    }
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    process.exit(main())
}