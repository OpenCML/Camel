// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Month archives for local logs, with the failures that made the safety rules necessary.
 *
 * A batch gets a new name (time plus a random suffix) and never overwrites an existing package:
 * a failed batch is rerun under a new name, never under the old one. The package is written to a
 * `.partial-<pid>` file, its entries, sizes and SHA-256 are read back, every entry is extracted
 * into a scratch directory and compared with the original, and only then is the final name given
 * to it. The final file is reopened and its list is compared again. The original files are removed
 * only after all of that, and never by a pass that is report-only.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import zlib from 'node:zlib'
import { createHash, randomUUID } from 'node:crypto'
import { spawnSync } from '../../scripts/lib/child-process.mjs'

const EXTENSIONS = new Set(['.log', '.txt', '.jsonl', '.tar'])
const BLOCK = 512
const sha256 = (buffer) => createHash('sha256').update(buffer).digest('hex')

function octal(buffer, offset, length, value) {
    const text = value.toString(8).padStart(length - 1, '0')
    if (text.length > length - 1) throw new Error(`value ${value} does not fit a tar field`)
    buffer.write(`${text}\0`, offset, length, 'ascii')
}

export function makeTar(entries) {
    const blocks = []
    for (const entry of entries) {
        const name = Buffer.from(entry.name, 'utf8')
        if (name.length > 100) throw new Error(`archive entry name is longer than 100 bytes: ${entry.name}`)
        const header = Buffer.alloc(BLOCK)
        name.copy(header, 0, 0, name.length)
        octal(header, 100, 8, 0o644)
        octal(header, 108, 8, 0)
        octal(header, 116, 8, 0)
        octal(header, 124, 12, entry.data.length)
        octal(header, 136, 12, 0)
        header.fill(0x20, 148, 156)
        header.write('0', 156, 1, 'ascii')
        header.write('ustar\0', 257, 6, 'ascii')
        header.write('00', 263, 2, 'ascii')
        let sum = 0
        for (const byte of header) sum += byte
        header.write(`${sum.toString(8).padStart(6, '0')}\0 `, 148, 8, 'ascii')
        blocks.push(header)
        if (entry.data.length > 0) blocks.push(entry.data)
        const pad = (BLOCK - (entry.data.length % BLOCK)) % BLOCK
        if (pad > 0) blocks.push(Buffer.alloc(pad))
    }
    blocks.push(Buffer.alloc(BLOCK * 2))
    return Buffer.concat(blocks)
}

export function readTar(buffer) {
    if (!Buffer.isBuffer(buffer) || buffer.length < BLOCK * 2) throw new Error('archive is too short to hold a tar table')
    const entries = []
    let offset = 0
    while (offset + BLOCK <= buffer.length) {
        const header = buffer.subarray(offset, offset + BLOCK)
        if (header.every((byte) => byte === 0)) break
        const name = header.subarray(0, 100).toString('utf8').replace(/\0.*$/, '')
        if (!name) throw new Error(`empty tar entry name at ${offset}`)
        const size = Number.parseInt(header.subarray(124, 136).toString('ascii').replace(/\0.*$/, '').trim() || '0', 8)
        if (!Number.isFinite(size) || size < 0) throw new Error(`bad tar size for ${name}`)
        const stored = Number.parseInt(header.subarray(148, 156).toString('ascii').replace(/\0.*$/, '').trim() || '0', 8)
        let sum = 0
        for (let i = 0; i < BLOCK; i++) sum += i >= 148 && i < 156 ? 0x20 : header[i]
        if (stored !== sum) throw new Error(`tar checksum mismatch for ${name}`)
        const type = String.fromCharCode(header[156] || 0x30)
        if (type !== '0' && type !== '\0') throw new Error(`tar entry ${name} is not a regular file`)
        offset += BLOCK
        if (offset + size > buffer.length) throw new Error(`tar entry ${name} is truncated`)
        entries.push({ name, data: Buffer.from(buffer.subarray(offset, offset + size)) })
        offset += Math.ceil(size / BLOCK) * BLOCK
    }
    return entries
}

