// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <iosfwd>

namespace camel::core::context {
class Context;
}

namespace camel::core::module {
class UserDefinedModule;
}

namespace camel_cli {

/// `camel check-module`: reads the module's exported function resources, compares them with the
/// recorded interface baseline and reports one line per difference. The baseline is the tool's
/// own (separate from the module cache); a missing baseline is recorded from the current module.
int runCheckModule(
    camel::core::context::Context &context, const camel::core::module::UserDefinedModule &module,
    std::ostream &out, std::ostream &diagOut, bool jsonFormat);

} // namespace camel_cli
