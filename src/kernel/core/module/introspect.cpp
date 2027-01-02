// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/module/introspect.h"
#include "camel/core/resource_semantics.h"

#include "camel/core/operator_record.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/escape.h"
#include "camel/utils/log.h"

#include <algorithm>
#include <format>
#include <ostream>
#include <tuple>

namespace camel::core::module {

namespace {

/// A JSON list of strings, from a ", "-separated list (permissionsText).
std::string jsonList(std::string_view commaSeparated) {
    std::string out = "[";
    size_t start    = 0;
    while (start < commaSeparated.size()) {
        size_t end = commaSeparated.find(", ", start);
        end        = end == std::string_view::npos ? commaSeparated.size() : end;
        out += (out.size() > 1 ? "," : "") + jsonString(commaSeparated.substr(start, end - start));
        start = end + 2;
    }
    return out + "]";
}

/// The "semantics" member of an OPERATOR line (introspect.h).
std::string semanticsJson(const sem::OperatorSemantics &s) {
    const sem::NumericSemantics &n = s.numeric;
    std::string out                = "{\"key\":" + jsonString(s.key.toString()) +
                                     ",\"numeric\":" + jsonString(sem::numericClassName(n.cls));
    if (n.compute == type::TypeCode::Float32) {
        out += ",\"compute\":\"f32\"";
    } else if (n.compute == type::TypeCode::Float64) {
        out += ",\"compute\":\"f64\"";
    }
    if (n.cls == sem::NumericClass::Bounded) {
        out += std::format(",\"ulp\":{}", n.ulpBound);
    }
    out += ",\"sensitive_to\":" + jsonList(sem::permissionsText(n.sensitiveTo));
    std::string departures;
    for (const auto &[ieee, name] :
         {std::pair{n.specials.nans, "nans"},
          std::pair{n.specials.infinities, "infinities"},
          std::pair{n.specials.signedZeros, "signed_zeros"},
          std::pair{n.specials.subnormals, "subnormals"}}) {
        if (!ieee) {
            departures += (departures.empty() ? "" : ", ") + std::string(name);
        }
    }
    if (!departures.empty()) {
        out += ",\"not_ieee\":" + jsonList(departures);
    }
    if (s.faults) {
        std::string faults;
        for (const sem::FaultSpec &f : *s.faults) {
            faults += (faults.empty() ? "" : ", ") + std::string(sem::faultKindName(f.kind));
        }
        out += ",\"faults\":" + jsonList(faults);
    }
    if (s.indexing) {
        out += ",\"indexing\":true";
    }
    if (!s.laws.empty()) {
        std::string laws;
        for (const sem::ReductionLaw &law : s.laws) {
            laws += (laws.empty() ? "" : ", ") + law.name;
        }
        out += ",\"laws\":" + jsonList(laws);
    }
    if (s.resources) {
        out += ",\"resources\":" + jsonString(sem::toString(*s.resources));
    }
    if (s.definition) {
        // "library::function(norm 0, norm 1 = -1)": the function and how operands bind it.
        std::string params;
        for (const sem::DefinitionParam &p : s.definition->params) {
            params += std::format(
                "{}{} {}",
                params.empty() ? "" : ", ",
                p.kind == sem::DefinitionParam::Kind::Norm ? "norm" : "with",
                p.operand);
            if (p.fallback) {
                params +=
                    " = " + std::visit(
                                [](const auto &v) {
                                    if constexpr (std::is_same_v<std::decay_t<decltype(v)>, bool>) {
                                        return std::string(v ? "true" : "false");
                                    } else {
                                        return std::format("{}", v);
                                    }
                                },
                                *p.fallback);
            }
        }
        out += ",\"definition\":" +
               jsonString(
                   std::format("{}::{}({})", s.definition->module, s.definition->function, params));
    }
    return out + ",\"algorithm\":" + jsonString(n.algorithm) + "}";
}

// The overloads of one entity namespace as descriptions. A module's exported names and the
// operator groups it declares without exporting (its kernels) are read the same way; only the
// flag differs, and it is what the listing prints as "private": true.
void collectOperators(
    const Module &module, const entity_ns_ptr_t &ns, bool isPrivate, const OperatorTable &traits,
    std::vector<OperatorDescription> &result) {
    ns->forEach([&](const Reference &ref, const entity &ent) {
        if (!ent.isOperGroup() || !ent.operGroup()) {
            return;
        }
        for (const auto &[uri, resolver] : ent.operGroup()->resolvers()) {
            OperatorDescription d;
            d.module    = module.name();
            d.name      = ref.toString();
            d.uri       = uri;
            d.isPrivate = isPrivate;
            d.signature = resolver ? resolver->signature() : "";
            if (auto *fixed = dynamic_cast<type::StaticFuncTypeResolver *>(resolver.get())) {
                d.resolver  = "static";
                d.withCount = static_cast<int>(fixed->funcType()->withTypesCount());
                d.normCount = static_cast<int>(fixed->funcType()->normTypesCount());
            } else if (
                auto *dynamic = dynamic_cast<type::DynamicFuncTypeResolver *>(resolver.get())) {
                d.resolver  = "dynamic";
                d.withCount = dynamic->withCount();
                d.normCount = dynamic->normCount();
            } else if (
                auto *declared = dynamic_cast<type::DeclaredFuncTypeResolver *>(resolver.get())) {
                d.resolver = "declared";
                // A body-less declaration: the written signature says the parameter counts.
                // A list that ends in a pack follows its arguments: -1, as a computed rule's does.
                d.withCount = declared->funcType()->hasWithRest()
                                  ? -1
                                  : static_cast<int>(declared->withCount());
                d.normCount =
                    declared->funcType()->hasRest() ? -1 : static_cast<int>(declared->normCount());
            } else if (resolver != nullptr) {
                // A helper rule: a resolver assembled around another kind (the checked subscript,
                // the slice, the extent query), which is none of the three kinds above.
                d.resolver = "helper";
            }
            if (const auto id = traits.lookup(uri)) {
                d.semantics = traits.semantics(*id);
                d.effect    = traits.effectOf(*id);
            }
            result.push_back(std::move(d));
        }
    });
}

} // namespace

std::vector<OperatorDescription> describeOperators(const Module &module) {
    std::vector<OperatorDescription> result;
    const auto entities = module.nativeEntityNS();
    if (!entities) {
        return result;
    }
    const auto &traits = OperatorTable::instance();
    collectOperators(module, entities, false, traits, result);
    // A module's private operators are operators too: a kernel an `#impl` function runs is
    // declared body-less and registered by the compiler, and it is listed here marked private
    // (the reference checker reads the listing, so a kernel left out is a kernel nobody checks).
    if (const auto privateEntities = module.privateEntityNS()) {
        collectOperators(module, privateEntities, true, traits, result);
    }
    std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return std::tie(a.name, a.uri) < std::tie(b.name, b.uri);
    });
    return result;
}