export function uniqueArchiveName(dir, now = new Date()) {
    const stamp = now.toISOString().replace(/[-:]/g, '').replace(/\.\d+Z$/, 'Z').replace('T', '-')
    for (;;) {
        const name = `temp-${stamp}-${randomUUID().slice(0, 8)}.tar.gz`
        if (!fs.existsSync(path.join(dir, name)) && !fs.existsSync(path.join(dir, `${name}.list.txt`))) return name
    }
}

export function verifyArchive(file, expected, options = {}) {
    const raw = fs.readFileSync(file)
    const entries = readTar(zlib.gunzipSync(raw))
    const names = entries.map((one) => one.name).sort()
    const wanted = expected.map((one) => one.name).sort()
    if (JSON.stringify(names) !== JSON.stringify(wanted)) {
        throw new Error(`archive entries differ: got ${names.join(', ')}; expected ${wanted.join(', ')}`)
    }
    const byName = new Map(entries.map((one) => [one.name, one.data]))
    for (const one of expected) {
        const data = byName.get(one.name)
        if (one.size !== undefined && data.length !== one.size) throw new Error(`size differs for ${one.name}`)
        if (one.sha256 !== undefined && sha256(data) !== one.sha256) throw new Error(`hash differs for ${one.name}`)
    }
    if (options.extract) {
        const dir = fs.mkdtempSync(path.join(options.extractBase ?? os.tmpdir(), 'camel-archive-extract-'))
        try {
            for (const one of expected) {
                const target = path.join(dir, one.name)
                fs.writeFileSync(target, byName.get(one.name))
                if (sha256(fs.readFileSync(target)) !== one.sha256) throw new Error(`extracted copy differs for ${one.name}`)
            }
        } finally {
            fs.rmSync(dir, { recursive: true, force: true })
        }
    }
    return entries
}

export function archiveOldLogs({ root, policy, apply = false, now = Date.now(), trigger = 'manual', logFile, pack = (entries) => zlib.gzipSync(makeTar(entries), { level: 9 }) }) {
    const idleMs = (policy.logIdleHours ?? 24) * 60 * 60_000
    const batchBytes = policy.batchBytes ?? 2 * 1024 * 1024 * 1024
    const skipped = []
    const files = []
    for (const entry of fs.readdirSync(root, { withFileTypes: true })) {
        if (!entry.isFile() || !EXTENSIONS.has(path.extname(entry.name))) continue
        const file = path.join(root, entry.name)
        let stat
        try {
            stat = fs.statSync(file)
        } catch {
            skipped.push({ name: entry.name, why: 'unreadable' })
            continue
        }
        if (now - stat.mtimeMs < idleMs) continue
        if (Buffer.byteLength(entry.name, 'utf8') > 100) {
            skipped.push({ name: entry.name, why: 'name longer than a tar entry' })
            continue
        }
        files.push({ name: entry.name, file, size: stat.size })
    }
    files.sort((a, b) => b.size - a.size)
    const selected = []
    let total = 0
    for (const one of files) {
        if (selected.length > 0 && total + one.size > batchBytes) break
        selected.push(one)
        total += one.size
    }
    if (selected.length === 0) return { archives: [], skipped, candidates: files.length }
    if (!apply) return { archives: [], planned: selected.map((one) => one.name), bytes: total, skipped, candidates: files.length }
    const month = new Date(now).toISOString().slice(0, 7)
    const dir = path.join(root, 'archive', month)
    fs.mkdirSync(dir, { recursive: true })
    const name = uniqueArchiveName(dir, new Date(now))
    const finalFile = path.join(dir, name)
    const partial = `${finalFile}.partial-${process.pid}`
    if (fs.existsSync(finalFile)) throw new Error(`refusing to overwrite ${finalFile}`)
    const entries = selected.map((one) => ({ name: one.name, data: fs.readFileSync(one.file) }))
    const packed = pack(entries)
    fs.writeFileSync(partial, packed)
    try {
        const expected = entries.map((one) => ({ name: one.name, size: one.data.length, sha256: sha256(one.data) }))
        verifyArchive(partial, expected, { extract: true })
        if (fs.existsSync(finalFile)) throw new Error(`refusing to overwrite ${finalFile}`)
        fs.renameSync(partial, finalFile)
        verifyArchive(finalFile, expected, { extract: true })
        fs.writeFileSync(`${finalFile}.list.txt`, `${entries.map((one) => one.name).join('\n')}\n`)
        for (const one of selected) fs.rmSync(one.file, { force: true })
        const line = {
            time: new Date(now).toISOString(),
            kind: 'archive',
            trigger,
            mode: 'apply',
            archive: name,
            fileCount: selected.length,
            bytes: total,
            compressedBytes: fs.statSync(finalFile).size,
            deleted: { count: selected.length, bytes: total },
            skipped: { count: skipped.length, reasons: skipped.slice(0, 20) },
        }
        if (logFile) {
            fs.mkdirSync(path.dirname(logFile), { recursive: true })
            fs.appendFileSync(logFile, `${JSON.stringify(line)}\n`)
        }
        return { archives: [{ name, finalFile, fileCount: selected.length, bytes: total, compressedBytes: line.compressedBytes }], deleted: selected.length, skipped, candidates: files.length, line }
    } catch (error) {
        try {
            fs.rmSync(partial, { force: true })
        } catch {
            // A failed batch keeps its originals; the name it used is never reused.
        }
        throw error
    }
}

