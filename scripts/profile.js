// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import {
    runCmakeBuild,
    copyBuildArtifacts,
    logDone,
    logFail,
    applyBuildWords,
    collectOut,
    assertBuiltReading,
    dropReleaseOutputs
} from './common.js'
import { getCmakeOptionFlags } from './cmake-opts.js'

export default function main() {
    // `--sanitize <OFF|thread|address>`, `--stack-trace` and `--compile-check`: the script's own
    // words, applied to this build's environment and never to `.camel-opts.json`, so
    // `npm run profile -- --sanitize address` builds an instrumented tree into
    // out/sanitize-address and leaves the tree's settings alone.
    //
    // `--compile-check` is the promotion's compile question ("does this commit still compile and
    // link with CAMEL_PROFILE_BUILD=1?"): it builds the Release configuration -- Release's own
    // flags, no debug information -- with the profile macro, so each command line is the same
    // commit's Release build's but for that definition and the Release objects answer it from the
    // shared cache. It writes no install and keeps nothing: the Release outputs it compiled in the
    // slot's build/ are dropped, so the next ordinary Release build compiles its own objects
    // (cache hits) instead of linking the check's, and the reading it linked is read from the core
    // before the drop (a check that did not get the macro fails here).
    let compileCheck = false
    try {
        ;({ compileCheck } = applyBuildWords())
    } catch (err) {
        logFail(err.message)
        process.exit(2)
    }
    const config = compileCheck ? 'Release' : 'RelWithDebInfo'
    const cmakeOpts = getCmakeOptionFlags()
    runCmakeBuild(config, cmakeOpts)
    copyBuildArtifacts(config)
    if (compileCheck) {
        assertBuiltReading(config, true)
        dropReleaseOutputs()
        logDone('Profile compile check completed: the profile reading compiled and linked; no install collected, Release outputs dropped')
        return
    }
    collectOut('profile')
    logDone('Profile build completed')
}

main()