/// One access as JSON: the class and name of the resource, what binds it, and the mode the
/// operator uses it in -- `read` or `write` (an access that both reads and writes is a write).
std::string accessJson(const sem::ResourceAccess &access) {
    std::string out = "{\"class\":" + jsonString(sem::resourceClassName(access.resource.cls));
    if (!access.resource.name.empty()) {
        out += ",\"name\":" + jsonString(access.resource.name);
    }
    switch (access.binding.kind) {
    case sem::ResourceBinding::Kind::Norm:
        out += std::format(",\"binding\":\"norm {}\"", access.binding.index);
        break;
    case sem::ResourceBinding::Kind::With:
        out += std::format(",\"binding\":\"with {}\"", access.binding.index);
        break;
    case sem::ResourceBinding::Kind::Capture:
        out += std::format(",\"binding\":\"capture {}\"", access.binding.index);
        break;
    case sem::ResourceBinding::Kind::Ambient:
        out += ",\"binding\":\"ambient\"";
        break;
    }
    out += ",\"mode\":" + jsonString(sem::accessModeName(access.mode));
    return out + "}";
}

/// An operand binding as the reference checker reads it: the kind of operand and its index.
std::string bindingText(const sem::ResourceBinding &binding) {
    switch (binding.kind) {
    case sem::ResourceBinding::Kind::Norm:
        return std::format("norm {}", binding.index);
    case sem::ResourceBinding::Kind::With:
        return std::format("with {}", binding.index);
    case sem::ResourceBinding::Kind::Capture:
        return std::format("capture {}", binding.index);
    case sem::ResourceBinding::Kind::Ambient:
        return "ambient";
    }
    return {};
}

/// The access list as JSON: the effect declaration, printed item by item so that a reader (and
/// the reference checker, `scripts/stdlib-reference.mjs --verify-ops`) can compare it with what a
/// `.cml` declaration writes in its `uses` clause.
std::string accessListJson(const std::vector<sem::ResourceAccess> &accesses) {
    std::string out = "[";
    for (size_t i = 0; i < accesses.size(); ++i) {
        out += (i == 0 ? "" : ",") + accessJson(accesses[i]);
    }
    return out + "]";
}

/// Whether the operator reaches outside the program, as the field `--ops` prints (design
/// principles 3.3): the operator record's own statement of it, and the semantics the operator was
/// declared with for one that has no record -- an operator nobody declared reaches outside.
bool reachOf(
    const std::optional<camel::core::OperId> &id, const camel::core::OperatorTable &traits) {
    if (!id) {
        return true;
    }
    if (const camel::ops::Record *record = traits.recordOf(*id); record != nullptr) {
        return record->external();
    }
    // The record reads `Undeclared` for an operator nobody stated anything about, which is the
    // conservative "reaches outside" (design principles 3.3).
    const sem::Effect effect = traits.effectOf(*id);
    return effect == sem::Effect::Effectful || effect == sem::Effect::Undeclared;
}

