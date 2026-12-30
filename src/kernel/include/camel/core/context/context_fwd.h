// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <memory>
#include <string>

namespace camel::core::module {
class Module;
}

namespace camel::core::context {

class Context;
class FrameActivities;

using context_ptr_t = std::shared_ptr<Context>;
using module_ptr_t  = std::shared_ptr<module::Module>;

/// The worker threads a run may use when nothing gave a number: the machine's core count, at least
/// 1. Reading it creates nothing.
size_t hardwareThreadCount();

/// How many `Context` objects are alive in this process right now. Read-only: it counts what the
/// constructor and the destructor do and changes nothing else, so a reading that builds a context
/// in a scope can tell whether that context was destroyed when the scope ended.
size_t liveContextCount() noexcept;

/// The module whose `load` is running on `context`, if any. A module registers its executors while
/// it loads, so this names the registration's owner: the name a protocol registered twice reports
/// beside the one that registered it first. Empty when there is none or when `context` is null.
std::string loadingModuleName(const Context *context);

/// The loop activities of `context`'s frames, or nullptr when `context` is null.
FrameActivities *frameActivities(const context_ptr_t &context);

} // namespace camel::core::context
