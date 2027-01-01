// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A draft's own fields (`docs/design/graph-editing/edit.cn.md` 3,
 * `docs/reference/graph.cn.md` 5.1).
 *
 * `d.exit` is the node the draft's graph hands out and `d.ports` the ordinary parameter ports: the
 * two things an edit block reads and writes by path assignment. A draft is a `Draft<F>` handle, not
 * the graph the block committed (`Graph`): the type says which one it is
 * (`OtherType::isGraphDraft`), and this header is the one place the compiler names the fields and
 * asks that question. The checker and the graph builder both call it, so a field a program reads
 * and a field the builder emits for it cannot drift apart.
 */

#pragma once

#include "camel/core/type/base.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"

#include <optional>
#include <string_view>

namespace camel::compile {

/// A place a draft-field write names: the exit node, the whole port list, or one place of the list
/// (`d.ports[i]`).
enum class DraftField { Exit, Ports, Port };

/// The field a member name of a draft is, if it is one of the draft's own fields.
inline std::optional<DraftField> draftFieldOf(std::string_view key) {
    if (key == "exit") {
        return DraftField::Exit;
    }
    if (key == "ports") {
        return DraftField::Ports;
    }
    return std::nullopt;
}

/// Whether `type` is a draft (`Draft<F>`), and not a published graph or another handle.
inline bool isDraftHandleType(const camel::core::type::Type *type) {
    return camel::core::type::isGraphDraftType(type);
}

/// The type of a draft field: `Node` for the exit and one place of the port list, `Node[]` for the
/// port list. The graph module's native `Node` is the type its declarations give these operators,
/// and the module is loaded wherever a draft is a value of the program; nullptr when the program
/// has no graph module, which leaves the field to the builder.
inline camel::core::type::Type *draftFieldType(DraftField field) {
    camel::core::type::Type *node = camel::core::type::findNativeType("graph", "Node");
    if (node == nullptr) {
        return nullptr;
    }
    if (field == DraftField::Ports) {
        return camel::core::type::ArrayType::create(node);
    }
    return node;
}

} // namespace camel::compile