function referenceInRepo(repo, name) {
    if (!repo || !fs.existsSync(repo)) return null
    const run = spawnSync('git', ['-C', repo, 'grep', '-l', '--fixed-strings', '--', name, 'internal', 'docs'], {
        encoding: 'utf8',
        timeout: 30_000,
        maxBuffer: 1 << 20,
    })
    if (run.status === 0) return true
    if (run.status === 1) return false
    return null
}

/**
 * Expired packages are a candidate, not a decision: a package younger than the retention, without
 * its list beside it, whose archive cannot be read back, or named by a card or page is kept. With
 * `apply` the remaining candidate loses its package and list; without it nothing is removed.
 */
export function expiredArchives({ root, policy, repo, now = Date.now(), apply = false }) {
    const days = policy.archiveRetentionDays ?? 90
    const archiveRoot = path.join(root, 'archive')
    const candidates = []
    const skipped = []
    if (!fs.existsSync(archiveRoot)) return { candidates, skipped, deleted: [] }
    for (const month of fs.readdirSync(archiveRoot, { withFileTypes: true })) {
        if (!month.isDirectory()) continue
        for (const name of fs.readdirSync(path.join(archiveRoot, month.name))) {
            if (!name.endsWith('.tar.gz')) continue
            const file = path.join(archiveRoot, month.name, name)
            const stat = fs.statSync(file)
            if (now - stat.mtimeMs < days * 24 * 60 * 60_000) continue
            const sidecar = `${file}.list.txt`
            if (!fs.existsSync(sidecar)) {
                skipped.push({ name, why: 'no list beside the package' })
                continue
            }
            try {
                const entries = readTar(zlib.gunzipSync(fs.readFileSync(file)))
                const listed = fs.readFileSync(sidecar, 'utf8').trim().split('\n').filter(Boolean).sort()
                if (JSON.stringify(entries.map((one) => one.name).sort()) !== JSON.stringify(listed)) {
                    skipped.push({ name, why: 'list differs from the package' })
                    continue
                }
            } catch (error) {
                skipped.push({ name, why: `unreadable: ${error.message}` })
                continue
            }
            const referenced = referenceInRepo(repo, name)
            if (referenced !== false) {
                skipped.push({ name, why: referenced === true ? 'named by a card or page' : 'reference check unreadable' })
                continue
            }
            candidates.push({ name, file, sidecar, bytes: stat.size })
        }
    }
    const deleted = []
    if (apply) {
        for (const one of candidates) {
            fs.rmSync(one.file, { force: true })
            fs.rmSync(one.sidecar, { force: true })
            deleted.push({ name: one.name, bytes: one.bytes })
        }
    }
    return { candidates, skipped, deleted }
}
