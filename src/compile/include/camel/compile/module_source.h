// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a tool reads of a module written in Camel beyond the graph the kernel hands out: the
 * reader its source was read with (the parser, with the trees and the token positions a tool
 * describes a file from) and the graph construction tree.
 *
 * The module itself is a kernel object and names neither: `UserDefinedModule` keeps both behind
 * opaque handles (`core/module/userdef_internal.h`), so the kernel includes neither the parser nor
 * the compiler. A tool that needs them includes this header, which supplies the two types and the
 * casts, and nothing in the kernel gains the dependency back.
 */

#pragma once

#include <memory>

#include "camel/compile/gct.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/module/userdef.h"

namespace camel::parse {
class CamelParser;
}

namespace camel::compile {

/// The reader of `module`'s source: the parser whose abstract syntax tree, concrete syntax tree,
/// source file id and token positions a tool reads a file with. Null for a module that has no
/// source and before its source is read.
std::shared_ptr<camel::parse::CamelParser>
parserOf(const camel::core::module::UserDefinedModule &module);

/// The graph construction tree of `module`: what it declares, before any graph is built. Null
/// before it is built.
const camel::compile::gct::Tree *
treeOf(const camel::core::module::UserDefinedModule &module);

/// Reads the declaration rows the records of `context`'s program left to their text, for every
/// unit the program declares from a record: a reader of the declarations the program holds as a
/// whole (a listing of the tags and facts it declares) sees the rows a lookup would read, as a
/// read of the source does. A program built from source has no such rows and nothing is read.
void readPendingDeclarations(const camel::core::context::context_ptr_t &context);

/// The assembly of the context's entry program (the program the entry module's build made: the
/// units it holds, its root graph and its entry unit), as the opaque handle the entry program's
/// encode takes. Empty before the entry module's program is built. The assembly belongs to the
/// builder that built the program; a reader of the entry program names it here, and the encode
/// reads it as a parameter.
std::shared_ptr<void> entryProgramAssembly(const camel::core::context::context_ptr_t &context);

} // namespace camel::compile
