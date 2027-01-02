// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The values of three core kinds -- the shape (`core.shape`), the index instance (`core.instance`)
 * and the reorder freedom (`core.reorder`) -- in the form a facts computation and a reader hand
 * them around, with their portable text forms.
 *
 * The type-driven parts keep their bodies in the runtime: `shapeOfType` asks the shape reader a
 * module registered for its tensor type, and the coders are the kinds' text. They are declared
 * here, where the kinds and the readers that need them live, and `camel/runtime/core_facts.h`
 * includes this header for the kinds it still owns.
 */

#pragma once

#include "camel/core/operator_semantics.h"
#include "camel/core/type/base.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace camel::runtime::fact {

/// The value of core.shape. `dims` is nullopt when the rank is unknown; an extent nobody stated is
/// an absent entry of the vector (plan section 5.3 of the arrays-memory design: the transitional
/// `-1` sentinel is gone). The text form of the kind (`encode`/`decode`) still spells an absent
/// extent as `-1`, which is the spelling its readers already parse.
struct TensorShape {
    std::optional<camel::core::type::TypeCode> dtype;
    std::optional<std::vector<std::optional<int64_t>>> dims;
    bool operator==(const TensorShape &) const = default;
};

/// How the core reads the shape of a value of a type it does not define (a tensor): the module
/// that defines the type registers one when it loads. nullopt: not a type of that module.
using ShapeReader = std::function<std::optional<TensorShape>(const camel::core::type::Type *)>;
void registerShapeReader(ShapeReader reader);
/// The shape of a value of `type`, by the registered readers; nullopt when none knows it.
std::optional<TensorShape> shapeOfType(const camel::core::type::Type *type);

/// The value of core.instance: the instance, nullopt when the facts at the node give none;
/// `text` is its canonical text (sem::toString), which is what two instances are compared by.
struct NodeInstance {
    std::optional<camel::core::sem::IndexedInstance> instance;
    std::string text;
    bool operator==(const NodeInstance &other) const { return text == other.text; }
};

/// The value of core.reorder.
struct Reorder {
    bool regroup = false, permute = false, blockIdentity = false, contract = false,
         changePrecision                   = false;
    bool operator==(const Reorder &) const = default;
};

/// The text form of a shape and of a reorder freedom (what `camel inspect --facts` prints as
/// "value").
std::string toString(const TensorShape &shape);
std::string toString(const Reorder &reorder);

/// The portable text form of a shape ("float32|2,3", "-|2,-1", "float32|?") and of a reorder
/// freedom ("contract", "regroup, permute"), and the values those texts read back to. A fact's
/// text must not depend on the registration that wrote it, so the framework's kind for each
/// (`camel/facts/core_kinds.h`) states the same coder these functions give.
std::string encodeShape(const TensorShape &shape);
std::optional<TensorShape> decodeShape(std::string_view text);
std::string encodeReorder(const Reorder &reorder);
std::optional<Reorder> decodeReorder(std::string_view text);

} // namespace camel::runtime::fact
