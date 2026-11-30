// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A plan file as text, cut at its entries.
//
// Moving a test entry from one plan to another is proved byte for byte, so the cut has to be the
// same everywhere it is made: the move check reads the two trees with it, and so does any script
// that moves entries. An entry is the `[[tests]]` header and every line up to the next table
// header, without the blank and comment lines that trail it (those belong to what follows). A
// header inside a multi-line string is not a header.

const HEADER = /^\[\[?[A-Za-z_][A-Za-z0-9_.-]*\]\]?[ \t]*(#.*)?$/

/**
 * The lines of a plan file, each with whether it starts outside a multi-line string.
 * `"""` and `'''` toggle the state; an even number of them on a line leaves it as it was.
 */
function scan(lines) {
    const outside = []
    let state = null
    for (const line of lines) {
        outside.push(state === null)
        for (const quote of ['"""', "'''"]) {
            const count = line.split(quote).length - 1
            if (count % 2 === 1) state = state === null ? quote : state === quote ? null : state
        }
    }
    return outside
}

/**
 * Cuts a plan file into its top part (before the first table), its tables, and its entries.
 * Every entry carries `start`/`end` (line indexes, end exclusive), its `text` (lines joined with
 * `\n`, no trailing newline) and its `name`.
 */
export function cutPlanText(text) {
    const lines = text.split('\n')
    const outside = scan(lines)
    const headers = []
    for (let i = 0; i < lines.length; i += 1) {
        if (outside[i] && HEADER.test(lines[i])) headers.push(i)
    }
    const entries = []
    for (let h = 0; h < headers.length; h += 1) {
        const start = headers[h]
        if (!/^\[\[tests\]\]/.test(lines[start])) continue
        let end = h + 1 < headers.length ? headers[h + 1] : lines.length
        while (end > start + 1 && (lines[end - 1].trim() === '' || (outside[end - 1] && /^[ \t]*#/.test(lines[end - 1])))) end -= 1
        const body = lines.slice(start, end)
        const nameLine = body.find((line) => /^name[ \t]*=/.test(line))
        const name = nameLine ? nameLine.replace(/^name[ \t]*=[ \t]*"/, '').replace(/"[ \t]*(#.*)?$/, '') : null
        entries.push({ start, end, text: body.join('\n'), name })
    }
    return { lines, outside, headers, entries }
}
