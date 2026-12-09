// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The alias and the macro a unit uses instead of the enum's own name: a unit that includes this
// header writes `switch` through the macro and names the kind through the alias, so its own text
// holds neither spelling and only the header names them.
#ifndef CAMEL_TEST_FIXTURE_NODE_KIND_ALIAS_H
#define CAMEL_TEST_FIXTURE_NODE_KIND_ALIAS_H

#include "kinds.h"

namespace fixture {
using K = camel::runtime::GCNodeKind;
}

#define FIXTURE_KIND_SWITCH(value) switch (value)

#endif