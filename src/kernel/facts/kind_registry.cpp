// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/facts/kind_registry.h"

namespace camel::fact_detail {

KindDirectory &kindDirectory() {
    static KindDirectory directory;
    return directory;
}

} // namespace camel::fact_detail