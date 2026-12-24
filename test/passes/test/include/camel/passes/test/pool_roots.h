// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Test-only checks of the graph-space root rule (docs/design/release/graph-model/storage.cn.md §7;
 * docs/design/module-cache/environment-table.cn.md, the root section): the function values the
 * graph constant pools reach are kept only when the references that reach them from outside the
 * pools outnumber the references the pools and the values they reach make.
 *
 * Five scenarios over the case's `add` graph and the static slot that reads a function value naming
 * it:
 *
 *   `test:pool_capture_cycle`         A's static slot holds F, F's closure captures G, G names A;
 *                                     nothing is held from outside -- the loop is collected;
 *   `test:pool_capture_external`      the same, with a root handle on G: the program, A and the
 *                                     table stay;
 *   `test:pool_functions_in_array`    F1 and F2 in an ordinary `Array` in A's static slot;
 *                                     nothing is held from outside -- the loop is collected;
 *   `test:external_array_holds_functions` F1 and F2 in an `Array` held by an outside count only,
 *                                     not in any graph -- the live function values are roots and
 *                                     the program, A and the table stay (count mode's main case).
 *   `test:pool_capture_release`       the first loop once more, read as a release chain: the
 *                                     pool's count of F, F's count of G and the graph and table
 *                                     all end in the one collection.
 *
 * Each pass prints `made=<graph> graph=<graph> graph_alive=<0|1> table_alive=<0|1>
 * table_read=<0|1>`: the graph the commit delivered, the graph the function value names, whether
 * the graph and its table are still allocated, and whether the live table still reads an entry
 * whose graph is allocated. `test:pool_capture_release` prints `made=<graph> graph=<graph>
 * f_count=<n> g_count=<n> queued=<n> ran=<n> pending=<n> graph_alive=<0|1> table_alive=<0|1>
 * table_read=<0|1>` instead: the counts F and G carry before the collection, how many releases the
 * collection queued and ran, and whether one is still queued after it -- in the count mode the
 * pool's drop reaches zero, is queued, and is run by the same collection; in the mark-sweep mode it
 * is given back in place and the queue does not see it.
 *
 * `test:graph_cycle` is the by-value reference cycle: two graphs that hold each other
 * by value, with nothing outside them, are collected; with a program root over them they stay.
 */

#pragma once
#include "camel/execute/pass/opt.h"

inline constexpr const char *kPoolCaptureCycleTestPass = "test:pool_capture_cycle";
class PoolCaptureCycleTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kPoolCaptureExternalTestPass = "test:pool_capture_external";
class PoolCaptureExternalTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kPoolFunctionsInArrayTestPass = "test:pool_functions_in_array";
class PoolFunctionsInArrayTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kPoolCaptureReleaseTestPass = "test:pool_capture_release";
class PoolCaptureReleaseTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kExternalArrayHoldsTestPass = "test:external_array_holds_functions";
class ExternalArrayHoldsFunctionsTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

inline constexpr const char *kGraphCycleTestPass = "test:graph_cycle";
class GraphCycleTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};