// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "facts.h"

// The macro a kind of fact is written with (split design 3.6: one macro per kind of registration).
//
// A kind was written as a function whose body registered it on the first call
// (`static const KindId id = registerKind<T>(...)`), and two of them were forced to exist at
// library load by a file-scope object that called the function once. Neither shape says, anywhere a
// reader can enumerate, which kinds a unit contributes: the first is a registration that happens
// whenever a reader happens to ask, and the second registers while the library loads, which is not
// the load phase of a block or a module (design principles 8.8: registration happens while the unit
// loads and is frozen after).
//
// `CAMEL_FACT_KIND` names the kind and the registration in one place. It defines the accessor the
// unit's own code calls and the generated table declares and calls, and the registration itself
// runs when the unit's install entry walks that table -- the kernel's analysis entry for the
// kernel's kinds, a module's `load` for a module's -- so every kind a unit carries exists as soon
// as the unit is installed, and nothing registers while the library loads.
//
//     CAMEL_FACT_KIND(
//         camel::facts, shapeKind,
//         ::camel::facts::registerKind<TensorShape>(::camel::facts::Kind<TensorShape>{
//             .key = "core.shape", ... }));
//
// Write it inside the namespace the kind belongs to: the payload a kind is written with is often a
// name the file itself declares (an internal struct, an alias of `std::shared_ptr<const Program>`),
// and an unqualified name is looked up where the macro expands. The first argument names that
// namespace for the generated table, which declares `<namespace>::<name>()` and calls it, so it has
// to be the namespace the use sits in -- a table entry naming the wrong one is a link error, not a
// kind that quietly stops being registered.
//
// The registration expression is the whole call, with the namespace of the registry it writes to
// spelled out where the macro's own scope would not find it: the kinds of the analysis registry
// (`camel::facts`) and the ones modules write through `camel::runtime::fact` are the same fact of
// the tree and different calls, so the registry is the writer's to name.
#define CAMEL_FACT_KIND(tableNamespace, name, ...)                                                 \
    ::camel::facts::KindId name() {                                                                \
        static const ::camel::facts::KindId id = __VA_ARGS__;                                      \
        return id;                                                                                 \
    }