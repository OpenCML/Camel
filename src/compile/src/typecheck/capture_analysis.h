// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Capture analysis for the function bodies the type-checking walk reaches normally.
 *
 * A name a nested function body reads is captured from the body that declares it. The checker
 * records that use on the graph-construction records, and the same relation is what the
 * old graph builder refuses when the captured value is a stream or when a closure assigns a
 * captured writable name. This class carries the declaration side of that reading: which
 * function body owns a declaration, the value origin the name currently stands for, and the
 * (declaration, capturing function) pairs already reported.
 *
 * The normal walk feeds it, and so does a generic instance body the checker walks at its own
 * request (the checker's walk of the instance clone is the form's normal walk). Bodies the graph
 * builder still builds without a checker walk -- function norm parameters, rest, `constas`,
 * `with-rest`, head and open-rank bodies -- do not call it: their capture diagnostics stay with
 * the graph builder, and removing that fallback removes those reports with it.
 */

#pragma once

#include "camel/compile/gct/typed_tree.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/source/manager.h"
#include "camel/core/type/base.h"

#include "capture_coverage.h"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::typecheck {

/// The write form whose captured-name rule the checker is applying.
enum class CaptureWriteForm {
    Direct,
    Compound,
    Path,
    VarArg,
};

/// What the capture analysis knows about one declared name.
struct CaptureBindingInfo {
    const gct::Node *owner =
        nullptr; // the function body that declares it; null for a top-level value
    bool writable                     = false;
    camel::core::type::Type *type     = nullptr;
    camel::source::origin_id_t origin = camel::source::kInvalidOriginId;
};

class CaptureAnalysis {
  public:
    void pushFunction(const gct::Node *function, bool normal);
    void popFunction();
    const gct::Node *currentFunction() const;

    /// Holds the owner stack empty for a body that is its own lexical root: a generic instance
    /// body is declared where its template is, not inside the caller that asked for the
    /// instantiation, so the caller must not stand below it as an enclosing function. The saved
    /// stack is restored when the guard ends; an instance's own nested closures still report the
    /// instance and the closures as their layers.
    class Isolation {
      public:
        explicit Isolation(CaptureAnalysis &analysis);
        ~Isolation();
        Isolation(const Isolation &)            = delete;
        Isolation &operator=(const Isolation &) = delete;

      private:
        CaptureAnalysis &analysis_;
        std::vector<const gct::Node *> owners_;
    };

    /// A declaration made by the normal walk (a binding, a parameter, a loop name, a case name).
    void declare(
        const void *declaration, const std::string &name, bool writable,
        camel::core::type::Type *type, camel::source::origin_id_t origin);

    /// A plain write of a `var` the normal walk is in: its current value origin moves to the
    /// written value. A write made by a nested body (a captured name) does not move it.
    void updateValue(
        const void *declaration, const std::string &name, camel::core::type::Type *type,
        camel::source::origin_id_t origin);

    const CaptureBindingInfo *find(const void *declaration, const std::string &name) const;

    /// Whether a use of the declaration is captured: the use is in another function body below
    /// the one that declares the name, and the declaration lies on the current body stack.
    bool isCaptured(const gct::TypedTree::Binding &binding, const std::string &name) const;

    /// Record one use of a captured declaration: increment the use count, mark the distinct
    /// binding, and report each capture layer once when the captured value is a stream. The
    /// captured value's current type and origin are used; a null test's narrowed view is the
    /// old builder's narrowed copy, so the caller passes that view's type and the test subject's
    /// origin as `viewType`/`viewOrigin`, and they stand for the value here. `useType` stands in
    /// only when the walk could not record a value type and there is no narrowed view. Returns
    /// whether the use is captured (the caller then marks the use record's `captured`).
    bool recordUse(
        const gct::TypedTree::Binding &binding, const std::string &name,
        camel::core::type::Type *useType, const camel::core::error::diagnostics_ptr_t &diagnostics,
        bool reportPublic, camel::core::type::Type *viewType = nullptr,
        camel::source::origin_id_t viewOrigin = camel::source::kInvalidOriginId);

    /// Apply the closure-write rule at a point the walk has confirmed reaches the old builder's
    /// captured-name check: a captured writable name, not a top-level value, not a write directly
    /// inside a decorated block, and not a stream (a stream capture is reported by recordUse).
    /// Returns whether a ClosureAssignsCapturedName was reported.
    bool noteWrite(
        CaptureWriteForm form, const gct::TypedTree::Binding &binding, const std::string &name,
        camel::source::origin_id_t at, camel::core::type::Type *valueType,
        const camel::core::error::diagnostics_ptr_t &diagnostics, bool reportPublic);

    void setCoverage(CaptureCoverage *coverage) { coverage_ = coverage; }

    std::size_t functions() const { return functions_; }
    std::size_t uses() const { return uses_; }
    std::size_t bindings() const { return capturedBindings_.size(); }
    std::size_t streamCandidates() const { return streamCandidates_; }
    std::size_t streamReports() const { return streamReports_; }
    std::size_t directCandidates() const { return directCandidates_; }
    std::size_t compoundCandidates() const { return compoundCandidates_; }
    std::size_t pathCandidates() const { return pathCandidates_; }
    std::size_t varArgCandidates() const { return varArgCandidates_; }
    std::size_t writeReports() const { return writeReports_; }

  private:
    struct Key {
        const void *declaration = nullptr;
        std::string name;
        bool operator==(const Key &other) const {
            return declaration == other.declaration && name == other.name;
        }
    };
    struct KeyHash {
        std::size_t operator()(const Key &key) const {
            const std::size_t first  = std::hash<const void *>{}(key.declaration);
            const std::size_t second = std::hash<std::string>{}(key.name);
            return first ^ (second + 0x9e3779b97f4a7c15ULL + (first << 6) + (first >> 2));
        }
    };
    struct LayerKey {
        Key binding;
        const gct::Node *layer = nullptr;
        bool operator==(const LayerKey &other) const {
            return binding == other.binding && layer == other.layer;
        }
    };
    struct LayerHash {
        std::size_t operator()(const LayerKey &key) const {
            const std::size_t first  = KeyHash{}(key.binding);
            const std::size_t second = std::hash<const gct::Node *>{}(key.layer);
            return first ^ (second + 0x9e3779b97f4a7c15ULL + (first << 6) + (first >> 2));
        }
    };

    const CaptureBindingInfo *
    findInfo(const gct::TypedTree::Binding &binding, const std::string &name) const;
    std::vector<const gct::Node *> captureLayers(const CaptureBindingInfo &info) const;

    std::vector<const gct::Node *> owners_;
    CaptureCoverage *coverage_ = nullptr;
    std::unordered_map<Key, CaptureBindingInfo, KeyHash> bindingsInfo_;
    std::unordered_set<Key, KeyHash> capturedBindings_;
    std::unordered_set<LayerKey, LayerHash> reportedLayers_;
    std::size_t functions_          = 0;
    std::size_t uses_               = 0;
    std::size_t streamCandidates_   = 0;
    std::size_t streamReports_      = 0;
    std::size_t directCandidates_   = 0;
    std::size_t compoundCandidates_ = 0;
    std::size_t pathCandidates_     = 0;
    std::size_t varArgCandidates_   = 0;
    std::size_t writeReports_       = 0;
};

} // namespace camel::compile::typecheck