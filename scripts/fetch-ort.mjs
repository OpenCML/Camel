// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `npm run fetch-ort`: download the pinned ONNX Runtime library so `npm run build` bundles it.
 *
 * `onnx::run` opens the runtime when it executes (src/stdlib/onnx/ort_library.h); nothing links
 * it. A build without it succeeds and `run` answers its error value. This script is how a machine
 * that wants `run` to work gets the one library: it downloads the file the pin
 * (scripts/ort-release.json) names, refuses it unless its SHA-256 equals the pinned one, and
 * extracts the single shared library into `.cache/onnxruntime/`. `collect-out` copies it from
 * there into `out/<tag>/lib`. Nothing else in the build downloads anything.
 */
import crypto from 'crypto'
import fs from 'fs'
import path from 'path'
import zlib from 'zlib'
import { fileURLToPath } from 'url'
import { BASEDIR } from './common.js'
import { ORT_PIN, PLATFORM_ENTRY, PLATFORM_KEY, fetchedLibraryPath } from './ort-release.mjs'

/** The bytes of one member of a zip archive (a wheel is one); stored and deflated members only. */
export function readZipMember(zip, memberName) {
    let eocd = -1
    for (let i = zip.length - 22; i >= Math.max(0, zip.length - 22 - 65535); i--) {
        if (zip.readUInt32LE(i) === 0x06054b50) {
            eocd = i
            break
        }
    }
    if (eocd < 0) throw new Error('not a zip archive: no end-of-central-directory record')
    const count = zip.readUInt16LE(eocd + 10)
    let at = zip.readUInt32LE(eocd + 16)
    for (let n = 0; n < count; n++) {
        if (zip.readUInt32LE(at) !== 0x02014b50) throw new Error('corrupt zip central directory')
        const method = zip.readUInt16LE(at + 10)
        const compressed = zip.readUInt32LE(at + 20)
        const nameLen = zip.readUInt16LE(at + 28)
        const extraLen = zip.readUInt16LE(at + 30)
        const commentLen = zip.readUInt16LE(at + 32)
        const localAt = zip.readUInt32LE(at + 42)
        const name = zip.toString('utf8', at + 46, at + 46 + nameLen)
        if (name === memberName) {
            const dataAt = localAt + 30 + zip.readUInt16LE(localAt + 26) + zip.readUInt16LE(localAt + 28)
            const raw = zip.subarray(dataAt, dataAt + compressed)
            if (method === 0) return raw
            if (method === 8) return zlib.inflateRawSync(raw)
            throw new Error(`zip member ${name} uses compression method ${method}`)
        }
        at += 46 + nameLen + extraLen + commentLen
    }
    throw new Error(`${memberName} is not in the archive`)
}

/** How long one download may take, and how many tries a run makes before it gives up. A download
 * with no limit hung a build for more than ten minutes on a stalled connection; the archive is tens
 * of megabytes, so five minutes is slow but alive, and anything longer is a stall. */
const ATTEMPT_SECONDS = 300
const ATTEMPTS = 3

/** The archive: the file `--archive <path>` names (an archive already downloaded elsewhere, still
 * checked against the pin by the caller), or a download with a time limit per try and a pause that
 * grows between tries. Every failure names the URL and the way around it; nothing falls back to a
 * file whose hash has not been checked. */
async function obtainArchive(args) {
    const at = args.indexOf('--archive')
    if (at >= 0) {
        const file = args[at + 1]
        if (!file) {
            console.error('fetch-ort: --archive needs the path of the downloaded archive')
            process.exit(1)
        }
        console.log(`fetch-ort: reading ONNX Runtime ${ORT_PIN.version} for ${PLATFORM_KEY} from ${file}`)
        return fs.readFileSync(file)
    }
    let last = ''
    for (let attempt = 1; attempt <= ATTEMPTS; attempt++) {
        console.log(`fetch-ort: downloading ONNX Runtime ${ORT_PIN.version} for ${PLATFORM_KEY} (try ${attempt} of ${ATTEMPTS})`)
        try {
            const response = await fetch(PLATFORM_ENTRY.url, { signal: AbortSignal.timeout(ATTEMPT_SECONDS * 1000) })
            if (!response.ok) throw new Error(`answered ${response.status}`)
            return Buffer.from(await response.arrayBuffer())
        } catch (error) {
            last = error.name === 'TimeoutError' ? `no complete answer within ${ATTEMPT_SECONDS} s` : error.message
            console.error(`fetch-ort: try ${attempt}: ${last}`)
            if (attempt < ATTEMPTS) await new Promise((done) => setTimeout(done, 5000 * attempt))
        }
    }
    console.error(`fetch-ort: ${PLATFORM_ENTRY.url} could not be downloaded in ${ATTEMPTS} tries (${last}). ` +
        'Download it another way and run `npm run fetch-ort -- --archive <file>`; the file is checked against the pinned SHA-256 the same way.')
    process.exit(1)
}

async function main() {
    if (PLATFORM_ENTRY === undefined) {
        console.error(`fetch-ort: no ONNX Runtime is pinned for ${PLATFORM_KEY}; \`run\` answers its error value there.`)
        process.exit(1)
    }
    const destination = fetchedLibraryPath(BASEDIR)
    if (fs.existsSync(destination)) {
        console.log(`fetch-ort: ONNX Runtime ${ORT_PIN.version} is already at ${destination}`)
        return
    }
    const archive = await obtainArchive(process.argv.slice(2))
    const actual = crypto.createHash('sha256').update(archive).digest('hex')
    if (actual !== PLATFORM_ENTRY.sha256) {
        console.error(`fetch-ort: SHA-256 mismatch: expected ${PLATFORM_ENTRY.sha256}, got ${actual}; nothing was installed`)
        process.exit(1)
    }
    const library = readZipMember(archive, PLATFORM_ENTRY.member)
    fs.mkdirSync(path.dirname(destination), { recursive: true })
    const partial = `${destination}.partial`
    fs.writeFileSync(partial, library, { mode: 0o755 })
    fs.renameSync(partial, destination)
    console.log(`fetch-ort: wrote ${destination} (${library.length} bytes)`)
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
    await main()
}
