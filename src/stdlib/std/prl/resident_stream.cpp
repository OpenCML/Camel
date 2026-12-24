// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "resident_stream.h"

#include <utility>

namespace camel::execute {

namespace {

std::unique_ptr<camel::core::exec::StreamActivity>
wrapProducer(const ::Stream &, std::unique_ptr<camel::core::exec::StreamActivity> activity) {
    return std::make_unique<ResidentStreamActivity>(std::move(activity));
}

} // namespace

ResidentStreamScope::ResidentStreamScope() : previous_(producerActivityWrapper()) {
    setProducerActivityWrapper(&wrapProducer);
}

ResidentStreamScope::~ResidentStreamScope() { setProducerActivityWrapper(previous_); }

} // namespace camel::execute
