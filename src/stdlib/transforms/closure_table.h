// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The environment table a transform's result function value resolves its names in.
 *
 * A transform builds its new graph in the program (`GraphDraftGroup`) its closure is opened on, and
 * a function value made over that program must carry a table of that program's own table set. The
 * value's source table belongs to the program it came from; passing it beside a graph built in
 * another program's closure makes a call resolve its names in a table that program does not hold.
 * The module key is what survives the closure's copy of the tables, so that is what is looked up.
 */

#pragma once

#include "camel/core/rtdata/func.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/utils/assert.h"

namespace camel::transforms {

/// The table of `source`'s module in `program`'s own environment-table set. The table must exist:
/// a result value that cannot name its module's table in the program that holds its graph is a
/// broken closure, not a case to fall back from the source's table.
inline const camel::runtime::EnvTable *closureTableFor(
    const camel::runtime::Program *program, const ::Function *source, const char *reading) {
    const camel::runtime::EnvTable *sourceTable = source != nullptr ? source->envTable() : nullptr;
    GUARD(sourceTable != nullptr, reading);
    const camel::runtime::EnvTable *table =
        program != nullptr && program->envTables() != nullptr
            ? program->envTables()->table(sourceTable->moduleKey())
            : nullptr;
    GUARD(table != nullptr, reading);
    return table;
}

} // namespace camel::transforms
