// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/type/typevalue.h"

namespace camel::core::type {

std::string TypeValue::toString() const {
    if (isParam()) {
        return parameter;
    }
    if (isStatic()) {
        return staticText;
    }
    return isBool() ? (truth ? std::string("true") : std::string("false")) : std::to_string(number);
}

bool TypeValue::operator==(const TypeValue &other) const {
    if (kind != other.kind) {
        return false;
    }
    switch (kind) {
    case Kind::Int:
        return number == other.number;
    case Kind::Bool:
        return truth == other.truth;
    case Kind::Param:
        return parameter == other.parameter;
    case Kind::Static:
        return staticKind == other.staticKind && staticKey == other.staticKey;
    }
    return false;
}

} // namespace camel::core::type
