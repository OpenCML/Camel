// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Five small tools that read a record and used to answer from somewhere else when the record could
// not be read: the generated-files list, the test variables, the traces check's file types, the
// negative-test count and the back-end list. Each case runs the tool against a throw-away tree.
//
//   * check-generated derives what it runs from scripts/generated-files.json, and stops when that
//     record cannot be read;
//   * the autodiff tools and the diagnostics page spell `${backend}` through the runner's expansion
//     and the one default in test/vars.toml;
//   * the traces check reads `.txt` files;
//   * the negative-test count lists the plans it could not read and exits non-zero;
//   * `listBackends` returns a list, null for "no limit", and throws when it has no answer.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath, pathToFileURL } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const scripts = (...parts) => path.join(ROOT, 'scripts', ...parts)
const load = (...parts) => import(pathToFileURL(scripts(...parts)).href)

let checks = 0
let failed = 0
const check = (name, ok, detail = '') => {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok || !detail ? '' : `: ${detail}`}`)
}
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'review-tools-'))
const put = (rel, text) => {
    const file = path.join(tmp, rel)
    fs.mkdirSync(path.dirname(file), { recursive: true })
    fs.writeFileSync(file, text)
    return file
}
const node = (args, cwd) => spawnSync(process.execPath, args, { cwd, encoding: 'utf8', timeout: 120000 })

try {
    // ---- the generated-files record is the one list ----------------------------------------
    {
        const record = JSON.parse(fs.readFileSync(scripts('generated-files.json'), 'utf8')).generated
        const listed = node([scripts('check-generated.mjs'), '--list'], ROOT)
        const compared = record.filter((one) => typeof one.from === 'string')
        check('check-generated lists every compared file of the record and the three camel-for-ai pages are among them',
            listed.status === 0 &&
                compared.every((one) => listed.stdout.includes(`${one.file}  <-  ${one.regenerate}`)) &&
                ['camel-for-ai.md', 'camel-for-ai-diagnostics.md', 'camel-for-ai-stdlib-signatures.md']
                    .every((name) => compared.some((one) => one.file === `docs/reference/${name}`)),
            listed.stdout + listed.stderr)
        check('every file check-generated compares is one the merge tool also regenerates and checks',
            compared.every((one) => typeof one.regenerate === 'string' && typeof one.check === 'string'))
        fs.mkdirSync(path.join(tmp, 'gen', 'scripts'), { recursive: true })
        fs.mkdirSync(path.join(tmp, 'gen', 'src', 'stdlib'), { recursive: true })
        fs.copyFileSync(scripts('check-generated.mjs'), path.join(tmp, 'gen', 'scripts', 'check-generated.mjs'))
        fs.mkdirSync(path.join(tmp, 'gen', 'scripts', 'lib'), { recursive: true })
        for (const name of ['child-process.mjs', 'temp-dir.mjs', 'temp-dir-probe.mjs']) {
            fs.copyFileSync(scripts('lib', name), path.join(tmp, 'gen', 'scripts', 'lib', name))
        }
        put('gen/scripts/generated-files.json', '{ not json')
        const broken = node([path.join(tmp, 'gen', 'scripts', 'check-generated.mjs'), '--list'], path.join(tmp, 'gen'))
        check('a record that cannot be read stops check-generated with exit 2', broken.status === 2 && /cannot be read/.test(broken.stdout), broken.stdout)
        put('gen/scripts/generated-files.json', JSON.stringify({ generated: [{ file: 'a.md', regenerate: 'make a', check: 'true', from: 'x' }] }))
        const notNode = node([path.join(tmp, 'gen', 'scripts', 'check-generated.mjs'), '--list'], path.join(tmp, 'gen'))
        check('a command that is not `node <script>` stops it too', notNode.status === 2 && /not a `node <script/.test(notNode.stdout), notNode.stdout)
    }

    // ---- a copy short of a file is this check being unable to run ---------------------------
    // Two trees that differ in one thing: the module the generator imports. The whole one compares;
    // the short one cannot, and must say which piece is missing rather than that a run produced no
    // comparison -- a reader of the second sentence goes looking for a generator bug.
    {
        const treeOf = (name, generator) => {
            const tree = path.join(tmp, name)
            fs.cpSync(scripts(), path.join(tree, 'scripts'), { recursive: true })
            for (const dir of ['src/stdlib', 'src/parse', 'src/kernel']) fs.mkdirSync(path.join(tree, dir), { recursive: true })
            for (const rel of ['docs/stdlib-reference.md', 'docs/reference/camel-for-ai.md', 'docs/reference/camel-for-ai-diagnostics.md', 'docs/reference/camel-for-ai-stdlib-signatures.md', 'docs/reference/lexical.cn.md']) {
                put(path.join(name, rel), 'a page the copy carries\n')
            }
            put(path.join(name, 'test/tools/camel-arg.mjs'), '// the default install, which this copy never asks for\n')
            put(path.join(name, 'scripts/install-stamp.mjs'), generator)
            put(path.join(name, 'scripts/generated-files.json'), JSON.stringify({
                generated: [{ file: 'out.txt', from: 'the stub generator', regenerate: 'node scripts/install-stamp.mjs --write' }],
            }))
            put(path.join(name, 'out.txt'), 'written by the stub\n')
            return tree
        }
        const writing = "import fs from 'node:fs'\nimport { spawnSync } from './lib/child-process.mjs'\nif (spawnSync) fs.writeFileSync('out.txt', 'written by the stub\\n')\n"
        const whole = treeOf('copy-whole', writing)
        const ran = node([path.join(whole, 'scripts', 'check-generated.mjs')], whole)
        check(
            'a copy that carries what its generator imports compares the file and says the tree agrees',
            ran.status === 0 && /ok out\.txt: .*the same bytes as the tree's copy/.test(ran.stdout),
            ran.stdout + ran.stderr,
        )
        const short = treeOf('copy-short', "import './lib/vendor/stamp.mjs'\n")
        const stopped = node([path.join(short, 'scripts', 'check-generated.mjs')], short)
        check(
            'a copy missing a module its generator imports is this check being unable to run, named with the path',
            stopped.status === 2 &&
                /cannot run: missing scripts\/lib\/vendor\/stamp\.mjs/.test(stopped.stdout) &&
                !/did not produce a comparison/.test(stopped.stdout),
            stopped.stdout + stopped.stderr,
        )
    }

    // ---- ${backend} and the default are the runner's and vars.toml's --------------------------
    {
        const scope = await load('lib', 'plan-scope.mjs')
        const cases = await load('lib', 'autodiff-cases.mjs')
        const vars = scope.readVars()
        check('the default back end is named once, in test/vars.toml', scope.defaultBackend() === vars.default_backend && cases.defaultPass() === vars[`run_${vars.default_backend}`][0])
        put('plans/p.plan.toml', [
            'id = "p"', 'order = 1', 'tags = ["x"]', 'desc = "d"', '',
            '[[tests]]', 'name = "listed"', 'kind = "behavior"', 'case = "a.cml"', 'args = ["${case}", "${backend}"]',
            'backends = ["nvm", "fvm"]', 'expect_exit = 0', '',
            '[[tests]]', 'name = "bare"', 'kind = "behavior"', 'case = "b.cml"', 'args = ["${case}"]', 'expect_exit = 0', '',
        ].join('\n'))
        const expectations = cases.loadExpectations(path.join(tmp, 'plans'), path.join(tmp, 'plans'))
        const listed = expectations.get(path.join(tmp, 'plans', 'a.cml'))
        const bare = expectations.get(path.join(tmp, 'plans', 'b.cml'))
        check('an entry that lists back ends is spelled with its first, as the runner would', listed && cases.passOf(listed.test) === vars.run_nvm[0], JSON.stringify(listed && cases.passOf(listed.test)))
        check('an entry that writes no pass gets the default back end\'s pass', bare && cases.passOf(bare.test) === vars[`run_${vars.default_backend}`][0])
        const command = cases.commandOf(listed.test, '/x/a.cml', 'tmp')
        check('the command is the expanded arguments with the case of the call', command.argv.join(' ') === `/x/a.cml ${vars.run_nvm.join(' ')}`, JSON.stringify(command))
    }

    // ---- the traces check reads .txt -------------------------------------------------------------
    {
        const traces = (text) => {
            put('tree/internal/tools/list.txt', text)
            return node([scripts('check-process-traces.mjs'), '--root', path.join(tmp, 'tree')], ROOT)
        }
        const dated = traces('# recorded on 2026-11-30\nname :: reason\n')
        check('a date in the comment of a .txt file is a trace', dated.status === 1 && /list\.txt/.test(dated.stdout), dated.stdout + dated.stderr)
        const clean = traces('# why these names are listed, and when to delete them\nname :: reason\n')
        check('a .txt file with comments that say what and why is clean', clean.status === 0, clean.stdout + clean.stderr)
        const real = fs.readFileSync(path.join(ROOT, 'internal', 'tools', 'gpu-plans.exceptions.txt'), 'utf8')
        const kept = traces(real)
        check('the gpu exceptions list carries no trace', kept.status === 0, kept.stdout)
    }

    // ---- the negative-test count says which plans it did not read -----------------------------------
    {
        const plan = (name, body) => put(path.join('neg', 'test', 'plans', name), body)
        plan('good.plan.toml', 'id = "good"\norder = 1\ntags = ["x"]\ndesc = "d"\n\n[[tests]]\nname = "n"\nkind = "negative"\ncase = "a.cml"\nargs = ["${case}"]\nexpect_exit = 1\n')
        const script = scripts('negative-tests-without-a-diagnostic.mjs')
        const good = node([script], path.join(tmp, 'neg'))
        check('every plan read: the counts print and the exit is 0', good.status === 0 && /negative tests: 1/.test(good.stdout) && !/not read/.test(good.stderr), good.stdout + good.stderr)
        plan('bad.plan.toml', 'this is = not a plan [[\n')
        const bad = node([script], path.join(tmp, 'neg'))
        check('a plan that cannot be read is named, counted, and makes the exit non-zero', bad.status === 1 && /not read: bad\.plan\.toml/.test(bad.stderr) && /1 plan\(s\) not read/.test(bad.stderr), bad.stdout + bad.stderr)
        const tsv = node([script, '--tsv'], path.join(tmp, 'neg'))
        check('the list goes to standard error, so a --tsv stream stays data', tsv.status === 1 && !/not read/.test(tsv.stdout), tsv.stdout)
    }

    // ---- the back-end list has an answer or an error -------------------------------------------------
    {
        const { listBackends } = await load('lib', 'list-backends.mjs')
        const stub = (body) => {
            put('tree/scripts/test.js', body)
            return path.join(tmp, 'tree')
        }
        const attempt = (tree) => {
            try {
                return { value: listBackends({ tree }) }
            } catch (error) {
                return { error: error.message }
            }
        }
        check('names are a list', JSON.stringify(attempt(stub("console.log('[note]'); console.log('fvm'); console.log('jit'); console.log('fvm')")).value.backends) === '["fvm","jit"]')
        check('"no limit" is null', attempt(stub("console.log('(no limit: every back end)')")).value.backends === null)
        check(
            'the header line on standard error is the answer\'s reason',
            attempt(stub("console.error('backends: all (because src/stdlib/std/fvm/bytecode.cpp (fvm) changed)'); console.log('(')")).value.why ===
                'all (because src/stdlib/std/fvm/bytecode.cpp (fvm) changed)',
        )
        check('a runner with no header line gives no reason rather than one made up', attempt(stub("console.log('fvm')")).value.why === null)
        check('a non-zero exit is an error and not a list', /could not be listed \(exit 3/.test(attempt(stub("console.error('boom'); process.exit(3)")).error ?? ''))
        check('an answer with no name and no limit line is an error', /printed no back end/.test(attempt(stub("console.log('[only a note]')")).error ?? ''))
        check('a tree with no selector is an error', attempt(path.join(tmp, 'elsewhere')).error !== undefined)
    }
} finally {
    fs.rmSync(tmp, { recursive: true, force: true })
}

console.log(`review-tools: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
