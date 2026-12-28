// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the syntax tree of the entry module says about `main`, for the drivers that run it.

#pragma once

#include "camel/parse/ast/base.h"

#include <optional>

namespace camel::parse {

/**
 * Whether the entry function `main`, declared somewhere in the entry module `entryModule`,
 * declares a return type (`func main(): int`). A declared return type is the declaration asking
 * for the value `main` returns to be written out (design principles 10.6); a `main` that declares
 * none still ends with a value -- its body's -- but nothing writes it.
 *
 * `nullopt` when the tree holds no such declaration (`main` bound some other way): the value then
 * counts as declared, as a tree without a declaration always did.
 *
 * Every driver that writes the entry value (camel::execute::writeEntryResultTo) asks this and
 * hands the answer to Context::setEntryResultDeclared; asking anywhere else is a second copy of
 * the rule.
 */
std::optional<bool> entryDeclaresReturnType(const ast::Node *entryModule);

} // namespace camel::parse
