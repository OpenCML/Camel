// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

namespace camel::core::context {
class Context;
}
class ArgsView;

namespace camel::core::sem {

/// What a call that does not answer where it is written asks the runtime to hold.
///
/// An operator declared `arrivesLater` is not a blocking kernel on a scheduler that can stop: the
/// scheduler asks this declaration for the request the node waits on, registers it with the
/// runtime's table, and completes the node when the table takes the arrival. The request is the
/// value the operator's own declaration can state without running its kernel; a kernel that
/// answers at once has no request and must not declare `arrivesLater`.
struct ArrivalRequest {
    /// The moment the wait ends: seconds on the run's clock, the unit `now()` reads. The table
    /// only promises the answer is not earlier than this.
    double deadline = 0.0;
};

/// Reads the arrival request of one call. `with` and `norm` are the call's own views, in the same
/// order and with the same values its kernel receives; a declaration that cannot form a request
/// raises the same fault its kernel would (for `time:until`, `InvalidArgument` for a moment that
/// is not a finite number). Returns false when the call has no request and must run its kernel.
using ArrivalHook = bool (*)(
    ArgsView &with, ArgsView &norm, camel::core::context::Context &ctx, ArrivalRequest &request);

} // namespace camel::core::sem