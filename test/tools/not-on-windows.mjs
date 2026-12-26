#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Precondition of the tests that pin a reading the C++ ABI decides
// (`skip_unless = ["node", "test/tools/not-on-windows.mjs"]`).
//
// This tree runs on two C++ ABIs: the MSVC ABI on Windows and the Itanium ABI elsewhere (Linux,
// macOS). A layout that a base class's tail padding decides reads differently on them. The root
// graph's reservation (`mm.writings/rules.from_functions`) keeps one `TupleType` header in its
// frame layout: the Itanium ABI lets the derived `cell_`/`tag_` start at offset 20 inside the 4
// bytes of padding the `Type` base leaves, so `sizeof(TupleType)` is 64; the MSVC ABI starts them
// at 24, so it is 72, and every graph reads 8 bytes more. An entry whose numbers are the Itanium
// reading declares the precondition and is skipped on Windows, where its sibling entry
// (`on-windows.mjs`) pins the Windows reading. An entry whose Windows skip has its own reason
// (a reading nothing has measured yet) passes that sentence as the word after the script; the
// default reason is the ABI difference above. Exit 0 off Windows, 1 with the reason on it.

if (process.platform === 'win32') {
    const reason = process.argv[2]
    console.log(
        reason ??
            `this test pins the Itanium ABI reading, and Windows has the MSVC ABI: ` +
                `sizeof(TupleType) is 72 here against 64 on the Itanium ABI, so the windows entry ` +
                `pins that reading`
    )
    process.exit(1)
}
process.exit(0)
