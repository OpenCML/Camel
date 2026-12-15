// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import { spawnSync } from 'child_process'
import fs from 'fs'
import path from 'path'

// The repository pins one clang-format major version in `.clang-format-version`.
export function readPin(repoRoot) {
    const text = fs.readFileSync(path.join(repoRoot, '.clang-format-version'), 'utf-8')
    const major = parseInt(text.trim(), 10)
    if (!Number.isInteger(major)) {
        throw new Error('.clang-format-version must hold a single major version number')
    }
    return major
}

export function majorOf(versionText) {
    const m = /version\s+(\d+)\./.exec(versionText)
    return m ? parseInt(m[1], 10) : null
}

function spawnTool(bin, args, cwd = undefined) {
    // A Windows batch wrapper cannot be started without a shell.
    const shell = process.platform === 'win32' && /\.(cmd|bat)$/i.test(bin)
    return spawnSync(bin, args, { encoding: 'utf-8', shell, cwd })
}

// The major version of the formatter `bin` names, or null when it is missing or unreadable.
export function formatterMajor(bin) {
    const proc = spawnTool(bin, ['--version'])
    if (proc.error || proc.status !== 0) {
        return null
    }
    return majorOf(`${proc.stdout}`)
}

// The new-side line ranges of the hunks in a `git diff -U0` text. Pure deletions have no new-side
// lines and give no range.
export function changedRanges(diffText) {
    const ranges = []
    for (const m of diffText.matchAll(/^@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@/gm)) {
        const first = parseInt(m[1], 10)
        const count = m[2] === undefined ? 1 : parseInt(m[2], 10)
        if (count > 0) {
            ranges.push([first, first + count - 1])
        }
    }
    return ranges
}

// Formats only the changed lines of `files` in place with `bin` when it is the pinned major version.
// `rangesOf(file)` gives the [first, last] line ranges to format; a file without ranges is not touched.
// With another formatter no file is touched: one line says what was found and what is pinned.
// Returns true when the formatter was run.
// With `check` the files are only judged: the formatter runs with `--dry-run -Werror` and nothing is
// written. The answer is then the list of files it would rewrite, or null when no pinned formatter is
// here to judge them -- "could not judge" is not "nothing to rewrite".
// `cwd` is the tree the file names are relative to: the formatter is started there, so the files it
// judges or rewrites are that tree's and not those of whichever checkout the caller stood in.
export function formatWithPin(files, { bin, pin, rangesOf, check = false, cwd = undefined, log = console.log, logError = console.error }) {
    const found = formatterMajor(bin)
    if (found !== pin) {
        const what = found === null ? 'no usable clang-format' : `clang-format ${found}`
        log(
            `[format] found ${what}, the repository pins clang-format ${pin}: ` +
                `${files.length} staged file(s) left as they are`
        )
        return check ? null : false
    }
    const wouldRewrite = []
    for (const file of files) {
        const ranges = rangesOf(file)
        if (ranges.length === 0) {
            continue
        }
        const lineArgs = ranges.map(([first, last]) => `--lines=${first}:${last}`)
        if (check) {
            const judged = spawnTool(bin, ['--dry-run', '-Werror', ...lineArgs, file], cwd)
            if (judged.error) {
                logError(`Failed to check: ${file}`)
                return null
            }
            if (judged.status !== 0) wouldRewrite.push(file)
            continue
        }
        const proc = spawnTool(bin, ['-i', ...lineArgs, file], cwd)
        if (proc.error || proc.status !== 0) {
            logError(`Failed to format: ${file}`)
        } else {
            log(`Formatted: ${file}`)
        }
    }
    return check ? wouldRewrite : true
}
