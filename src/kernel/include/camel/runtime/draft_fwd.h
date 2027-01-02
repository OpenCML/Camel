// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/// The draft name without the draft: the declarations that name a GraphDraft without reading it.
///
/// A file that only hands a draft on (a pointer, a reference, a result type) or names it in a
/// signature takes this header; one that reads its nodes or edits it takes
/// `camel/runtime/draft.h`.

#pragma once

#include "camel/core/node_ref.h"

namespace camel::runtime {

class GraphDraft;
class GraphTransaction;

} // namespace camel::runtime
