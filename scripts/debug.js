// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import { runCmakeBuild, copyBuildArtifacts, logDone, logFail, applyBuildWords, collectOut } from './common.js'
import { getCmakeOptionFlags } from './cmake-opts.js'

function main() {
    // `--sanitize <OFF|thread|address>` and `--stack-trace`: the script's own words, applied to this
    // build's environment and never to `.camel-opts.json`, so `npm run debug -- --sanitize thread`
    // builds an instrumented tree into out/sanitize-thread and leaves the tree's settings alone.
    try {
        applyBuildWords()
    } catch (err) {
        logFail(err.message)
        process.exit(2)
    }
    const config = 'Debug'
    const cmakeOpts = getCmakeOptionFlags()
    runCmakeBuild(config, cmakeOpts)
    copyBuildArtifacts(config)
    collectOut('debug')
    logDone('Debug build completed')
}

main()