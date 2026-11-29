// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Lists the rows of `internal/backlog.md` that are still open, one row per line, for whoever has to read it.
 *
 * The backlog is one markdown table of 2379 lines and two and a third megabytes, appended to by a tool that
 * writes raw bytes, so this reads the bytes and drops NULs rather than trusting an editor's reader.
 *
 * Two things make the row shape unreliable, and both are read around rather than assumed away. A cell may
 * contain a `|` of its own, so counting pipes from the left lands on the wrong column and the status is found
 * by scanning the cells from the right for a word in the status vocabulary instead. And a row may have been
 * split across several lines by whatever wrote it, so a new row starts only at a line that opens with an id,
 * and following `|` lines are folded into the same row; the file itself says one row was cut into four pieces
 * (see `C-1124-6`).
 *
 * A row counts as open when its status is not `done`: `todo`, `open`, `doing`, `taken`, `blocked` and
 * `in_progress` all mean "not finished". `doing` is counted apart because it is somebody's current work, and
 * rows whose status could not be read are counted apart too rather than being called open.
 *
 * Usage:
 *   node scripts/backlog-open-rows.mjs             counts, status split, oldest ten, and the open rows without a reading
 *   node scripts/backlog-open-rows.mjs --tsv       one row per line: id, status, subject, updated, reading
 *   node scripts/backlog-open-rows.mjs --all        one line per open row, plain
 */

import fs from 'node:fs'
import path from 'node:path'

// The authoritative copy is the one the coordinator appends to, under another worktree; every other worktree
// holds a copy that falls behind. `--path` exists so both can be read with the same parser rather than with two.
const argv = process.argv.slice(2)
const pathFlag = argv.indexOf('--path')
const FILE = pathFlag === -1
    ? path.join(process.cwd(), 'internal', 'backlog.md')
    : path.resolve(argv[pathFlag + 1])
if (!fs.existsSync(FILE)) {
    console.error(`no such backlog file: ${FILE}`)
    process.exit(2)
}
const args = new Set(argv.filter((value, index) => argv[index - 1] !== '--path'))
const tsv = args.has('--tsv')
const all = args.has('--all')
const full = args.has('--full')
const VOCAB = ['done', 'todo', 'open', 'doing', 'taken', 'blocked', 'in_progress']

const text = fs.readFileSync(FILE).toString('utf8').split('\u0000').join('')
const lines = text.split('\n').map((line) => (line.endsWith('\r') ? line.slice(0, -1) : line))

const chunks = []
let current = null
for (const line of lines) {
    if (/^\|\s*[A-Za-z][A-Za-z0-9]*-[0-9]/.test(line)) {
        if (current !== null) chunks.push(current)
        current = line
    } else if (current !== null && line.trim().startsWith('|')) {
        current += ` ${line.trim()}`
    } else if (current !== null) {
        chunks.push(current)
        current = null
    }
}
if (current !== null) chunks.push(current)

const rows = chunks.map((chunk) => {
    const cells = chunk.trim().replace(/^\|/, '').replace(/\|$/, '').split('|')
    const id = cells[0].trim()
    // The content cell is the longest of the middle cells: a row may lack the lane column, and then a fixed
    // index lands on the status word instead of the content (several rows would read 	aken as their subject).
    const middle = cells.slice(1, Math.max(1, cells.length - 3)).map((cell) => cell.trim())
    const subject = middle.reduce((best, cell) => (cell.length > best.length ? cell : best), middle[0] ?? '')
    let status = ''
    let updated = ''
    for (let i = cells.length - 1; i >= 0; i -= 1) {
        const cell = cells[i].trim()
        const word = VOCAB.find((candidate) => cell === candidate || cell.startsWith(`${candidate}（`) || cell.startsWith(`${candidate}(`))
        if (word !== undefined) {
            status = word
            updated = (cells[i + 1] ?? '').trim()
            break
        }
    }
    const reading = /读数/.test(chunk) || /`/.test(subject) || /\bsha\b/i.test(chunk) || /[0-9a-f]{8,40}/i.test(subject)
    return { id, subject, status, updated, reading, chunk }
})

const open = rows.filter((row) => row.status !== '' && row.status !== 'done')
const doing = open.filter((row) => row.status === 'doing')
const unread = rows.filter((row) => row.status === '')
const withReading = open.filter((row) => row.reading)
const withoutReading = open.filter((row) => !row.reading)

const dayOf = (row) => {
    const m = /(\d{4})-(\d{2})-(\d{2})/.exec(row.updated)
    return m === null ? '99999999' : `${m[1]}${m[2]}${m[3]}`
}
const cut = (value, width) => (value.length <= width ? value : `${value.slice(0, width)}…`)
const statusCounts = new Map()
for (const row of open) statusCounts.set(row.status, (statusCounts.get(row.status) ?? 0) + 1)

if (tsv) {
    console.log(['id', 'status', 'subject', 'updated', 'reading'].join('\t'))
    for (const row of open) {
        console.log([row.id, row.status, (full ? row.chunk.replace(/^\|/, '').trim() : cut(row.subject, 80)).replace(/\t/g, ' ').replace(/\n/g, ' '), row.updated || '(none)', row.reading ? 'yes' : 'no'].join('\t'))
    }
} else if (all) {
    for (const row of open) console.log(`${row.id}\t${row.status}\t${cut(row.subject, 80)}`)
} else {
    const uniqueIds = new Set(rows.map((row) => row.id))
    console.log(`lines: ${lines.length}`)
    console.log(`rows: ${rows.length} (unique ids: ${uniqueIds.size})`)
    console.log(`open rows: ${open.length} (doing: ${doing.length})`)
    console.log(`rows whose status could not be read: ${unread.length}`)
    console.log(`open rows with a reading: ${withReading.length}`)
    console.log(`open rows without a reading: ${withoutReading.length}`)
    console.log('')
    console.log('by status:')
    for (const [status, count] of [...statusCounts.entries()].sort((a, b) => b[1] - a[1])) {
        console.log(`  ${String(count).padStart(5)}  ${status}`)
    }
    console.log('')
    console.log('oldest ten:')
    const oldest = [...open].sort((a, b) => dayOf(a).localeCompare(dayOf(b)))
    for (const row of oldest.slice(0, 10)) {
        console.log(`  ${row.updated || '(no date)'}  ${row.id}  ${cut(row.subject, 70)}`)
    }
}
