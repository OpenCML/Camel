// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "capture_origin.h"

#include "camel/compile/gct/node.h"
#include "camel/core/context/context.h"
#include "camel/core/module/module.h"

#include <algorithm>

namespace camel::compile::typecheck {

std::vector<camel::source::origin_id_t>
parameterOrigins(const camel::core::module::Module &module, const gct::Node *function) {
    std::vector<camel::source::origin_id_t> origins;
    if (function == nullptr) {
        return origins;
    }
    const auto &context      = module.context();
    const auto sourceContext = context != nullptr ? context->sourceContext() : nullptr;
    if (sourceContext == nullptr) {
        return origins;
    }
    // Mirrors Builder::parameterPortOrigins: follow the derivation chain from the declaration
    // node and take the first bundle that numbers its parameters.
    camel::source::origin_id_t origin = function->origin();
    for (int hop = 0; hop < 8 && origin != camel::source::kInvalidOriginId; ++hop) {
        for (const camel::source::SemanticBundle *bundle :
             {sourceContext->gctSemantic(origin), sourceContext->astSemantic(origin)}) {
            if (bundle == nullptr) {
                continue;
            }
            for (const camel::source::SemanticPart &part : bundle->parts) {
                if (part.role != camel::source::SemanticRole::Parameter || part.slot < 0) {
                    continue;
                }
                const size_t slot = static_cast<size_t>(part.slot);
                if (origins.size() <= slot) {
                    origins.resize(slot + 1, camel::source::kInvalidOriginId);
                }
                if (origins[slot] == camel::source::kInvalidOriginId) {
                    origins[slot] = part.origin;
                }
            }
        }
        if (!origins.empty()) {
            return origins;
        }
        const camel::source::OriginRecord *record = sourceContext->origin(origin);
        origin = record != nullptr ? record->parent : camel::source::kInvalidOriginId;
    }
    return origins;
}

camel::source::origin_id_t
callExpressionOrigin(const camel::core::module::Module &module, const gct::Node *call) {
    if (call == nullptr) {
        return camel::source::kInvalidOriginId;
    }
    const auto &context      = module.context();
    const auto sourceContext = context != nullptr ? context->sourceContext() : nullptr;
    if (sourceContext == nullptr) {
        return call->origin();
    }
    // Mirrors callExpressionSpan: the call node's own origin covers its argument list, and the
    // whole call adds its children's spans. Only the first file takes part.
    camel::source::source_file_id_t fileId = camel::source::kInvalidSourceFileId;
    size_t start = 0, end = 0;
    const auto cover = [&](const gct::Node *node) {
        if (node == nullptr) {
            return;
        }
        const camel::source::OriginRecord *record = sourceContext->origin(node->origin());
        const camel::source::SourceSpan *span =
            record != nullptr ? sourceContext->span(record->primarySpan) : nullptr;
        if (span == nullptr || !span->valid() || span->endOffset <= span->startOffset) {
            return;
        }
        if (fileId == camel::source::kInvalidSourceFileId) {
            fileId = span->fileId;
            start  = span->startOffset;
            end    = span->endOffset;
        } else if (fileId == span->fileId) {
            start = std::min(start, span->startOffset);
            end   = std::max(end, span->endOffset);
        }
    };
    cover(call);
    for (size_t i = 0; i < call->size(); ++i) {
        cover(call->at(i));
    }
    if (fileId == camel::source::kInvalidSourceFileId) {
        return call->origin();
    }
    const camel::source::span_id_t span = sourceContext->createSpan(fileId, start, end);
    if (span == camel::source::kInvalidSpanId) {
        return call->origin();
    }
    return sourceContext->createOrigin(
        span,
        camel::source::OriginStage::GCT,
        camel::source::OriginKind::GctNode,
        "typecheck.capture.call");
}

} // namespace camel::compile::typecheck