// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Run a child that creates one temporary directory through `temp-dir.mjs` and ends the way a failing
 * test ends, then report whether the directory is gone. Shared by the tool tests that need a
 * failure-path self-check for the temporary-directory contract.
 */
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath, pathToFileURL } from 'node:url'
import { spawnSync } from './child-process.mjs'

const helperUrl = pathToFileURL(path.join(path.dirname(fileURLToPath(import.meta.url)), 'temp-dir.mjs')).href

/**
 * @param {{ fail?: 'throw' | number, keepEnv?: boolean, keepCall?: boolean }} options
 *   `fail: 'throw'` (default) lets an uncaught error end the child; a number is passed to
 *   `process.exit`. `keepEnv` sets `CAMEL_KEEP_TMP=1`; `keepCall` passes `{ keep: true }`.
 * @returns {{ status: number, dir: string, removed: boolean, kept: boolean, out: string }}
 */
export function tempDirExitProbe(options = {}) {
    const { fail = 'throw', keepEnv = false, keepCall = false } = options
    const ending = fail === 'throw' ? "throw new Error('temp-dir probe failure')" : `process.exit(${Number(fail)})`
    const code = `
import { tempDir } from ${JSON.stringify(helperUrl)}
const dir = tempDir('temp-dir-probe-', { keep: ${keepCall ? 'true' : 'false'} })
process.stdout.write(dir)
${ending}
`
    const env = { ...process.env, CAMEL_KEEP_TMP: keepEnv ? '1' : '' }
    const run = spawnSync(process.execPath, ['--input-type=module', '-e', code], {
        cwd: process.cwd(),
        env,
        encoding: 'utf8',
    })
    const dir = String(run.stdout ?? '').trim()
    return {
        status: run.status ?? -1,
        dir,
        removed: dir !== '' && !fs.existsSync(dir),
        kept: dir !== '' && fs.existsSync(dir),
        out: `${run.stdout ?? ''}${run.stderr ?? ''}`,
    }
}