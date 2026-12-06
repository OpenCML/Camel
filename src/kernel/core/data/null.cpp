// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/data/null.h"

using namespace camel::core::type;

namespace camel::core::data {

NullData::NullData(type::Type *type) : Data(type != nullptr ? type : Type::Void()) {}

bool NullData::equals(const data_ptr_t &other) const {
    // `null` has no payload: it is the null of its own nullable type, and it is the same value as
    // another `null` only where that type is the same one -- the `null` of `int?` is not a value of
    // `f64?` (design principles 4.4, 5.1: a null is a compile-time constant of the `T?` it stands
    // in). Every value that is not a null is a different value.
    return other != nullptr && other->isNull() && type_->equals(other->type());
}

data_ptr_t NullData::clone(bool deep) const { return Data::null(type_); }

const std::string NullData::toString() const { return "null"; }

data_ptr_t NullData::convertTo(type::Type *type) {
    if (type->equals(type_)) {
        return Data::null(type_);
    }
    return nullptr;
}

} // namespace camel::core::data
