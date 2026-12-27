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
 *
 * The positions a resource clause can fill are a subset of the members: a reference's content
 * and a cell's content are members, and are not positions. The box they name can be rewritten
 * after the first write, so what its content says is not trusted.
 * `isOpenResource` and both fills read the same positions and stop at those two, so they
 * cannot disagree about what is open; the membership walk keeps listing both for the readers
 * that only need the members.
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

/// Whether `type` has a position whose resource clause is open (Generic): the same walk the
/// two fills take, answered by filling with a concrete signature and seeing whether the type
/// changes. A function's or stream's own clause and the clauses inside its parameters, exit,
/// element and terminal are positions; a reference's content and a cell's content are not
/// (see `fillOpenResourcesWith`), and a type's kind does not enter the answer.
bool isOpenResource(const Type *type);

/// Whether a function type has an open resource position in one of its parameters (a `with`
/// or ordinary parameter). Its exit is not read: a declaration whose only open position is its
/// exit does not acquire an instance per returned value.
bool hasOpenResourceParameter(const FunctionType *function);

/// Whether a function type has a function value with an open clause at any position in one of its
/// parameters (a `with` or ordinary parameter). An open stream parameter is not such a position:
/// its clause belongs to the stream's own resources, not to a callback the callee calls.
bool hasOpenFunctionParameter(const FunctionType *function);

/// `pattern` with the open clauses a position of `actual` fixes filled in, at the same positions
/// `isOpenResource` reads (a reference's content and a cell's content are not among them, and a
/// position whose actual carries no member there is left as it stands). A function or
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

/// `pattern` with every open clause its position walk reaches replaced by `global`. This is how
/// the host's instance of a resource-generic template is made: the host cannot inspect the
/// callback it receives, so each open position reaches what the host can hand over. The walk
/// descends every position even where there is no actual value: a tuple's callbacks and the
/// callback a callback returns are positions, and a reference's content and a cell's content
/// are not.
Type *fillOpenResourcesWith(Type *pattern, const sem::ResourceSignature &global);

/// A type's spelling for an instance's name and a diagnostic when the type is the binding of a
/// resource position (`$resources:<parameter>`). A function or stream type already spells its
/// clause; a named struct or enum spells only its declaration and arguments, so this adds the
/// fields and payloads whose clauses are the difference the binding carries. Two values of one
/// named type whose fields leave different resources open are two instances, and the name has to
/// say so. The instance key itself takes its arguments from `resourceBindingIdentityText`.
std::string resourceBindingText(const Type *type);

/// The same for the identity a key carries across processes (`typeIdentityText`): the type named by
/// its identity text, with the fields or payloads of a named struct or enum written after it and
/// their members named by this same form. The instance key takes its type and resource arguments
/// from this form; a name a report shows a reader stays `resourceBindingText`.
std::string resourceBindingIdentityText(const Type *type);

} // namespace camel::core::type
