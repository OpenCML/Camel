// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The members of a type, and where a function value's resources are still open.
 *
 * A type's members are the positions another type can stand in: an array's element, a
 * tuple's fields (a nullable or fallible payload or a cell included), a struct's fields and
 * arguments, a function's parameters and exit, a stream's element and terminal, an enum's
 * variant fields and arguments, and the arguments of the other parameterised types (a Map's
 * key and value, a Set's element, a Ref's content, a module type's arguments). One walk lists
 * them in `members.cpp`; every reader that asks about positions asks this walk, so a kind is
 * not repeated in each reader.
 */

#pragma once

#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/composite/func.h"

#include <functional>
#include <string>

namespace camel::core::type {

/// Calls `visit` once for each immediate member of `type`, in member order. A member is
/// reported as it stands: this does not recurse and does not guard against a type that
/// reaches itself (a named struct holding an array of itself), so a recursive reader keeps
/// its own visited set.
void forEachTypeMember(const Type *type, const std::function<void(const Type *)> &visit);

/// Whether a function or stream value in `type`, at any position reachable through its
/// members, still has a resource clause that is open (Generic). The function's own clause and
/// the clauses inside its parameters and exit are all positions: a type's kind does not enter
/// the answer, only whether an open clause is one of its members.
bool isOpenResource(const Type *type);

/// Whether a function type has an open resource position in one of its parameters (a `with`
/// or ordinary parameter). Its exit is not read: a declaration whose only open position is its
/// exit does not acquire an instance per returned value.
bool hasOpenResourceParameter(const FunctionType *function);

/// Whether a function type has a function value with an open clause at any position in one of its
/// parameters (a `with` or ordinary parameter). An open stream parameter is not such a position:
/// its clause belongs to the stream's own resources, not to a callback the callee calls.
bool hasOpenFunctionParameter(const FunctionType *function);

/// `pattern` with the open clauses a position of `actual` fixes filled in. A function or
/// stream position that writes no clause takes the actual value's clause; a position that
/// writes `uses S` takes the union of S and the actual clause; a `pure` position keeps its
/// promise and takes nothing. A position whose actual clause is itself open stays open (what
/// is not determined is not filled). `pattern` is returned unchanged when nothing is fixed.
Type *fillOpenResources(Type *pattern, const Type *actual);

/// `pattern` with the open clauses in its parameters (and exit, when both have one) filled from
/// the corresponding positions of `expected`. The function type's own clause is left as it is:
/// a value's own clause is its body's, measured when the instance is built, not copied from the
/// position the value stands in.
FunctionType *fillOpenResourceParameters(FunctionType *pattern, const FunctionType *expected);

/// `pattern` with every open clause replaced by `global`. This is how the host's instance of
/// a resource-generic template is made: the host cannot inspect the callback it receives, so
/// each open position reaches what the host can hand over.
Type *fillOpenResourcesWith(Type *pattern, const sem::ResourceSignature &global);

/// A type's spelling for an instance's key and name when the type is the binding of a resource
/// position (`$resources:<parameter>`). A function or stream type already spells its clause; a
/// named struct or enum spells only its declaration and arguments, so this adds the fields and
/// payloads whose clauses are the difference the binding carries. Two values of one named type
/// whose fields leave different resources open are two instances, and their keys have to say so.
std::string resourceBindingText(const Type *type);

} // namespace camel::core::type
