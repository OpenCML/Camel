// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/execute/stream_runtime.h"

namespace camel::execute {

/// Installs this thread's producer-segment wrapper for the duration of a prl run, and restores
/// the wrapper the thread had before. A stream producer opened by the bytecode run is then a
/// `ResidentStreamActivity`: the producer's rounds are a segment and the consumer's pulls pass
/// through the segment's bounded queue.
class ResidentStreamScope {
  public:
    ResidentStreamScope();
    ~ResidentStreamScope();

    ResidentStreamScope(const ResidentStreamScope &)            = delete;
    ResidentStreamScope &operator=(const ResidentStreamScope &) = delete;

  private:
    ProducerActivityWrapper previous_ = nullptr;
};

} // namespace camel::execute
