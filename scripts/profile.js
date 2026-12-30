// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import { runCmakeBuild, copyBuildArtifacts, logDone, logFail, applyBuildWords, collectOut } from './common.js'
import { getCmakeOptionFlags } from './cmake-opts.js'

export default function main() {
    // `--sanitize <OFF|thread|address>`, `--stack-trace` and `--compile-check`: the script's own
    // words, applied to this build's environment and never to `.camel-opts.json`, so
    // `npm run profile -- --sanitize address` builds an instrumented tree into
    // out/sanitize-address and leaves the tree's settings alone. `--compile-check` keeps the profile
    // macro and targets but compiles at -O0 with no debug information, for a compile/link answer
    // whose tree is discarded.
    try {
        applyBuildWords()
    } catch (err) {
        logFail(err.message)
        process.exit(2)
    }
    const config = 'RelWithDebInfo'
    const cmakeOpts = getCmakeOptionFlags()
    runCmakeBuild(config, cmakeOpts)
    copyBuildArtifacts(config)
    collectOut('profile')
    logDone('Profile build completed')
}

main()