// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The hook git runs is a delegation and nothing else.
//
// `.husky/pre-push` is the file git executes, and `scripts/hooks/pre-push` is the one place the rule
// is written. The two were two homes for one chain: the wrapper read the refs off stdin, piped them
// into the script, and then ran two checks of its own, so a change written in the script and a change
// written in the wrapper could not be told apart by reading either file -- and a rule that looked
// installed was installed in one of two places. This check keeps them from drifting apart again: the
// wrapper has to be exactly the line that hands git's arguments and stdin to the script, and every
// other tracked hook under `.husky` has to be a single command naming a file that exists.
//
// It reads no git history: what the wrapper says is the whole of its body, and the file it names is
// the tree's own.
//
//   node scripts/check-hook-delegation.mjs            read the tree this script is in
//   node scripts/check-hook-delegation.mjs --json     the same answer as JSON, for a tool
//
// Exit 0 when every hook is a delegation, 1 when one is not (each finding names the file and what it
// holds instead), 2 when a file could not be read at all -- an unread one is not a passing one.

import fs from 'node:fs'
import path from 'node:path'
import { parseOptions } from './lib/args.mjs'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const ROOT = path.resolve(HERE, '..')
const HOOKS = path.join(ROOT, '.husky')

/** What a hook that hands its work to one script looks like: `exec sh <path> "$@"`, one line. */
const DELEGATION = /^exec sh (\S+) "\$@"$/

/** Every tracked file of `.husky` except the runner directory husky generates itself. */
function hookFiles() {
    if (!fs.existsSync(HOOKS)) return { problem: `${path.relative(ROOT, HOOKS)} is missing`, files: [] }
    const files = []
    for (const entry of fs.readdirSync(HOOKS, { withFileTypes: true })) {
        if (entry.name === '_') continue
        if (!entry.isFile()) continue
        files.push(entry.name)
    }
    return { problem: '', files: files.sort() }
}

function main() {
    const cli = parseOptions(process.argv.slice(2), {
        label: 'check-hook-delegation',
        usage: 'node scripts/check-hook-delegation.mjs [--json]',
        options: [{ name: '--json' }],
    })
    const json = cli.has('--json')
    const found = hookFiles()
    if (found.problem) {
        console.error(`hook-delegation: ${found.problem}`)
        return 2
    }
    const findings = []
    const report = []
    for (const name of found.files) {
        const file = path.join(HOOKS, name)
        let text
        try {
            text = fs.readFileSync(file, 'utf8')
        } catch (error) {
            console.error(`hook-delegation: ${path.relative(ROOT, file)} cannot be read: ${error.message}`)
            return 2
        }
        const body = text.split(/\r?\n/).map((line) => line.trim()).filter((line) => line !== '')
        // `pre-push` is the one hook with a script of its own to hand to. It gets the exact line, so a
        // second copy of the rule cannot grow back beside it.
        if (name === 'pre-push') {
            const line = body.join('\n')
            const match = DELEGATION.exec(line)
            if (body.length !== 1 || !match) {
                findings.push(
                    `${path.relative(ROOT, file)}: git runs this hook, and it is not one delegation line ` +
                        `(found ${body.length} line(s); the body must be exactly 'exec sh scripts/hooks/pre-push "$@"')`,
                )
                report.push({ hook: name, ok: false, lines: body.length })
                continue
            }
            const target = path.join(ROOT, match[1])
            if (!fs.existsSync(target)) {
                findings.push(`${path.relative(ROOT, file)}: it hands the push to ${match[1]}, which is not in this tree`)
                report.push({ hook: name, ok: false, target: match[1] })
                continue
            }
            report.push({ hook: name, ok: true, target: match[1] })
            continue
        }
        // Any other hook is a single command whose last word names a file in this tree: a hook that
        // grows a body again is the drift this check exists to stop.
        const words = body.length === 1 ? body[0].split(/\s+/) : []
        const named = words.length > 1 ? words[words.length - 1] : ''
        if (body.length !== 1 || !named || !fs.existsSync(path.join(ROOT, named))) {
            findings.push(
                `${path.relative(ROOT, file)}: git runs this hook, and it is not one command naming a file in this tree ` +
                    `(found ${body.length} line(s): ${body.slice(0, 3).join(' | ') || 'nothing'})`,
            )
            report.push({ hook: name, ok: false, lines: body.length })
            continue
        }
        report.push({ hook: name, ok: true, target: named })
    }
    if (json) {
        console.log(JSON.stringify({ hooks: report, findings }, null, 2))
    } else if (findings.length === 0) {
        console.log(`hook-delegation: ${report.length} hook(s) delegate, one line each (${report.map((one) => one.hook).join(', ')})`)
    } else {
        for (const finding of findings) console.log(finding)
        console.log(`hook-delegation: ${findings.length} hook(s) are not a delegation`)
    }
    return findings.length === 0 ? 0 : 1
}

process.exitCode = main()