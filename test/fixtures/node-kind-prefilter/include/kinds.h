// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The stored-kind enum a fixture unit may reach only through a header: the prefilter has to read
// the include closure to know that this unit can hold a switch over it.
#ifndef CAMEL_TEST_FIXTURE_NODE_KIND_KINDS_H
#define CAMEL_TEST_FIXTURE_NODE_KIND_KINDS_H

namespace camel::runtime {
enum class GCNodeKind { Value, Wall, Dead, Program };
}

#endif