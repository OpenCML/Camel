// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import fs from 'fs'

function stripComment(line) {
    let inString = false
    let quote = ''
    for (let i = 0; i < line.length; i++) {
        const ch = line[i]
        if (inString) {
            if (ch === '\\') {
                i++
                continue
            }
            if (ch === quote) {
                inString = false
                quote = ''
            }
            continue
        }
        if (ch === '"' || ch === "'") {
            inString = true
            quote = ch
            continue
        }
        if (ch === '#') {
            return line.slice(0, i)
        }
    }
    return line
}

function splitTopLevel(value, delimiter = ',', where = '') {
    const parts = []
    let current = ''
    let depth = 0
    let inString = false
    let quote = ''
    for (let i = 0; i < value.length; i++) {
        const ch = value[i]
        if (inString) {
            current += ch
            if (ch === '\\') {
                i++
                if (i < value.length) current += value[i]
                continue
            }
            if (ch === quote) {
                inString = false
                quote = ''
            }
            continue
        }
        if (ch === '"' || ch === "'") {
            inString = true
            quote = ch
            current += ch
            continue
        }
        if (ch === '[') depth++
        if (ch === ']') depth--
        if (ch === delimiter && depth === 0) {
            // An empty slot between separators is not a value the plan wrote: it is a place the
            // text leaves blank, and dropping it changed the command line the entry ran while the
            // text still showed the separator -- the entry ran, and nothing said the two differed.
            // Name where it is instead of guessing what was meant.
            if (current.trim().length === 0) {
                throw new Error(`empty array element${where ? ` at ${where}` : ''}`)
            }
            parts.push(current.trim())
            current = ''
            continue
        }
        current += ch
    }
    if (current.trim().length > 0) parts.push(current.trim())
    return parts
}

// The escapes of a basic string. They are decoded in one pass, left to right: replacing them one
// sequence at a time consumed the wrong one, because the pass for `\n` ran before the pass for
// `\\`, so `"\\n"` -- an escaped backslash and an `n`, which TOML reads as the two characters the
// script then sees as its own `\n` escape -- came out as a backslash and a real line end, i.e. as
// a line continuation in the script the plan builds.
const BASIC_STRING_ESCAPES = { n: '\n', r: '\r', t: '\t', '"': '"', '\\': '\\' }

function parseString(raw) {
    if (raw.length < 2) {
        throw new Error(`invalid string literal: ${raw}`)
    }
    const quote = raw[0]
    const body = raw.slice(1, -1)
    if (quote === "'") {
        return body
    }
    return body.replace(/\\(.)/g, (whole, ch) => BASIC_STRING_ESCAPES[ch] ?? whole)
}

function parseValue(raw, where = '') {
    const value = raw.trim()
    if (value.startsWith('"') || value.startsWith("'")) {
        return parseString(value)
    }
    if (value.startsWith('[') && value.endsWith(']')) {
        const inner = value.slice(1, -1).trim()
        if (!inner) return []
        return splitTopLevel(inner, ',', where).map((part) => parseValue(part, where))
    }
    if (value.startsWith('{') && value.endsWith('}')) {
        // An inline table. It exists here for one field: a `known_fail_ends_when` that says what
        // ends the mark has to be something a run can evaluate, and `{ prints = "the line" }` /
        // `{ passes = "the case" }` are the two shapes. A key repeated inside one table is refused
        // rather than last-one-wins, for the same reason a repeated key in a table is.
        const inner = value.slice(1, -1).trim()
        const table = {}
        if (!inner) return table
        for (const part of splitTopLevel(inner, ',', where)) {
            const separator = part.indexOf('=')
            if (separator < 0) throw new Error(`unsupported TOML inline table entry: ${part.trim()}`)
            const key = part.slice(0, separator).trim().replace(/^["']|["']$/g, '')
            if (Object.prototype.hasOwnProperty.call(table, key)) {
                throw new Error(`duplicate key '${key}' in an inline table`)
            }
            table[key] = parseValue(part.slice(separator + 1))
        }
        return table
    }
    if (value === 'true') return true
    if (value === 'false') return false
    if (/^[+-]?\d+$/.test(value)) return Number.parseInt(value, 10)
    if (/^[+-]?\d+\.\d+$/.test(value)) return Number.parseFloat(value)
    throw new Error(`unsupported TOML value: ${value}`)
}

function parseMultilineString(lines, startIndex, firstValue) {
    const delimiter = firstValue.slice(0, 3)
    let rest = firstValue.slice(3)
    const chunks = []
    while (true) {
        const end = rest.indexOf(delimiter)
        if (end >= 0) {
            chunks.push(rest.slice(0, end))
            return {
                value: chunks.join('\n'),
                nextIndex: startIndex,
            }
        }
        chunks.push(rest)
        startIndex++
        if (startIndex >= lines.length) {
            throw new Error('unterminated multiline string')
        }
        rest = lines[startIndex]
    }
}

export function parseTomlString(content, file = '') {
    const doc = {}
    let current = doc
    const lines = content.split(/\r?\n/)
    for (let i = 0; i < lines.length; i++) {
        const rawLine = lines[i]
        const line = stripComment(rawLine).trim()
        if (!line) continue
        const arrayTable = line.match(/^\[\[(.+)\]\]$/)
        if (arrayTable) {
            const key = arrayTable[1].trim()
            if (!Array.isArray(doc[key])) {
                doc[key] = []
            }
            const entry = {}
            doc[key].push(entry)
            current = entry
            continue
        }
        const table = line.match(/^\[([A-Za-z0-9_-]+)\]$/)
        if (table) {
            current = doc[table[1]] = doc[table[1]] || {}
            continue
        }
        const match = line.match(/^([A-Za-z0-9_.-]+)\s*=\s*(.*)$/)
        if (!match) {
            throw new Error(`unsupported TOML line: ${rawLine}`)
        }
        const [, key, value] = match
        // A repeated key in one table is not TOML, and silently keeping the last value makes a
        // plan say one thing in its comment and another to the runner (a second timeout_ms
        // hid behind a raised one). Name the file and line instead.
        if (Object.hasOwn(current, key)) {
            throw new Error(`duplicate key '${key}' (line ${i + 1})`)
        }
        const trimmedValue = value.trim()
        if (trimmedValue.startsWith('"""') || trimmedValue.startsWith("'''")) {
            const parsed = parseMultilineString(lines, i, trimmedValue)
            current[key] = parsed.value
            i = parsed.nextIndex
        } else {
            current[key] = parseValue(value, file ? `${file}:${i + 1}` : `line ${i + 1}`)
        }
    }
    return doc
}

export function parseTomlFile(filePath) {
    return parseTomlString(fs.readFileSync(filePath, 'utf8'), filePath)
}
