// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The tag registry and the storage of declaration tags (camel/core/tags.h).
 *
 * The registry interns one Decl per machine key: the declaring module's identity and the name
 * alone, so two modules of one name each have their own tag; a core or C++ tag, which has no
 * machine key, keeps its display name as the key. Everything the compiler needs about a
 * tag is there before a `#` use is resolved: where it may be written, its parameters, whether
 * it is an alias group, which passes read it, and for `on nodes` the attribute key (and, for
 * a C++ module, the value builder of the decorator form).
 *
 * Declaration tags live on the module that declares the function, type or field. A module is
 * the identity of its declarations (design principles 9.2: "标签属于声明（名字）"), and it is
 * what survives compilation into the runtime program, so a pass reads them with
 * ofDeclaration/ofField without touching the graph layout.
 */

#include "camel/core/tags.h"

#include "camel/core/data/composite/struct.h"
#include "camel/core/data/primary.h"
#include "camel/core/type/text.h"

#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <unordered_map>
#include <utility>

#include "camel/core/module/module.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/operator_table.h"
#include "camel/runtime/draft.h"
#include "camel/runtime/graph.h"

namespace camel::core::tag {

namespace {

struct Registry {
    std::shared_mutex mutex;
    // A deque: a Decl keeps its address when more are added, so get() may hand it out while
    // another thread declares.
    std::deque<Decl> decls{Decl{}};
    // The filing keys: a tag of a module under its machine key, a core or C++ tag under its
    // display name.
    std::unordered_map<std::string, TagId> ids;
    // The display names (`module::ident`), each to the first declaration that took it: the
    // lookup a reader by written name makes (the core's tags, a standard tag named by its
    // module). Two same-named modules' tags share one display name and are told apart by their
    // ids and by `byAttr`, never by this map.
    std::unordered_map<std::string, TagId> byName;
    // The attribute key each tag stores its facts under, by the key itself: the facts of a key
    // belong to the tag it was made for, never to a name two tags may share.
    std::unordered_map<attr::AttrKey, TagId> byAttr;
};

Registry &registry() {
    static Registry r;
    return r;
}

// The tags declareStandardTags registered: the names of the core, which `camel inspect --tags`
// lists apart from what a program's modules declare.
std::vector<TagId> &standardTagIds() {
    static std::vector<TagId> ids;
    return ids;
}

std::string qualified(std::string_view module, std::string_view ident) {
    if (module.empty()) {
        return std::string(ident);
    }
    return std::string(module) + "::" + std::string(ident);
}

} // namespace

void declareStandardTags() {
    static std::once_flag once;
    std::call_once(once, [] {
        std::vector<TagId> &standard = standardTagIds();
        const auto add =
            [&standard](const char *name, sem::PermissionMask permission, Positions on) {
                Decl decl;
                decl.name       = name;
                decl.ident      = name;
                decl.on         = on;
                decl.permission = permission;
                standard.push_back(declare(std::move(decl)));
            };
        const Positions on = Nodes;
        add("reassociate", sem::kReassociate, on);
        add("contract", sem::kContract, on);
        add("approx_math", sem::kApproxMath, on);
        add("change_precision", sem::kChangePrecision, on);
        add("no_nans", sem::kNoNans, on);
        add("no_infs", sem::kNoInfs, on);
        add("no_signed_zeros", sem::kNoSignedZeros, on);
        add("flush_subnormals", sem::kFlushSubnormals, on);
        add("nondeterministic", sem::kNonDeterministic, on);
        // `refine_accuracy` (rewrite 8.10): a rewrite may replace a form with one whose error is
        // not larger, even though the bits change. Not granted by default; `#strict` revokes it
        // with every other permission.
        add("refine_accuracy", sem::kRefineAccuracy, on);
        // `finite_math` is the group of the four assumptions (design principles 8.2), not a
        // permission of its own.
        Decl finite;
        finite.name    = "finite_math";
        finite.ident   = "finite_math";
        finite.on      = on;
        finite.aliases = {
            Reference("no_nans"),
            Reference("no_infs"),
            Reference("no_signed_zeros"),
            Reference("flush_subnormals")};
        standard.push_back(declare(std::move(finite)));
        // `strict` (design principles 8.4): the function or block it marks uses no permission at
        // all, the default grants of 7.3 included. It is a tag, not a permission: it grants no
        // bit, and it is the one tag whose meaning is that the effective set is empty (see
        // effectivePermissions).
        Decl strict;
        strict.name  = "strict";
        strict.ident = "strict";
        strict.on    = static_cast<Positions>(Func | Nodes);
        standard.push_back(declare(std::move(strict)));
        // `from`: the carrier of the `from 'module:name'` clause a declaration without a body
        // writes (design principles 9.4). The clause is one fact of the declaration; the graph
        // builder lowers it to a use of this name, and the declaration's readers read that one
        // use (`Builder::nativeOperatorUri`, the name table, the pass declarations). The name is
        // a keyword, so `#from` cannot be written; it is not listed among the standard tags a
        // program reads.
        Decl from;
        from.name   = "from";
        from.ident  = "from";
        from.on     = Func;
        from.params = {{"uri", "string"}};
        (void)declare(std::move(from));

        // `impl<f>` (design principles 8.8): the Camel body of the function is its semantics,
        // and the body-less declaration `f` of the same module is the operator that runs it.
        // f is a kernel, not a value: a body-less declaration has no function value, so the
        // argument is the name as written, not an expression. A standard tag, so no import.
        // No pass reads the tag: the graph builder resolves it (a call goes to the kernel, a
        // consumer that asks for the body gets the semantic graph).
        Decl impl;
        impl.name         = "impl";
        impl.ident        = "impl";
        impl.on           = Func;
        impl.names        = true;
        impl.namesAreTags = false;
        impl.params       = {{"kernel", "string"}};
        standard.push_back(declare(std::move(impl)));

        // `macro` (design principles 9.8): the function may be evaluated ahead of time by the
        // `std::macro` pass, which materialises the result as a constant of the graph. It is a
        // standard tag, so a program writes it without an import. The pass is optional: without
        // it the function is an ordinary function, so the tag names no reader.
        Decl macro;
        macro.name  = "macro";
        macro.ident = "macro";
        macro.on    = Func;
        standard.push_back(declare(std::move(macro)));

        // `#independent` on a function: its elements do not depend on each other (design
        // principles 4.2), so a scheduler may run its element calls at once. The fact is on
        // the declaration and, through markIndependentElements, on the graph's exit node.
        Decl independent;
        independent.name  = "independent";
        independent.ident = "independent";
        independent.on    = Func;
        standard.push_back(declare(std::move(independent)));

        // `#jit` on a function (the jit-compile plan): its calls are what the `jit::compile` pass
        // replaces with `jit:exec` nodes, which run the function's machine code compiled by the
        // same entry `std::jit` uses. A standard tag, so a program writes it without an import. It
        // is a declaration fact only -- what a call to the function becomes is the pass's rewrite,
        // not this record's -- and, like `#on`, a pipeline that holds no `jit::compile` warns that
        // the label has no reader (design principles 9.6) rather than pretending the code was
        // compiled.
        Decl jit;
        jit.name  = "jit";
        jit.ident = "jit";
        jit.on    = Func;
        standard.push_back(declare(std::move(jit)));

        // `#recompute` on a function (design principles 12.1): a call of it stores no residual
        // across a derivative's cut and is computed again on the backward pass from what the cut
        // carries. It is a standard tag, so a program writes it without an import, and it is a
        // declaration fact only: what changes is the cut `split` leaves, which is the transform's
        // reading, not a mark beside it. The tag says how a call runs, never what it computes.
        Decl recompute;
        recompute.name  = "recompute";
        recompute.ident = "recompute";
        recompute.on    = Func;
        standard.push_back(declare(std::move(recompute)));

        // The place a function, block or namespace block runs on (design principles 13.7,
        // docs/design/targets/gpu/placement.cn.md): a standard tag over a compile-time `Place`
        // value. The fact is the tuple `(kind, index)`, the two fields of `Place`; the kernel
        // carries the generic tuple and the library that defines a place claims it. The inner
        // value wins where scopes nest; two different values on one node are refused
        // (`TagValueConflict`).
        const attr::AttrKey onKey = attr::registerKey(
            "on",
            attr::KeySpec{
                attr::ValueKind::Tuple,
                attr::rules::inner(),
                attr::rules::equalOnly(),
            });
        const auto onValue =
            [](std::span<const data::data_ptr_t> args) -> std::optional<attr::AttrValueId> {
            if (args.size() != 1 || args.front() == nullptr) {
                return std::nullopt;
            }
            const auto place = std::dynamic_pointer_cast<data::StructData>(args.front());
            if (place == nullptr) {
                return std::nullopt;
            }
            const auto kind  = std::dynamic_pointer_cast<data::StringData>(place->get("kind"));
            const auto index = place->get("index");
            if (kind == nullptr || index == nullptr) {
                return std::nullopt;
            }
            int64_t at = 0;
            if (const auto int32 = std::dynamic_pointer_cast<data::IntData>(index)) {
                at = int32->data();
            } else if (const auto int64 = std::dynamic_pointer_cast<data::LongData>(index)) {
                at = int64->data();
            } else {
                return std::nullopt;
            }
            const attr::AttrValueId items[] = {attr::symbol(kind->data()), attr::integer(at)};
            return attr::tuple(items);
        };
        // `#on(place)`: the function, block or namespace block it marks is asked to run at
        // `place`. It is a standard tag, so the placement label needs no import; the fact is on
        // the declaration and on every node written in the scope. Written before a namespace
        // block it holds for the declarations of the block, and a fact written on a function
        // itself overrides it (the inner value wins). `tiles::compile` claims the scopes of the
        // places its library defines.
        Decl placeTag;
        placeTag.name   = "on";
        placeTag.ident  = "on";
        placeTag.on     = static_cast<Positions>(Func | Nodes);
        placeTag.key    = onKey;
        placeTag.params = {{"place", "Place"}};
        placeTag.value  = onValue;
        standard.push_back(declare(std::move(placeTag)));
    });
}

TagId declare(Decl decl) {
    if (decl.name.empty()) {
        if (decl.ident.empty()) {
            return kNoTag;
        }
        decl.name = qualified(decl.module, decl.ident);
    }
    if (decl.ident.empty()) {
        const size_t sep = decl.name.rfind("::");
        decl.ident       = sep == std::string::npos ? decl.name : decl.name.substr(sep + 2);
    }
    // Every tag but a group has one attribute key: its identity is the machine key when the tag
    // has one (its module's identity and its name), else the display name, and the name a reader
    // sees is the display name. Two same-named modules' tags are two keys, and each key stores
    // the tag's facts on its own. A C++ module registers the key with its kind (declareNodeTag)
    // before declaring the tag, so the key it made is the one used.
    if (!decl.isGroup() && decl.key == attr::kNoKey) {
        decl.key =
            decl.machineKey.empty() ? attr::key(decl.name) : attr::key(decl.machineKey, decl.name);
    }
    const attr::AttrKey attrKey = decl.key;
    Registry &r = registry();
    std::unique_lock lock(r.mutex);
    // A tag of a module is filed under its machine key, so two modules of one name each keep
    // their own declaration; a core or C++ tag keeps its display name as the key.
    const std::string key     = decl.machineKey.empty() ? decl.name : decl.machineKey;
    const std::string display = decl.name;
    if (auto it = r.ids.find(key); it != r.ids.end()) {
        r.decls[it->second] = std::move(decl);
        r.byName.emplace(display, it->second);
        if (attrKey != attr::kNoKey) {
            r.byAttr[attrKey] = it->second;
        }
        return it->second;
    }
    const auto id = static_cast<TagId>(r.decls.size());
    r.decls.push_back(std::move(decl));
    r.ids.emplace(key, id);
    r.byName.emplace(display, id);
    if (attrKey != attr::kNoKey) {
        r.byAttr[attrKey] = id;
    }
    return id;
}

std::string machineKey(const module::Module &module, const std::string &ident) {
    if (ident.empty()) {
        return {};
    }
    const std::string identity = camel::core::type::moduleIdentityText(&module);
    if (identity.empty()) {
        return {};
    }
    return identity + ":" + ident;
}

const Decl *get(TagId id) {
    Registry &r = registry();
    std::shared_lock lock(r.mutex);
    if (id == kNoTag || id >= r.decls.size()) {
        return nullptr;
    }
    return &r.decls[id];
}

std::optional<TagId> find(std::string_view name) {
    declareStandardTags();
    Registry &r = registry();
    std::shared_lock lock(r.mutex);
    auto it = r.byName.find(std::string(name));
    if (it == r.byName.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<TagId> find(std::string_view module, std::string_view ident) {
    return find(qualified(module, ident));
}

std::optional<TagId> findByAttrKey(attr::AttrKey key) {
    if (key == attr::kNoKey) {
        return std::nullopt;
    }
    declareStandardTags();
    Registry &r = registry();
    std::shared_lock lock(r.mutex);
    auto it = r.byAttr.find(key);
    if (it == r.byAttr.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<TagId> coreParameterTagIds() {
    declareStandardTags();
    Registry &r = registry();
    std::shared_lock lock(r.mutex);
    std::vector<TagId> ids;
    for (size_t i = 1; i < r.decls.size(); ++i) {
        const Decl &decl = r.decls[i];
        if (decl.module.empty() && !decl.params.empty()) {
            ids.push_back(static_cast<TagId>(i));
        }
    }
    return ids;
}

sem::PermissionMask permissionOfName(std::string_view name) {
    const auto id = find(std::string_view{}, name);
    if (!id.has_value()) {
        return 0;
    }
    const Decl *decl = get(*id);
    if (decl == nullptr) {
        return 0;
    }
    if (decl->permission != 0) {
        return decl->permission;
    }
    // `finite_math` stands for its four assumptions (design principles 8.2): a group grants
    // what its members grant.
    sem::PermissionMask mask = 0;
    for (const Reference &member : decl->aliases) {
        mask |= permissionOfName(member.toString());
    }
    return mask;
}

std::string_view positionName(Position position) {
    switch (position) {
    case Func:
        return "func";
    case Type:
        return "type";
    case Field:
        return "field";
    case Nodes:
        return "nodes";
    case Param:
        return "param";
    default:
        return {};
    }
}

std::optional<Position> positionFromName(std::string_view name) {
    if (name == "func") {
        return Func;
    }
    if (name == "type") {
        return Type;
    }
    if (name == "field") {
        return Field;
    }
    if (name == "nodes") {
        return Nodes;
    }
    if (name == "param") {
        return Param;
    }
    return std::nullopt;
}

TagId declareNodeTag(std::string_view qualifiedName, Positions positions, NodeTagSpec spec) {
    // Registers the key the tag's nodes carry: its name is the tag's name, and its kind and
    // rules are what the declaration gives.
    attr::registerKey(
        qualifiedName,
        {.kind = spec.kind, .combine = std::move(spec.combine), .merge = std::move(spec.merge)});
    Decl decl;
    decl.name        = std::string(qualifiedName);
    const size_t sep = decl.name.rfind("::");
    if (sep != std::string::npos) {
        decl.module = decl.name.substr(0, sep);
        decl.ident  = decl.name.substr(sep + 2);
    } else {
        decl.ident = decl.name;
    }
    decl.on = positions;
    return declare(std::move(decl));
}

attr::AttrSetId ofDeclaration(const module::Module &module, const Reference &name) {
    return module.declarationTags(name);
}

attr::AttrSetId
ofDeclaration(const module::Module &module, const Reference &name, std::string_view signature) {
    return module.declarationTags(name, signature);
}

attr::AttrSetId ofField(const module::Module &module, const Reference &typeName, size_t index) {
    return module.fieldTags(typeName, index);
}

void attachToDeclaration(module::Module &module, const Reference &name, attr::AttrSetId tags) {
    if (tags == attr::kNoAttrs) {
        return;
    }
    module.setDeclarationTags(name, tags);
}

void attachToDeclaration(
    module::Module &module, const Reference &name, std::string_view signature,
    attr::AttrSetId tags) {
    if (tags == attr::kNoAttrs) {
        return;
    }
    module.setDeclarationTags(name, signature, tags);
}

void attachPermissionsToDeclaration(
    module::Module &module, const Reference &name, std::string_view signature,
    sem::PermissionMask permissions) {
    if (permissions == 0) {
        return;
    }
    module.setDeclarationPermissions(name, signature, permissions);
}

namespace {

/// The numeric permissions the tags of a declaration grant: each permission tag in the set,
/// read through the tag its attribute key belongs to.
sem::PermissionMask permissionsOfTags(attr::AttrSetId tags) {
    sem::PermissionMask mask = 0;
    for (const attr::Attr &entry : attr::entries(tags)) {
        const auto id = findByAttrKey(entry.key);
        if (!id.has_value()) {
            continue;
        }
        const Decl *decl = get(*id);
        if (decl != nullptr && decl->permission != 0) {
            mask = static_cast<sem::PermissionMask>(mask | decl->permission);
        }
    }
    return mask;
}

/// The tag `strict` (design principles 8.4): a standard tag, declared once with the others.
TagId strictTag() {
    static const TagId id = [] {
        const auto found = find(std::string_view{}, "strict");
        return found.has_value() ? *found : kNoTag;
    }();
    return id;
}

bool hasStrictTag(attr::AttrSetId tags) {
    const TagId strict = strictTag();
    if (strict == kNoTag || tags == attr::kNoAttrs) {
        return false;
    }
    const Decl *decl = get(strict);
    if (decl == nullptr) {
        return false;
    }
    for (const attr::Attr &entry : attr::entries(tags)) {
        if (entry.key == decl->key) {
            return true;
        }
    }
    return false;
}

Facts factsOfSet(attr::AttrSetId tags, sem::PermissionMask permissions) {
    Facts facts;
    facts.tags        = tags;
    facts.permissions = static_cast<sem::PermissionMask>(permissions | permissionsOfTags(tags));
    facts.strict      = hasStrictTag(tags);
    return facts;
}

} // namespace

Facts factsOf(const module::Module &module, const Reference &name) {
    return factsOfSet(module.declarationTags(name), module.declarationPermissions(name));
}

Facts factsOf(const module::Module &module, const Reference &name, std::string_view signature) {
    return factsOfSet(
        module.declarationTags(name, signature),
        module.declarationPermissions(name, signature));
}

Facts factsOfField(const module::Module &module, const Reference &typeName, size_t index) {
    return factsOfSet(module.fieldTags(typeName, index), 0);
}

Facts factsOf(const camel::runtime::GraphDraft &draft, camel::runtime::gc_node_ref_t node) {
    return factsOfSet(draft.nodeAttrs(node), draft.nodePermissions(node));
}

Facts factsOf(const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t node) {
    return factsOfSet(graph.nodeAttrs(node), graph.nodePermissions(node));
}

sem::PermissionMask
permissionsOf(const camel::runtime::GraphDraft &draft, camel::runtime::gc_node_ref_t node) {
    return factsOf(draft, node).permissions;
}

sem::PermissionMask
permissionsOf(const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t node) {
    return factsOf(graph, node).permissions;
}

sem::PermissionMask effectivePermissions(
    const camel::runtime::GraphDraft &draft, camel::runtime::gc_node_ref_t node,
    const sem::NumericPolicy &policy) {
    const Facts facts = factsOf(draft, node);
    return facts.strict ? sem::kNoPermissions : policy.effective(facts.permissions);
}

sem::PermissionMask effectivePermissions(
    const camel::runtime::GCGraph &graph, camel::runtime::gc_node_ref_t node,
    const sem::NumericPolicy &policy) {
    const Facts facts = factsOf(graph, node);
    return facts.strict ? sem::kNoPermissions : policy.effective(facts.permissions);
}

sem::PermissionMask permissionsInEffect(
    attr::AttrSetId tags, sem::PermissionMask permissions, const sem::NumericPolicy &policy) {
    const Facts facts = factsOfSet(tags, permissions);
    return facts.strict ? sem::kNoPermissions : policy.effective(facts.permissions);
}

namespace {

// The standard tag (declareStandardTags) and the node attribute its fact is carried in.
constexpr std::string_view kIndependent = "independent";

attr::AttrKey independentKey() {
    const auto key = attr::findKey(kIndependent);
    return key ? *key : attr::kNoKey;
}

// `macro` is a standard tag too, so its key is the one declareStandardTags registered; asked the
// same way declaresMacro(AttrSetId) asks it (by the declaration), so both sides read one key.
constexpr std::string_view kMacro = "macro";

attr::AttrKey macroKey() {
    const auto id = find(std::string_view{}, kMacro);
    if (!id.has_value()) {
        return attr::kNoKey;
    }
    const Decl *decl = get(*id);
    return decl != nullptr ? decl->key : attr::kNoKey;
}

// `jit` is a standard tag of the core (design principles 13.7), read the way `macro` is: by the
// declaration's fact, and on the exit node of the graph that declaration built.
constexpr std::string_view kJit = "jit";

attr::AttrKey jitKey() {
    const auto id = find(std::string_view{}, kJit);
    if (!id.has_value()) {
        return attr::kNoKey;
    }
    const Decl *decl = get(*id);
    return decl != nullptr ? decl->key : attr::kNoKey;
}

// `recompute` is a standard tag of the core, read the way `macro` and `jit` are: by the
// declaration's fact, and on the exit node of the graph that declaration built, so a transform
// reads it from the graph it was handed.
constexpr std::string_view kRecompute = "recompute";

attr::AttrKey recomputeKey() {
    const auto id = find(std::string_view{}, kRecompute);
    if (!id.has_value()) {
        return attr::kNoKey;
    }
    const Decl *decl = get(*id);
    return decl != nullptr ? decl->key : attr::kNoKey;
}

} // namespace

bool declaresIndependentElements(const camel::runtime::GraphDraft &draft) {
    const attr::AttrKey key = independentKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(draft.nodeAttrs(exit), key) != attr::kNoValue;
}

bool declaresIndependentElements(const camel::runtime::GCGraph &graph) {
    const attr::AttrKey key = independentKey();
    const auto exit         = graph.exitNodeRef();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(graph.nodeAttrs(exit), key) != attr::kNoValue;
}

void markIndependentElements(camel::runtime::GraphDraft &draft, attr::AttrSetId declaration) {
    const attr::AttrKey key = independentKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef ||
        attr::valueOf(declaration, key) == attr::kNoValue) {
        return;
    }
    draft.setNodeAttrs(exit, attr::unite(draft.nodeAttrs(exit), attr::single(key, attr::unit())));
}

bool declaresMacro(attr::AttrSetId declaration) {
    if (declaration == attr::kNoAttrs) {
        return false;
    }
    const auto id = find(std::string_view{}, "macro");
    if (!id.has_value()) {
        return false;
    }
    const Decl *decl = get(*id);
    return decl != nullptr && attr::valueOf(declaration, decl->key) != attr::kNoValue;
}

bool declaresMacro(const camel::runtime::GraphDraft &draft) {
    const attr::AttrKey key = macroKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(draft.nodeAttrs(exit), key) != attr::kNoValue;
}

bool declaresMacro(const camel::runtime::GCGraph &graph) {
    const attr::AttrKey key = macroKey();
    const auto exit         = graph.exitNodeRef();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(graph.nodeAttrs(exit), key) != attr::kNoValue;
}

void markMacro(camel::runtime::GraphDraft &draft, attr::AttrSetId declaration) {
    const attr::AttrKey key = macroKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef ||
        attr::valueOf(declaration, key) == attr::kNoValue) {
        return;
    }
    draft.setNodeAttrs(exit, attr::unite(draft.nodeAttrs(exit), attr::single(key, attr::unit())));
}

bool declaresJit(const camel::runtime::GraphDraft &draft) {
    const attr::AttrKey key = jitKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(draft.nodeAttrs(exit), key) != attr::kNoValue;
}

bool declaresJit(const camel::runtime::GCGraph &graph) {
    const attr::AttrKey key = jitKey();
    const auto exit         = graph.exitNodeRef();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef) {
        return false;
    }
    return attr::valueOf(graph.nodeAttrs(exit), key) != attr::kNoValue;
}

void markJit(camel::runtime::GraphDraft &draft, attr::AttrSetId declaration) {
    const attr::AttrKey key = jitKey();
    const auto exit         = draft.exitNode();
    if (key == attr::kNoKey || exit == camel::runtime::kInvalidNodeRef ||
        attr::valueOf(declaration, key) == attr::kNoValue) {
        return;
    }
    draft.setNodeAttrs(exit, attr::unite(draft.nodeAttrs(exit), attr::single(key, attr::unit())));
}

bool declaresRecompute(const camel::runtime::GraphDraft &draft) {
    const attr::AttrKey key     = recomputeKey();
    const attr::AttrSetId facts = draft.declarationFacts();
    if (key == attr::kNoKey || facts == attr::kNoAttrs) {
        return false;
    }
    return attr::valueOf(facts, key) != attr::kNoValue;
}

bool declaresRecompute(const camel::runtime::GCGraph &graph) {
    const attr::AttrKey key     = recomputeKey();
    const attr::AttrSetId facts = graph.declarationFacts();
    if (key == attr::kNoKey || facts == attr::kNoAttrs) {
        return false;
    }
    return attr::valueOf(facts, key) != attr::kNoValue;
}

void attachToField(
    module::Module &module, const Reference &typeName, size_t index, attr::AttrSetId tags) {
    if (tags == attr::kNoAttrs) {
        return;
    }
    module.setFieldTags(typeName, index, tags);
}

namespace {

// One tag's line: its name, the positions it allows, its group members and its parameters.
void dumpDecl(const Decl *decl, std::ostream &os) {
    os << "  " << decl->name << " on ";
    bool first = true;
    for (const Position position : {Func, Type, Field, Nodes, Param}) {
        if ((decl->on & position) == 0) {
            continue;
        }
        os << (first ? "" : ", ") << positionName(position);
        first = false;
    }
    if (decl->isGroup()) {
        os << " = [";
        for (size_t i = 0; i < decl->aliases.size(); ++i) {
            os << (i == 0 ? "" : ", ") << decl->aliases[i].toString();
        }
        os << "]";
    }
    if (!decl->params.empty()) {
        os << "<";
        for (size_t i = 0; i < decl->params.size(); ++i) {
            os << (i == 0 ? "" : ", ") << decl->params[i].name << ": " << decl->params[i].type;
        }
        os << ">";
    }
    os << "\n";
}

} // namespace

void dumpStandard(std::ostream &os) {
    declareStandardTags();
    os << "standard tags:\n";
    for (const TagId id : standardTagIds()) {
        if (const Decl *decl = get(id); decl != nullptr) {
            dumpDecl(decl, os);
        }
    }
}

void dump(const module::Module &module, std::ostream &os) {
    if (module.declaredTags().empty()) {
        return;
    }
    os << "tags of " << module.name() << ":\n";
    for (const auto &[written, id] : module.declaredTags()) {
        if (const Decl *decl = get(static_cast<TagId>(id)); decl != nullptr) {
            dumpDecl(decl, os);
        }
    }
    for (const auto &[name, overloads] : module.declarationTagSets()) {
        for (const auto &[signature, facts] : overloads) {
            os << "  " << name;
            if (!signature.empty()) {
                os << "<" << signature << ">";
            }
            os << " : " << attr::text(facts) << "\n";
        }
    }
    for (const auto &[field, facts] : module.fieldTagSets()) {
        os << "  " << field.first << "." << field.second << " : " << attr::text(facts) << "\n";
    }
}

} // namespace camel::core::tag
