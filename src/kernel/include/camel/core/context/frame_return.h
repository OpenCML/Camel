// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/frame.h"

namespace camel::core::context {

/// A frame is about to give its held counts back: wait for the chains that were offered on it
/// before its slots and the values they hold go back. The scheduler that offered those chains
/// installs the wait for the thread that runs the frame; with no chains installed (std::fvm,
/// std::nvm, std::jit, or a thread between activations) there is nothing to wait for.
using FrameReturnWait = void (*)(void *host, Frame *frame);

inline thread_local FrameReturnWait frameReturnWait = nullptr;
inline thread_local void *frameReturnWaitHost       = nullptr;

struct FrameReturnWaitScope {
    FrameReturnWaitScope(FrameReturnWait wait, void *host) noexcept
        : saved_(frameReturnWait), savedHost_(frameReturnWaitHost) {
        frameReturnWait     = wait;
        frameReturnWaitHost = host;
    }
    ~FrameReturnWaitScope() {
        frameReturnWait     = saved_;
        frameReturnWaitHost = savedHost_;
    }
    FrameReturnWaitScope(const FrameReturnWaitScope &)            = delete;
    FrameReturnWaitScope &operator=(const FrameReturnWaitScope &) = delete;

  private:
    FrameReturnWait saved_;
    void *savedHost_;
};

inline void waitForFrameChains(Frame *frame) noexcept {
    if (frame != nullptr && frameReturnWait != nullptr) {
        frameReturnWait(frameReturnWaitHost, frame);
    }
}

} // namespace camel::core::context