// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Fixture of test/tools/selftest/run.mjs, for the summary line's arithmetic: one file whose verdict
// the plan's argument chooses, because the summary's fields are read against the rows of one run and
// every verdict the line counts has to be in that run.
//
// `refused` prints the sentence a case prints when a library its passes come from did not compile.
// That is the one verdict the runner decides *after* the case's row was written, which is the defect
// this fixture exists to catch: the row kept `fail` while the summary counted the case under `notrun`.
// `timeout` never prints and never ends on its own; the plan's bound is what ends it.
const mode = process.argv[2] || 'pass'
if (mode === 'fail') {
    console.error('WALL fixture=tally reason=the fixture fails on purpose')
    process.exit(1)
}
if (mode === 'refused') {
    console.error("its library 'opt' does not compile: fixture: the library was never asked")
    process.exit(1)
}
if (mode === 'own_library') {
    console.error("its library 'fold_constants' does not compile: fixture: the case's own library")
    process.exit(1)
}
if (mode === 'timeout') {
    setTimeout(() => console.log('WALL fixture=tally finished after its bound'), 30000)
} else {
    console.log(`OK fixture=tally mode=${mode}`)
    process.exit(0)
}