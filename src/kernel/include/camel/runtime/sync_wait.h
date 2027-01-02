// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Which kind one sync edge is: a chain link, a read waiting on the write it reads, or an inlined
 * body's code waiting on the statement before the call. It lives apart from the draft and the
 * resources tables because both answer `syncWaitOf` for it: the draft's edge writers and the chain
 * facts read the same enum without either header having to include the other.
 */

#pragma once

#include <cstdint>

namespace camel::runtime {

/// Which kind a sync edge `pred -> user` is, the one question about the edge's kind (model.cn.md
/// 5.2): `None` for the chain link of a statement or a GATE's wait on its block, `ReadOnWrite` for
/// a read waiting on a write it reads (resources.cn.md 7), `InlinedBody` for an effect, may-fault
/// node or chain-place GATE of a body an inline splice moved into the block waiting on the
/// statement written before the call (docs/design/evaluation/evaluation.cn.md 4).
enum class SyncWaitKind : std::uint8_t {
    None        = 0,
    ReadOnWrite = 1,
    InlinedBody = 2,
};

} // namespace camel::runtime
