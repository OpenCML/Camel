// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Where a transform's build stopped, and why: one record for all of them.
 *
 * Every transform that builds a graph out of another one (`jvp`, `split`, `vmap`, and the cut a
 * transpose reads) stops the same way: at a node of the function it was reading, with what the
 * node is, and with the reason it could not be built. The record is one type because the reader's
 * question is one question -- what stopped it, where, and what was it doing -- whatever transform
 * was asked; a build that answered `nullptr` without it would leave the log string as the caller's
 * only account of why.
 *
 * `asked` and `found` are the reading of the rule set up to the stop (a ruleset that is written is
 * not a ruleset that is used), and `sentence` is the whole sentence a refusal has of its own, for
 * the stops whose reason is not the construct-and-why pair: a recursion the cut does not enter
 * names the shape and says what to write instead, and the sentence is the language's, not the
 * caller's.
 */

#pragma once

#include "camel/core/source/ids.h"

#include <cstddef>
#include <string>

namespace camel::transforms {

/// Where and why a walk stopped, and what the rule set was asked up to there.
struct WalkStop {
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
    std::string uri;
    std::string why;
    std::string construct;
    size_t asked = 0;
    size_t found = 0;
    /// The whole sentence the reader is told, when the refusal has one of its own; empty when the
    /// construct and the reason are what is said.
    std::string sentence;
};

} // namespace camel::transforms