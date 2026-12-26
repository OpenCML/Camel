// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A self-test cut into sections: a block of it is written `if (want('name')) { ... }` at the start of a
 * line, `--sections a,b` runs those blocks, and naming none runs every section as a process of its own,
 * three at a time. A tool's self-test mostly waits for the processes it starts, and one section after
 * another takes longer than a caller waits for one self-test.
 *
 * The file ends each run with `<name>: N checks, M failed`, which is what the sum is read from.
 */
import fs from 'node:fs'
import { fileURLToPath } from 'node:url'
import { spawn } from '../../scripts/lib/child-process.mjs'

/** The answer to "is this section wanted here"; it does not return when the call named no section. */
export async function sectionsOf(name, url) {
    const self = fileURLToPath(url)
    const at = process.argv.indexOf('--sections')
    if (at >= 0) {
        const named = new Set((process.argv[at + 1] ?? '').split(',').filter(Boolean))
        if (named.size === 0) {
            console.error(`${name}: --sections needs the sections to run`)
            process.exit(2)
        }
        return (section) => named.has(section)
    }
    const left = [...new Set([...fs.readFileSync(self, 'utf8').matchAll(/^if \(want\('([a-z-]+)'\)\)/gm)].map((found) => found[1]))]
    const last = new RegExp(`^${name}: (\\d+) checks, (\\d+) failed$`, 'm')
    let count = 0
    let failed = 0
    const names = []
    const next = async () => {
        for (let section = left.shift(); section; section = left.shift()) {
            const out = await new Promise((resolve) => {
                const child = spawn(process.execPath, [self, '--sections', section], { stdio: ['ignore', 'pipe', 'inherit'], windowsHide: true })
                let text = ''
                child.stdout.on('data', (chunk) => (text += chunk))
                child.on('close', (code) => resolve({ code, text }))
            })
            process.stdout.write(`== ${section}\n${out.text}`)
            const said = last.exec(out.text)
            const red = [...out.text.matchAll(/^FAIL\s+(.*)$/gm)].map((found) => found[1].trim())
            names.push(...(red.length > 0 || out.code === 0 ? red : [`section ${section} ended with ${out.code}`]))
            count += Number(said?.[1] ?? 0)
            // A section that ended without its last line, or red without a red check, is a failure too.
            failed += said ? Number(said[2]) || Number(out.code !== 0) : 1
        }
    }
    await Promise.all([next(), next(), next()])
    // Beside the sum, so that a caller which keeps only the last lines still says what failed.
    if (names.length > 0) console.log(`failed: ${names.join(' | ')}`)
    console.log(`${name}: ${count} checks, ${failed} failed in all sections`)
    process.exit(failed === 0 ? 0 : 1)
}
