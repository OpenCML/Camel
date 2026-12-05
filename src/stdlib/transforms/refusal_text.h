// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * What a refused transform says, and how it is raised: the one place a refusal becomes a sentence
 * (`refusal_text.cpp`).
 *
 * A transform that cannot build the graph it was asked for answers with a record of where it
 * stopped (`WalkStop`, `walk_stop.h`) and an operator turns that record into the fault a reader
 * sees. The turn is one turn for every transform -- the same question, the same shape of sentence,
 * the same fault with the same site hint -- and the transform's own words are a table in the one
 * implementation. The transpose's record is a cause rather than a stop (`TransposeRefusal`), and
 * its sentences live in the same file for the same reason: a reader looking for what a refusal
 * will say has one place to look.
 */

#pragma once

#include "walk_stop.h"

#include <string>

namespace camel::transforms {

/// Which transform is saying a stop: the words are the transform's, and nothing else is.
enum class TransformName { Jvp, Split, Vmap };

/// The sentence a reader is told for a build that stopped, in `which`'s words.
std::string refusalText(TransformName which, const WalkStop &stop);

/// Raises the fault a stopped build raises: `refusalText`'s sentence, or the refusal's own sentence
/// when it has one, at the node that stopped the build. A build that recorded no place raises a
/// fault with no site hint, because there is nowhere else to point at.
[[noreturn]] void raiseRefusal(TransformName which, const WalkStop &stop);

} // namespace camel::transforms