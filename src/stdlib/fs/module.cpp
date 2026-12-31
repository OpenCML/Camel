// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The file system: reading and writing files, the few questions about a path, and the two
 * removals. Every operator touches the file system, outside the program (design principles 3.3),
 * so every one has an effect: its call runs only when it is reachable from a sync block, and no
 * pass folds or merges it. The resources each operator touches are declared here, with the
 * executor and the operator traits.
 *
 * The signatures are written once, in the declaration module `stdlib/fs.cml` (design principles
 * 9.4). A declaration carries a signature, not an effect: the effect and
 * resource facts stay here, where only C++ knows them.
 */

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "executor.h"
#include "registrations.gen.h"

using namespace camel::core::context;
using namespace camel::core::module;

FsModule::FsModule(context_ptr_t ctx) : BuiltinModule("fs", ctx) {}

module_ptr_t FsModule::create(context_ptr_t ctx) { return std::make_shared<FsModule>(ctx); }

bool FsModule::load() {
    if (loaded_)
        return true;
    ::camel::registrations::fs::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3): each reads or writes the file system,
    // so none is a function of its arguments.
    camel::core::OperatorTable::instance().declare(
        "fs",
        {
            // Reading depends on what is in the file system at the time.
            {"read_chunk", false},
            {"read_bytes", false},
            {"append_bytes", false},
            {"list_dir", false},
            {"write_bytes", false},
            {"exists", false},
            {"is_file", false},
            {"is_dir", false},
            {"file_size", false},
            {"mkdir", false},
            {"mkdirs", false},
            {"remove", false},
            {"remove_dir", false},
        });
    // What each touches (docs/design/operators/record.cn.md 1): the file system, outside the
    // program. The operations that only change it write and do not read: what they write or
    // remove is decided by their arguments, not by what the file system held before, so they do
    // not wait for an earlier write to have succeeded (design principles 3.3, `uses var fs`).
    // `write_text` and `append_text` are the design's own example of that: an append after a
    // failed append still runs. A failure the file system answers (the path is a directory, the
    // file is not there) is an error value of this call, not a read of the resource; what is read
    // is the answer of `exists`, `list_dir`, `read_*` and the like.
    {
        using camel::core::sem::AccessMode;
        using camel::core::sem::externalAmbient;
        camel::core::OperatorTable::instance().declareResources(
            "fs",
            {
                {"read_chunk", externalAmbient("fs", AccessMode::Read)},
                {"read_bytes", externalAmbient("fs", AccessMode::Read)},
                {"append_bytes", externalAmbient("fs", AccessMode::Write)},
                {"list_dir", externalAmbient("fs", AccessMode::Read)},
                {"write_bytes", externalAmbient("fs", AccessMode::Write)},
                {"exists", externalAmbient("fs", AccessMode::Read)},
                {"is_file", externalAmbient("fs", AccessMode::Read)},
                {"is_dir", externalAmbient("fs", AccessMode::Read)},
                {"file_size", externalAmbient("fs", AccessMode::Read)},
                {"mkdir", externalAmbient("fs", AccessMode::Write)},
                {"mkdirs", externalAmbient("fs", AccessMode::Write)},
                {"remove", externalAmbient("fs", AccessMode::Write)},
                {"remove_dir", externalAmbient("fs", AccessMode::Write)},
            });
    }
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_fs(Context *ctx) { return new FsModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(fs, "fs", createFsExecutor);
