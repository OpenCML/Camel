#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Check every timed cell of a reading against the table's floors.
//
// A cell has to be long enough that the clock's own overhead is not what it measures: the peer
// clang column has to reach 1 ms, and every other timed cell -- the other peer columns and all four
// Lang back ends with and without `std::opt` -- has to reach 10 ms. This script reads the CSVs the
// pages carry, prints one line per cell with its value, its floor and whether it clears it, and
// exits non-zero when any cell is short. It reads no timings of its own: a cell it cannot find is
// reported as absent rather than assumed good.
//
//   node internal/reports/cc-prelim/tools/floor-check.mjs <csv> [<csv> ...]
//
// Two CSV shapes are understood, because the pages carry two:
//   a peer table    program / cpython_ms / node_ms / clang_ms / camel_nvm_ms  (one row per program)
//   a matrix table  id / backend / opt / median_exec_ms                       (one row per cell)
// A row may carry a size column; it is printed so two reads of one row are told apart.

import { readFileSync } from 'node:fs'
import { basename } from 'node:path'

const CLANG_FLOOR_MS = 1
const OTHER_FLOOR_MS = 10

function parseCsv(text) {
    const rows = []
    let row = []
    let cell = ''
    let quoted = false
    for (let index = 0; index < text.length; index += 1) {
        const ch = text[index]
        if (quoted) {
            if (ch === '"' && text[index + 1] === '"') { cell += '"'; index += 1 }
            else if (ch === '"') quoted = false
            else cell += ch
            continue
        }
        if (ch === '"') { quoted = true; continue }
        if (ch === ',') { row.push(cell); cell = ''; continue }
        if (ch === '\n') { row.push(cell); rows.push(row); row = []; cell = ''; continue }
        if (ch === '\r') continue
        cell += ch
    }
    if (cell !== '' || row.length > 0) { row.push(cell); rows.push(row) }
    return rows.filter((one) => one.some((value) => value.trim() !== ''))
}

const number = (value) => {
    const at = (value ?? '').trim()
    if (at === '') return null
    const parsed = Number(at)
    return Number.isFinite(parsed) ? parsed : null
}

const checks = []
const absent = []

function push(where, row, column, value, floor) {
    if (value === null) { absent.push(`${where} ${row} / ${column}: the cell is empty`); return }
    checks.push({ where, row, column, value, floor, ok: value >= floor })
}

for (const file of process.argv.slice(2)) {
    const rows = parseCsv(readFileSync(file, 'utf8'))
    if (rows.length < 2) { absent.push(`${basename(file)}: no data rows`); continue }
    const header = rows[0].map((cell) => cell.trim())
    const at = (name) => header.indexOf(name)
    const name = basename(file)

    if (at('program') >= 0) {
        const sizeAt = at('size')
        for (const cells of rows.slice(1)) {
            const program = cells[at('program')].trim()
            const size = sizeAt >= 0 ? cells[sizeAt].trim() : ''
            const where = size ? `${name}` : name
            const label = size ? `${program} ${size}` : program
            for (const column of header) {
                if (!column.endsWith('_ms')) continue
                // the Camel half of a peer table comes from --camel-csv and is not this script's subject
                if (column === 'camel_nvm_ms') continue
                const floor = column === 'clang_ms' ? CLANG_FLOOR_MS : OTHER_FLOOR_MS
                push(where, label, column, number(cells[at(column)]), floor)
            }
        }
        continue
    }

    if (at('median_exec_ms') >= 0) {
        const optAt = at('opt')
        const backendAt = at('backend')
        const idAt = at('id')
        for (const cells of rows.slice(1)) {
            const id = cells[idAt].trim()
            const backend = cells[backendAt].trim()
            const opt = optAt >= 0 ? cells[optAt].trim() : ''
            const label = `${id} ${backend} opt${opt}`
            push(name, label, 'median_exec_ms', number(cells[at('median_exec_ms')]), OTHER_FLOOR_MS)
        }
        continue
    }

    absent.push(`${name}: neither a peer table nor a matrix table (no program or median_exec_ms column)`)
}

const width = checks.reduce((best, one) => Math.max(best, `${one.where} ${one.row} ${one.column}`.length), 0)
for (const one of checks) {
    const label = `${one.where} ${one.row} ${one.column}`.padEnd(width)
    const verdict = one.ok
        ? (one.value < OTHER_FLOOR_MS ? 'clears the 1 ms clang floor, below the 10 ms line' : 'clears')
        : 'SHORT'
    process.stdout.write(`${label}  ${String(one.value).padStart(10)} ms  floor ${String(one.floor).padStart(2)} ms  ${verdict}\n`)
}
for (const line of absent) process.stdout.write(`absent: ${line}\n`)

const short = checks.filter((one) => !one.ok)
process.stdout.write(`\n${checks.length} cell(s) checked, ${short.length} short, ${absent.length} absent\n`)
if (short.length > 0) {
    process.stdout.write(`the floors are: peer clang ${CLANG_FLOOR_MS} ms, every other timed cell ${OTHER_FLOOR_MS} ms\n`)
    process.exit(1)
}