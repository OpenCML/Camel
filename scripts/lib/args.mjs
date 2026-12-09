// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The one place a check script reads its command line.
 *
 * A check does not take arguments the way a tool takes them: it takes a scope. `--before` and
 * `--after` name the two refs a comparison was made between, `--root` names the tree, `--range` names
 * the commits a walk reads -- and a script that ignores a token it does not know does not fail, it
 * reads a different scope and answers about it. That answer is green, and the caller reads it as the
 * answer to the command it wrote. The rule below is the whole reason this module exists: a token the
 * script did not declare is refused by name, with the script's own usage line, and the run ends with
 * exit 2 before any reading is printed.
 *
 * The declaration and the reading are the same list. A script writes what it accepts once --
 * `{ name: '--root', value: true }` -- and the walk below uses that list both to take the values and
 * to refuse everything else, so a script cannot accept a token its declaration does not name, and
 * cannot forget to refuse one it does not.
 *
 *   const cli = parseOptions(process.argv.slice(2), {
 *       label: 'check-moved-entries',
 *       usage: 'node scripts/check-moved-entries.mjs --before <ref> --after <ref> [--only-registration]',
 *       options: [
 *           { name: '--before', value: true },
 *           { name: '--after', value: true },
 *           { name: '--only-registration' },
 *       ],
 *   })
 *   const before = cli.value('--before')
 *
 * What is NOT here, on purpose: which options are required, and what a script says when one is
 * missing. Those sentences are readings a person quotes ("--root <dir> is required …"), they differ
 * from script to script, and moving them here would put words in a shared file that only one script
 * uses.
 */

/** `unknown option: <token>`, the usage line, and exit 2. */
function refuse(label, usage, token, why) {
    process.stderr.write(`${label}: ${why ?? `unknown option: ${token}`}\n`)
    process.stderr.write(`usage: ${usage}\n`)
    process.exit(2)
}

/**
 * The values and flags a command line gives, from the list of what the script accepts.
 *
 * `options` is `[{ name, value }]`, `value: true` for a token that takes the word after it. The
 * answer is `{ has(name), value(name, fallback), values(name) }`; `values` is the list of every
 * occurrence, for the flags that repeat.
 */
export function parseOptions(argv, { label, usage, options, allowPositional = false }) {
    const declared = new Map(options.map((one) => [one.name, one]))
    const values = new Map()
    const rest = []
    for (let at = 0; at < argv.length; ++at) {
        const token = argv[at]
        const option = declared.get(token)
        if (!option) {
            // A positional word is refused the same way: a check takes a scope by name, and a bare
            // word is a scope nobody declared. A script that does take words says so.
            if (allowPositional && !token.startsWith('-')) {
                rest.push(token)
                continue
            }
            refuse(label, usage, token)
        }
        if (!option.value) {
            values.set(token, true)
            continue
        }
        const next = argv[at + 1]
        if (next === undefined || next.startsWith('-')) {
            refuse(label, usage, token, `${token} wants a value, and got ${next === undefined ? 'nothing' : `'${next}'`}`)
        }
        if (!values.has(token)) values.set(token, [])
        values.get(token).push(next)
        at += 1
    }
    return {
        has: (name) => values.has(name),
        values: (name) => (Array.isArray(values.get(name)) ? values.get(name) : []),
        value: (name, fallback = '') => {
            const taken = values.get(name)
            if (taken === undefined) return fallback
            return Array.isArray(taken) ? taken[taken.length - 1] : fallback
        },
    }
}