#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Precondition of the static-check link-map reading
// (`skip_unless = ["node", "test/tools/have-staticcheck-link-map.mjs"]`).
//
// `test/tools/staticcheck/CMakeLists.txt` adds `-Wl,-Map=.../camel-staticcheck.map` only on
// non-Apple UNIX. Windows and macOS therefore have no link map for the reading to inspect, and the
// entry that reads it declares that host precondition instead of failing on a missing file. A
// non-Apple UNIX host still runs the reading and fails if its build did not write the map.
//
// The optional platform argument (`win32`, `darwin`, `linux`, ...) asks the same question for a
// named platform, so the refusal can be constructed and read on a host other than the one it names.
//
// Exit 0 where the link map is written, 1 with the reason elsewhere.
const platform = process.argv[2] || process.platform
const hasLinkMap = platform !== 'win32' && platform !== 'darwin'
if (!hasLinkMap) {
    console.log(
        `the static-check link map is generated only on non-Apple UNIX; this host (${platform}) ` +
            'has no build/camel-staticcheck.map to read'
    )
    process.exit(1)
}
process.exit(0)
