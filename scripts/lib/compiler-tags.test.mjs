// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/lib/compiler-tags.mjs`: the tags a declaration may carry come from the compiler's table.
 *
 *   a tag the table lists (`nondeterministic`, on nodes)  -> allowed on a function
 *   a tag the table lacks                                  -> refused, saying the table has no such tag
 *   a tag the table lists for a type only                  -> refused, saying where it is listed
 *   a group line (`#[a, b(1)]`)                            -> each name judged
 *   no compiler / a failing command / an empty answer      -> an error that says why, no fallback
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import { loadCompilerTags, parseTagTable, refusedOnFunction, writtenTagNames } from './compiler-tags.mjs'

const checks = []
const check = (name, holds, detail) => checks.push({ name, holds: Boolean(holds), detail: detail ?? '' })

const TABLE = `standard tags:
  nondeterministic on nodes
  strict on func, nodes
  impl on func<kernel: string>
  finite_math on  = [no_nans, no_infs]
tags of probe:
  probe::shape on type, field
  Bits : probe::shape
`
const table = parseTagTable(TABLE)
check('the table has the listed tags', table.size === 5 && table.has('nondeterministic') && table.get('strict').has('func'), [...table.keys()].join(','))
check('a declaration fact line is not a tag', !table.has('Bits'))

check('a listed nodes tag is allowed on a function', refusedOnFunction(table, '#nondeterministic').length === 0)
check('a group tag with an argument list is allowed', refusedOnFunction(table, '#[strict, impl("bit_count")]').length === 0)
const unknown = refusedOnFunction(table, '#nondeterminstic')
check('an unlisted tag is refused by name', unknown.length === 1 && /not in the compiler's tag table/.test(unknown[0].reason), JSON.stringify(unknown))
const typeOnly = refusedOnFunction(table, '#shape')
check('a tag listed for a type only is refused with its positions', typeOnly.length === 1 && /type, field/.test(typeOnly[0].reason), JSON.stringify(typeOnly))
check('one bad name in a group is the one refused', refusedOnFunction(table, '#[strict, typo]').map((r) => r.name).join() === 'typo')
check('names are read out of a tag line', writtenTagNames('#[a, b(1, [2]), c]').join() === 'a,b,c')

const stub = (result) => () => result
const expectThrow = (name, run, pattern) => {
    try {
        run()
        check(name, false, 'did not throw')
    } catch (e) {
        check(name, pattern.test(e.message), e.message)
    }
}
const loaded = loadCompilerTags({ exe: 'camel', probe: 'p.cml', spawnSync: stub({ status: 0, stdout: TABLE, stderr: '' }) })
check('the table is read from the compiler output', loaded.has('nondeterministic'))
let args = null
loadCompilerTags({ exe: 'camel', probe: 'p.cml', spawnSync: (exe, a) => ((args = a), { status: 0, stdout: TABLE }) })
check('the compiler is asked for inspect --tags', args && args.slice(0, 2).join(' ') === 'inspect --tags', String(args))
expectThrow('a compiler that cannot start fails with the reason', () => loadCompilerTags({ exe: 'camel', probe: 'p.cml', spawnSync: stub({ error: new Error('ENOENT'), status: null }) }), /tag table.*failed to start: ENOENT/)
expectThrow('a failing command fails with its exit and message', () => loadCompilerTags({ exe: 'camel', probe: 'p.cml', spawnSync: stub({ status: 3, stderr: 'boom', stdout: '' }) }), /exit 3\): boom/)
expectThrow('an answer without tags fails', () => loadCompilerTags({ exe: 'camel', probe: 'p.cml', spawnSync: stub({ status: 0, stdout: '' }) }), /printed no tag/)

let failed = 0
for (const c of checks) {
    if (!c.holds) failed++
    console.log(`${c.holds ? 'ok  ' : 'FAIL'} ${c.name}${c.holds ? '' : ` -- ${c.detail}`}`)
}
console.log(`${checks.length - failed}/${checks.length} checks hold`)
process.exit(failed === 0 ? 0 : 1)
