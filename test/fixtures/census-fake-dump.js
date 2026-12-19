// A reader that prints a small, whole `-ast-dump=json` document, laid out the way clang lays it out,
// so the fast scan can be run end to end without a compiler.
//
// Two switches: one over `GCNodeKind` (two cases and a default; the `file` of its range names this
// file) and one over `int`, written in a header the tree does not hold. Point the census at it with
// `CML_CLANG=node` and a sample that names this file.
const node = (kind, extra) => ({ id: '0x1', kind, ...extra })
const at = (file, line, col) => ({ begin: { offset: 1, ...(file ? { file } : {}), line, col, tokLen: 6 }, end: { offset: 9, line, col: col + 4, tokLen: 1 } })
const cond = (type) => node('ImplicitCastExpr', { type: { qualType: type, desugaredQualType: type }, inner: [node('DeclRefExpr', { type: { qualType: type } })] })
const dump = node('TranslationUnitDecl', {
    inner: [
        node('FunctionDecl', {
            name: 'f',
            inner: [
                node('SwitchStmt', {
                    range: at('/usr/include/c++/x/other.h', 7, 5),
                    inner: [cond('int'), node('CompoundStmt', { inner: [node('CaseStmt', {}), node('DefaultStmt', {})] })],
                }),
                node('SwitchStmt', {
                    range: at('test/fixtures/census-fake-dump.js', 12, 5),
                    inner: [
                        cond('camel::runtime::GCNodeKind'),
                        node('CompoundStmt', {
                            inner: [node('CaseStmt', {}), node('CaseStmt', {}), node('DefaultStmt', { note: 'a "quoted\\" string' })],
                        }),
                    ],
                }),
            ],
        }),
    ],
})
process.stdout.write(JSON.stringify(dump, null, 2))
