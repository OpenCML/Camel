// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "capture_analysis.h"

#include "camel/compile/gct/stream_read.h"
#include "camel/core/error/diagnostics/messages/semantic.h"

#include <algorithm>
#include <utility>

namespace camel::compile::typecheck {

using camel::core::error::SemanticDiag;

void CaptureAnalysis::pushFunction(const gct::Node *function, bool normal) {
    if (function == nullptr) {
        return;
    }
    owners_.push_back(function);
    if (normal) {
        ++functions_;
    }
}

void CaptureAnalysis::popFunction() {
    if (!owners_.empty()) {
        owners_.pop_back();
    }
}

const gct::Node *CaptureAnalysis::currentFunction() const {
    return owners_.empty() ? nullptr : owners_.back();
}

CaptureAnalysis::Isolation::Isolation(CaptureAnalysis &analysis)
    : analysis_(analysis), owners_(std::move(analysis_.owners_)) {
    analysis_.owners_.clear();
}

CaptureAnalysis::Isolation::~Isolation() { analysis_.owners_ = std::move(owners_); }

void CaptureAnalysis::declare(
    const void *declaration, const std::string &name, bool writable, camel::core::type::Type *type,
    camel::source::origin_id_t origin) {
    if (declaration == nullptr || name.empty()) {
        return;
    }
    CaptureBindingInfo info;
    info.owner                            = currentFunction();
    info.writable                         = writable;
    info.type                             = type;
    info.origin                           = origin;
    bindingsInfo_[Key{declaration, name}] = info;
}

void CaptureAnalysis::updateValue(
    const void *declaration, const std::string &name, camel::core::type::Type *type,
    camel::source::origin_id_t origin) {
    const auto found = bindingsInfo_.find(Key{declaration, name});
    if (found == bindingsInfo_.end()) {
        return;
    }
    // A write made by a nested body is a closure write, refused by the capture rule: it does not
    // move the value the name stands for. A top-level value is a module cell and keeps moving.
    if (found->second.owner != nullptr && found->second.owner != currentFunction()) {
        return;
    }
    if (type != nullptr) {
        found->second.type = type;
    }
    found->second.origin = origin;
}

const CaptureBindingInfo *
CaptureAnalysis::findInfo(const gct::TypedTree::Binding &binding, const std::string &name) const {
    if (binding.kind == gct::TypedTree::Binding::Kind::None || binding.declaration == nullptr ||
        name.empty()) {
        return nullptr;
    }
    const auto found = bindingsInfo_.find(Key{binding.declaration, name});
    return found == bindingsInfo_.end() ? nullptr : &found->second;
}

const CaptureBindingInfo *
CaptureAnalysis::find(const void *declaration, const std::string &name) const {
    if (declaration == nullptr || name.empty()) {
        return nullptr;
    }
    const auto found = bindingsInfo_.find(Key{declaration, name});
    return found == bindingsInfo_.end() ? nullptr : &found->second;
}

std::vector<const gct::Node *>
CaptureAnalysis::captureLayers(const CaptureBindingInfo &info) const {
    std::vector<const gct::Node *> layers;
    const gct::Node *current = currentFunction();
    if (current == nullptr) {
        return layers;
    }
    if (info.owner == nullptr) {
        // A top-level value is owned by no body: every body on the stack captures it.
        layers.assign(owners_.begin(), owners_.end());
        return layers;
    }
    if (info.owner == current) {
        return layers;
    }
    const auto owner = std::find(owners_.begin(), owners_.end(), info.owner);
    if (owner == owners_.end()) {
        // The declaration is not an enclosing body of the use: no capture relation this walk can
        // confirm. Leave it to the graph builder rather than guess.
        return layers;
    }
    layers.assign(owner + 1, owners_.end());
    return layers;
}

bool CaptureAnalysis::isCaptured(
    const gct::TypedTree::Binding &binding, const std::string &name) const {
    const CaptureBindingInfo *info = findInfo(binding, name);
    return info != nullptr && !captureLayers(*info).empty();
}

bool CaptureAnalysis::recordUse(
    const gct::TypedTree::Binding &binding, const std::string &name,
    camel::core::type::Type *useType, const camel::core::error::diagnostics_ptr_t &diagnostics,
    bool reportPublic, camel::core::type::Type *viewType, camel::source::origin_id_t viewOrigin) {
    const CaptureBindingInfo *info = findInfo(binding, name);
    if (info == nullptr) {
        return false;
    }
    const std::vector<const gct::Node *> layers = captureLayers(*info);
    if (layers.empty()) {
        return false;
    }
    ++uses_;
    capturedBindings_.insert(Key{binding.declaration, name});
    // The old builder reads the type and origin of the captured value node, or of its narrowed
    // copy in an arm. The caller passes that view when the use is narrowed; otherwise the
    // declaration's current value stands. A name whose value type the walk could not record
    // falls back to the use's own type.
    camel::core::type::Type *streamType =
        viewType != nullptr ? viewType : (info->type != nullptr ? info->type : useType);
    if (streamType == nullptr || !streamReadOnce(streamType)) {
        return true;
    }
    for (const gct::Node *layer : layers) {
        const LayerKey key{Key{binding.declaration, name}, layer};
        if (!reportedLayers_.insert(key).second) {
            continue;
        }
        ++streamCandidates_;
        ++streamReports_;
        const camel::source::origin_id_t mainOrigin =
            viewOrigin != camel::source::kInvalidOriginId ? viewOrigin : info->origin;
        const camel::core::error::Diagnostic &reported =
            diagnostics->of(SemanticDiag::StreamCaptured)
                .atOrigin(mainOrigin)
                .commit(streamType->toString());
        if (reportPublic && coverage_ != nullptr) {
            if (const auto index = diagnostics->findErrorIndex(reported)) {
                coverage_
                    ->registerStream(mainOrigin, name, streamType->toString(), diagnostics, *index);
            }
        }
    }
    return true;
}

bool CaptureAnalysis::noteWrite(
    CaptureWriteForm form, const gct::TypedTree::Binding &binding, const std::string &name,
    camel::source::origin_id_t at, camel::core::type::Type *valueType,
    const camel::core::error::diagnostics_ptr_t &diagnostics, bool reportPublic) {
    if (!binding.writable) {
        return false;
    }
    const CaptureBindingInfo *info = findInfo(binding, name);
    if (info == nullptr) {
        return false;
    }
    if (captureLayers(*info).empty()) {
        return false;
    }
    switch (form) {
    case CaptureWriteForm::Direct:
        ++directCandidates_;
        break;
    case CaptureWriteForm::Compound:
        ++compoundCandidates_;
        break;
    case CaptureWriteForm::Path:
        ++pathCandidates_;
        break;
    case CaptureWriteForm::VarArg:
        ++varArgCandidates_;
        break;
    }
    // The old builder exempts a top-level value and a write directly inside a decorated block.
    if (info->owner == nullptr) {
        return false;
    }
    if (const gct::Node *current = currentFunction();
        current != nullptr && current->decoratedBlock()) {
        return false;
    }
    // A stream capture is refused by the capture rule before the writable-name rule runs: the
    // old builder resolves the captured value first and reports StreamCaptured there. The
    // use's stream report already stands, so the write does not add a Closure for it.
    if (valueType != nullptr && streamReadOnce(valueType)) {
        return false;
    }
    const camel::core::error::Diagnostic &reported =
        diagnostics->of(SemanticDiag::ClosureAssignsCapturedName).atOrigin(at).commit(name);
    if (reportPublic && coverage_ != nullptr) {
        if (const auto index = diagnostics->findErrorIndex(reported)) {
            coverage_->registerWrite(at, name, diagnostics, *index);
        }
    }
    ++writeReports_;
    return true;
}

} // namespace camel::compile::typecheck