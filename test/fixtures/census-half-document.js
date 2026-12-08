// A reader that stops mid-document.
//
// The census asks the compiler for `-Xclang -ast-dump=json` and decides whether what came back is the
// unit's by three things: the compiler's exit, its stderr, and whether the document closes every
// object it opened. The third one cannot be provoked from a real compiler -- clang writes a whole
// document or none -- so this fixture is what a reader that dies mid-write looks like: run it and it
// prints the first half of a dump and exits 0, which is the case a reader that trusted its own prefix
// would have counted.
//
// Point the census at it with `CML_CLANG=node` and a sample that names this file: `--sample` passes the
// reader this file and then the dump flags, so node runs this script and the flags are ignored.
process.stdout.write('{"kind": "TranslationUnitDecl", "inner": [{"kind": "SwitchStmt", "inner": [')
process.exit(0)