void dumpOperators(const std::vector<module_ptr_t> &modules, std::ostream &os) {
    const auto &traits = OperatorTable::instance();
    for (const auto &module : modules) {
        if (!module) {
            continue;
        }
        for (const OperatorDescription &d : describeOperators(*module)) {
            os << "OPERATOR {\"module\":" << jsonString(d.module.empty() ? "<builtin>" : d.module)
               << ",\"name\":" << jsonString(d.name) << ",\"uri\":" << jsonString(d.uri)
               << ",\"with\":" << d.withCount << ",\"norm\":" << d.normCount
               << ",\"purity\":" << jsonString(sem::effectName(d.effect))
               << ",\"signature\":" << jsonString(d.signature)
               << ",\"resolver\":" << jsonString(d.resolver);
            // The operand a function the operator runs is handed in: the declaration's `uses f`
            // names that function parameter, so the reference checker needs the binding itself.
            if (d.semantics != nullptr && d.semantics->resources &&
                !d.semantics->resources->functionSlots.empty()) {
                os << ",\"function_operand\":"
                   << jsonString(bindingText(d.semantics->resources->functionSlots.front()));
            }
            // The access list and the two facts derived from it and from the fault table: what the
            // operator touches (each item with its read or write mode) and whether that reaches
            // outside the program (design principles 3.3,
            // docs/design/operators/record.cn.md 1).
            const auto id       = traits.lookup(d.uri);
            const auto declared = traits.find(d.uri);
            const std::vector<sem::ResourceAccess> accesses =
                id ? traits.accessList(*id) : std::vector<sem::ResourceAccess>{};
            // The record's own copy of the statement: whether one exists at all, and whether it
            // states the `uses` clause. A reader that asks the record reads this, and an operator
            // whose two entrances both said nothing is the one to fill in -- the check
            // `test/cases/modules/oprecord_uses.py` lists them by these two fields.
            const camel::ops::Record *record = id ? traits.recordOf(*id) : nullptr;
            os << ",\"accesses\":" << accessListJson(accesses) << ",\"accesses_declared\":"
               << ((id && traits.declaresAccesses(*id)) ? "true" : "false")
               << ",\"record\":" << (record != nullptr ? "true" : "false") << ",\"uses_stated\":"
               << ((record != nullptr && record->uses.stated()) ? "true" : "false")
               // The record's own reading of the clause, beside the `purity` the declaration
               // states: a reader that asks the record and one that asks the table are reading
               // the same answer exactly while these two agree.
               << ",\"clause_pure\":" << ((record != nullptr && record->pure()) ? "true" : "false")
               << ",\"external\":" << (reachOf(*id, traits) ? "true" : "false") << ",\"may_fault\":"
               << ((!declared || declared->mayFault) ? "true" : "false")
               // What a cost function is told about this operator, and where that number comes
               // from: the record's statement, or the reader's default for a record that states
               // none. The two print differently, so a person reading this line does not have to
               // consult the record to know whether the operator said `1` or nobody did. A formula
               // is stated but has no single number without a call: `cost_formula` marks that, and
               // `cost` is then the reader's default rather than a value the record holds.
               << ",\"cost_stated\":"
               << ((record != nullptr && record->relativeCostIsStated()) ? "true" : "false")
               << ",\"cost_formula\":"
               << ((record != nullptr && record->relativeCostIsFormula()) ? "true" : "false")
               << ",\"cost\":"
               << (record != nullptr ? record->relativeCostStated().value_or(1.0) : 1.0);
            if (d.isPrivate) {
                os << ",\"private\":true";
            }
            if (d.semantics) {
                os << ",\"semantics\":" << semanticsJson(*d.semantics);
            }
            os << "}\n";
        }
    }
}

size_t warnUndeclaredOperatorTraits(const Module &module) {
    size_t count = 0;
    std::string names;
    for (const OperatorDescription &d : describeOperators(module)) {
        if (d.effect != sem::Effect::Undeclared) {
            continue;
        }
        ++count;
        if (count <= 8) {
            names += (names.empty() ? "" : ", ") + d.uri;
        }
    }
    if (count > 0) {
        // Not an error: an operator without a declaration is treated as having side effects,
        // which costs optimizations and never correctness (design principles 3.3).
        CAMEL_LOG_WARN_S(
            "Module",
            "Module '{}' does not declare whether {} of its operators are pure ({}{}); they are "
            "treated as having side effects. Declare each with OperatorTable::declare.",
            module.name(),
            count,
            names,
            count > 8 ? ", ..." : "");
    }
    return count;
}

} // namespace camel::core::module
