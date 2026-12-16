// camel/graph translates the program without running it.

import fs from 'node:fs'
import path from 'node:path'
import { withServer, check, checkEq, REPO_ROOT } from '../../../tools/lsp/client.mjs'

const FIB = path.join(REPO_ROOT, 'test', 'cases', 'linear', 'load', 'fib.cml')
const source = fs.readFileSync(FIB, 'utf8').replace(/\r\n/g, '\n')

await withServer(async (ls) => {
    const uri = ls.open('fib.cml', source)
    const g = await ls.request('camel/graph', {
        textDocument: { uri },
        position: { line: 0, character: 0 },
    })
    checkEq(g.function, null, 'the module line is not in a function')
    check(g.text.startsWith('digraph'), 'the whole program is a graph', g.text.slice(0, 200))
    check(g.text.includes('label="fib"') && g.text.includes('label="main"'),
        'the graph holds fib and main', g.text.slice(0, 400))
    check(!g.text.includes('832040'),
        'the program was not run: its printed output is not in the graph', g.text.slice(-400))
})