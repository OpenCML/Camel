// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One resolution of a written name, for the two front ends that read names: the type builder
 * (`gct`) and the graph builder (`gir`). The rows of precedence are `name_layers.h`'s table and
 * are walked by `NameResolver::resolve`; each chain answers a row from its own tables. This file
 * carries what a resolution records for the later steps: the declaration it names, the row that
 * answered it, every candidate of an overload set, and -- where the lookup can name a thing but
 * not yet its declaration -- which of those gaps it is.
 *
 * The record is an observation of a lookup that already happened; it decides nothing. A row that
 * holds several candidates and cannot tell them apart is still reported by `name_layers.h`.
 */

#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "camel/compile/gct/tree.h"
#include "camel/core/source/ids.h"
#include "name_layers.h"

namespace camel::core::type {
class FunctionType;
}

namespace camel::compile {

/// What a declaration is, as a resolved name names it.
enum class NameKind : unsigned char {
    Unknown,
    Value,
    Function,
    Generic,
    Operator,
    Decorated,
    /// Several declarations of one name: `candidates` holds each of them.
    OverloadSet,
    Type,
    TypeFunction,
    /// A namespace of this module a `using namespace` opened. It has no declaration of its own:
    /// the name is read again from the module's head (`openedName`).
    Namespace,
};

/// A thing the lookup can name but cannot record as one declaration yet. `ParameterOrLet` and
/// `SsaCurrentValue` are scopes' bindings, whose declaration is a node value and not a semantic
/// declaration; `LazyGraphInstance` is a function or top-level value whose graph is built on
/// demand, so the declaration is known but the instance is not; `OpenedNamespace` is a name read
/// again; `ImportWithoutExport` is a name an import promises and the imported module does not
/// export; `Unresolved` is a name no row has. `None` means the binding is complete.
enum class NameGap : unsigned char {
    None,
    ParameterOrLet,
    SsaCurrentValue,
    LazyGraphInstance,
    OpenedNamespace,
    ImportWithoutExport,
    Unresolved,
};

/// One declaration a name stands for. `declaration` points at the declaration itself (a `Type`,
/// the `TypeFunctionType` it is, a compile graph, a generic template, an operator rule, or a
/// top-level declaration through the opaque pointer the export carries); it is null when the
/// name has no declaration of its own (a gap). The three fields after it give a call selector
/// what it needs without reading a builder's tables: the function signature (its result type
/// included), the parameter defaults, and the `when` condition, each when the declaration has
/// one. For a function or generic candidate the signature is its declared function type; for
/// an operator rule it is the signature the rule accepts (`fixedSignature`, else the declared or
/// grafted form). `defaults` and `when` point at the declaration's `GCT::Tree` records and are
/// null for a candidate with none (a rule, or a function outside a tree this builder holds).
struct NameBinding {
    NameKind kind                                                = NameKind::Unknown;
    const void *declaration                                      = nullptr;
    NameRow layer                                                = NameRow::Local;
    const camel::core::type::FunctionType *signature             = nullptr;
    const camel::compile::gct::Tree::ParameterDefaults *defaults = nullptr;
    const camel::compile::gct::Tree::WhenClause *when            = nullptr;
};

/// What one written name resolved to: its declaration (or the candidates of an overload set),
/// the row that answered it, and the gap when the lookup stopped short of a declaration.
struct NameResolution {
    NameKind kind           = NameKind::Unknown;
    const void *declaration = nullptr;
    NameRow layer           = NameRow::Local;
    std::vector<NameBinding> candidates;
    /// A namespace of this module `using namespace` opened, for a `Namespace` resolution.
    std::string openedName;
    NameGap gap = NameGap::None;
    /// Whether a row held the name at all. False for a name no row has; a gap can be held.
    bool holds = false;
};

/// One lookup, keyed by the source occurrence it was written at.
struct ResolvedName {
    camel::source::origin_id_t occurrence = 0;
    NameResolution resolution;
};

/// The one walk of the name rows, and the one list of resolutions a builder records. Both chains
/// use `resolve`; `name_layers.h` keeps the row order and the several-candidates report.
class NameResolver {
  public:
    /// Asks the rows from `first` on, in `name_layers.h`'s order, and reports a name that means
    /// several things where the table decides it. A chain's probe answers a row from its own
    /// tables; it does not walk the rows or word an ambiguity.
    template <typename Result, typename Probe, typename Diags, typename Position>
    static RowAnswer<Result> resolve(
        NameRow first, Probe &&probe, Diags &diags, const std::string &written,
        Position &&position) {
        return answerOrReportAmbiguous(
            firstRowHolding<Result>(rowsFrom(first), std::forward<Probe>(probe)),
            diags,
            written,
            std::forward<Position>(position));
    }

    void record(camel::source::origin_id_t occurrence, NameResolution resolution) {
        records_.push_back(ResolvedName{occurrence, std::move(resolution)});
    }
    /// Replaces the last resolution recorded at `occurrence`, for a lookup whose candidates are
    /// assembled after the row answered (`builtinLayerNamed`). The use point still has one record.
    void replace(camel::source::origin_id_t occurrence, NameResolution resolution) {
        for (auto it = records_.rbegin(); it != records_.rend(); ++it) {
            if (it->occurrence == occurrence) {
                it->resolution = std::move(resolution);
                return;
            }
        }
        records_.push_back(ResolvedName{occurrence, std::move(resolution)});
    }
    const std::vector<ResolvedName> &records() const { return records_; }
    /// The last resolution recorded at `occurrence`, for a reader that asks by use point rather
    /// than walking every record. Null when the occurrence was not resolved.
    const NameResolution *latestAt(camel::source::origin_id_t occurrence) const {
        for (auto it = records_.rbegin(); it != records_.rend(); ++it) {
            if (it->occurrence == occurrence) {
                return &it->resolution;
            }
        }
        return nullptr;
    }

  private:
    std::vector<ResolvedName> records_;
};

/// `a::b` joined from a path and a name.
inline std::string
joinedName(const std::vector<std::string> &path, size_t depth, const std::string &name) {
    std::string out;
    for (size_t i = 0; i < depth; ++i) {
        out += path[i] + "::";
    }
    return out + name;
}

} // namespace camel::compile