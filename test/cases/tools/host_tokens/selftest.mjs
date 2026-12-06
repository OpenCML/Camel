// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Runs the host token pool's own tests (`host-tokens.sh self-test`, i.e. internal/tools/token-pool/
// pool.test.mjs) and passes their output and exit code through. The tests bound their own length (30 s,
// whatever wait the environment names); the limit here is only a liveness bound: it says they hung.
import { spawnSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..', '..')
const r = spawnSync('bash', ['internal/tools/host-tokens.sh', 'self-test'], {
    cwd: ROOT,
    encoding: 'utf8',
    timeout: 90000,
})
process.stdout.write(r.stdout || '')
process.stderr.write(r.stderr || '')
if (r.status === null) process.stderr.write(`host-tokens self-test did not finish (${r.signal || r.error})\n`)
process.exit(r.status === null ? 1 : r.status)
