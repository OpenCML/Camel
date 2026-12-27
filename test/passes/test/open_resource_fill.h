// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * TEST-ONLY: `test::open_resource_host` and `test::open_resource_fill_table` read the resource
 * positions of function types through the host path and through the three readers of a type.
 *
 * `test::open_resource_host` is the minimal host-call case for a resource-generic export whose
 * parameter carries an open callback inside another type. The library `open_resource_host` beside
 * the program exports `apply_both`, whose parameter is a tuple of two callbacks, and
 * `nested_exit`, whose parameter is a callback whose exit is another callback. The pass calls the
 * host path (`Context::definitions().libraryFunction`), which builds the export's host instance,
 * and prints whether the parameter's position is still open (`isOpenResource`) and how many open
 * clauses the table's own walk finds in it. A host has no declaration for the callback it passes,
 * so the boundary fills each open position with the global signature (release evaluation 6.6);
 * the instance the caller takes must have no position left open.
 *
 * `test::open_resource_fill_table` builds one table of types -- a type per kind of resource
 * position (callback clause, tuple, array, nullable, fallible, nested callback, `with` parameter,
 * anonymous and named struct, enum, map, set, generic struct argument, stream, reference, cell)
 * and reads the positions of every row three ways: `isOpenResource` on the row, the positions the
 * fill from an actual value changes, and the positions the fill with the host's global signature
 * changes. It prints the three sets and counts the rows where they agree. A reference's content
 * and a cell's content are not resource positions (the cell can be rewritten after the first
 * write, so what its content says is not trusted): the rows whose only open clause is inside a
 * reference or a cell assert that none of the three readers enters them, and their actual carries
 * concrete clauses there that a reader entering would report.
 *
 * It prints:
 *
 *   * `OPEN_RESOURCE_HOST <export> graph=<name> is_open=<0|1> open_clauses=<n>` and
 *     `OPEN_RESOURCE_HOST <export> param=<type>` -- one per export and parameter read;
 *   * `OPEN_RESOURCE_FILL row=<name> open=<paths|-> actual=<paths|-> global=<paths|-> is_open=<0|1>
 *     same=<0|1>` -- one per row: the open paths (`$` the type itself, member indices in the order
 *     of `forEachTypeMember`), the paths the fill from an actual changes, the paths the fill with
 *     the global signature changes, the predicate's answer, and whether the three readings and the
 *     change of the type itself agree;
 *   * `OPEN_RESOURCE_FILL rows=<n> agree=<0|1>` -- the table as one number.
 */

#pragma once

#include "camel/execute/pass/opt.h"

inline constexpr const char *kOpenResourceHostTestPass = "test:open_resource_host";
inline constexpr const char *kOpenResourceFillTableTestPass = "test:open_resource_fill_table";

class OpenResourceHostTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class OpenResourceFillTableTestPass : public RuntimeGraphRewritePass {
  public:
    using RuntimeGraphRewritePass::RuntimeGraphRewritePass;
    const Function *apply(const camel::runtime::Program *program, std::ostream &os) override;
};
