// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The graph construction tree: its arena, the node factory, appending children, copying a
 * subtree and the text dump (camel/compile/gct/tree.h, node.h).
 */

#include "camel/compile/gct/tree.h"
#include "camel/compile/gct/typed_tree.h"
#include "camel/compile/gct/types.h"
#include "camel/core/module/module.h"
#include "camel/core/operator_semantics.h"
#include "camel/core/source/manager.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <new>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace camel::compile::gct {

namespace {

/// Everything in the arena is made of pointers and 64-bit integers.
constexpr size_t kArenaAlign = alignof(uint64_t);

size_t alignUp(size_t bytes) { return (bytes + kArenaAlign - 1) & ~(kArenaAlign - 1); }

/// The capacity of a child array that holds `count` children: none, two, then doubling.
size_t childCapacity(size_t count) {
    return count == 0 ? 0 : std::max<size_t>(2, std::bit_ceil(count));
}

std::string pointerToHex(const void *ptr) {
    std::stringstream ss;
    ss << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0')
       << reinterpret_cast<uintptr_t>(ptr);
    return ss.str();
}

} // namespace

// =============================================================================
// Arena
// =============================================================================

Tree::Tree() : typed_(std::make_unique<TypedTree>()) {}

Tree::~Tree() {
    while (chunks_ != nullptr) {
        Chunk *older = chunks_->next;
        ::operator delete(chunks_, std::align_val_t(kChunkBytes));
        chunks_ = older;
    }
}

Tree::NodeId Tree::idOf(const Node *node) const {
    if (node == nullptr) {
        return kInvalidNodeId;
    }
    const auto found = nodeIds_.find(node);
    return found == nodeIds_.end() ? kInvalidNodeId : found->second;
}

const Node *Tree::nodeOf(NodeId id) const {
    return id < nodesById_.size() ? nodesById_[id] : nullptr;
}

TypedTree &Tree::typed() { return *typed_; }

const TypedTree &Tree::typed() const { return *typed_; }

void Tree::addUsings(const Node *node, const std::vector<Reference> &usings) {
    if (!usings.empty()) {
        auto &known = usings_[node];
        known.insert(known.end(), usings.begin(), usings.end());
    }
}

void Tree::setNamespaceOf(const Node *node, const std::vector<std::string> &path) {
    if (!path.empty()) {
        namespaces_[node] = path;
    }
}

const std::vector<std::string> *Tree::namespaceOf(const Node *node) const {
    const auto it = namespaces_.find(node);
    return it == namespaces_.end() ? nullptr : &it->second;
}

const std::vector<Reference> *Tree::usingsOf(const Node *node) const {
    const auto it = usings_.find(node);
    return it == usings_.end() ? nullptr : &it->second;
}

void Tree::setBlockNamespaceOf(const Node *node, const std::vector<std::string> &path) {
    if (!path.empty()) {
        blockNamespaces_[node] = path;
    }
}

const std::vector<std::string> *Tree::blockNamespaceOf(const Node *node) const {
    const auto it = blockNamespaces_.find(node);
    return it == blockNamespaces_.end() ? nullptr : &it->second;
}

void Tree::setScopeUsingsOf(const Node *node, const std::vector<Reference> &usings) {
    if (!usings.empty()) {
        scopeUsings_[node] = usings;
    }
}

const std::vector<Reference> *Tree::scopeUsingsOf(const Node *node) const {
    const auto it = scopeUsings_.find(node);
    return it == scopeUsings_.end() ? nullptr : &it->second;
}

void Tree::setEachPattern(const Node *node, EachPattern pattern) {
    eachPatterns_[node] = std::move(pattern);
}

const EachPattern *Tree::eachPatternOf(const Node *node) const {
    const auto it = eachPatterns_.find(node);
    return it == eachPatterns_.end() ? nullptr : &it->second;
}

void Tree::addTagUses(const Node *node, std::vector<TagUse> uses) {
    if (uses.empty()) {
        return;
    }
    auto &known = tagUses_[node];
    known.insert(
        known.end(), std::make_move_iterator(uses.begin()), std::make_move_iterator(uses.end()));
}

void Tree::addTagDeclaration(DeclaredAux declaration) {
    tagDeclarations_.push_back(std::move(declaration));
}

void Tree::setTagParamTypes(
    const std::string &name, const std::vector<camel::core::tag::ParamType> &types) {
    for (DeclaredAux &declaration : tagDeclarations_) {
        if (declaration.name != name) {
            continue;
        }
        for (size_t i = 0; i < declaration.tagParams.size() && i < types.size(); ++i) {
            declaration.tagParams[i].type = types[i];
        }
        return;
    }
}

void Tree::addResourceDeclaration(DeclaredAux declaration) {
    resourceDeclarations_.push_back(std::move(declaration));
}

void Tree::addAtomicLocks(const Node *block, std::vector<AtomicLock> locks) {
    if (!locks.empty()) {
        atomicLocks_[block] = std::move(locks);
    }
}

const std::vector<AtomicLock> *Tree::atomicLocksOf(const Node *block) const {
    const auto it = atomicLocks_.find(block);
    return it == atomicLocks_.end() ? nullptr : &it->second;
}

const std::vector<TagUse> *Tree::tagUsesOf(const Node *node) const {
    const auto it = tagUses_.find(node);
    return it == tagUses_.end() ? nullptr : &it->second;
}

void Tree::addNamespaceTagUse(uint32_t scope, TagUse use) {
    if (scope == 0) {
        return;
    }
    namespaceTagScopes_[scope].uses.push_back(std::move(use));
}

void Tree::markNamespaceTagScope(uint32_t scope, bool func, bool type) {
    if (scope == 0) {
        return;
    }
    NamespaceTagScope &entry = namespaceTagScopes_[scope];
    entry.hasFunc            = entry.hasFunc || func;
    entry.hasType            = entry.hasType || type;
}

const std::map<uint32_t, NamespaceTagScope> *Tree::namespaceTagScopes() const {
    return namespaceTagScopes_.empty() ? nullptr : &namespaceTagScopes_;
}

void Tree::setBlockHeadModule(
    const Node *func, std::shared_ptr<camel::core::module::Module> module) {
    if (module == nullptr) {
        return;
    }
    blockHeadModules_[func] = std::move(module);
}

std::shared_ptr<camel::core::module::Module> Tree::blockHeadModuleOf(const Node *func) const {
    const auto it = blockHeadModules_.find(func);
    return it == blockHeadModules_.end() ? nullptr : it->second;
}

void Tree::setBlockKind(const Node *func, int kind) { blockKinds_[func] = kind; }

int Tree::blockKindOf(const Node *func) const {
    const auto it = blockKinds_.find(func);
    return it == blockKinds_.end() ? 0 : it->second;
}

void Tree::setBlockValue(const Node *value) {
    if (value == nullptr) {
        return;
    }
    blockValues_.insert(value);
}

bool Tree::isBlockValue(const Node *value) const { return blockValues_.contains(value); }

void Tree::setTryBlock(const Node *func) {
    if (func == nullptr) {
        return;
    }
    tryBlocks_.insert(func);
}

bool Tree::isTryBlock(const Node *func) const { return tryBlocks_.contains(func); }

void Tree::setEnclosingFunctionOfBody(NodeId begin, const Node *bodyFunction) {
    if (bodyFunction == nullptr) {
        return;
    }
    // The id the function node has, and keeps: a node's origin is the place a statement stands
    // at (a declaration's node takes its statement's origin after the body is built), so it is
    // not an identity that outlives the body; the node is.
    const NodeId enclosing = idOf(bodyFunction);
    if (enclosing == kInvalidNodeId) {
        return;
    }
    for (NodeId id = begin; id < enclosing && id < static_cast<NodeId>(nodesById_.size()); ++id) {
        const Node *node = nodesById_[id];
        // A function a body nearer to it already claimed (a function written in a lambda or a
        // function inside this body) keeps that one: it is the body it is written in.
        if (node->type() != NodeKind::FUNC || enclosingFunctions_.contains(node)) {
            continue;
        }
        enclosingFunctions_[node] = enclosing;
    }
}

const Node *Tree::enclosingFunctionOf(const Node *func) const {
    const auto found = enclosingFunctions_.find(func);
    return found == enclosingFunctions_.end() ? nullptr : nodeOf(found->second);
}

void Tree::addFieldTagUses(const Node *decl, size_t field, std::vector<TagUse> uses) {
    if (uses.empty()) {
        return;
    }
    auto &known = fieldTagUses_[decl][field];
    known.insert(
        known.end(), std::make_move_iterator(uses.begin()), std::make_move_iterator(uses.end()));
}

const std::map<size_t, std::vector<TagUse>> *Tree::fieldTagUsesOf(const Node *decl) const {
    const auto it = fieldTagUses_.find(decl);
    return it == fieldTagUses_.end() ? nullptr : &it->second;
}

void Tree::setLiteralValue(const Node *node, literal::Value value) {
    literalValues_[node] = std::move(value);
}

const literal::Value *Tree::literalValueOf(const Node *node) const {
    const auto it = literalValues_.find(node);
    return it == literalValues_.end() ? nullptr : &it->second;
}

void Tree::setLiteralElements(const data_ptr_t &data, std::vector<LiteralElement> elements) {
    if (data != nullptr) {
        literalElements_[data.get()] = std::move(elements);
    }
}

const std::vector<Tree::LiteralElement> *Tree::literalElementsOf(const data_ptr_t &data) const {
    if (data == nullptr) {
        return nullptr;
    }
    const auto it = literalElements_.find(data.get());
    return it == literalElements_.end() ? nullptr : &it->second;
}

void Tree::setLiteralNames(const data_ptr_t &data, std::vector<LiteralName> names) {
    if (data != nullptr && !names.empty()) {
        literalNames_[data.get()] = std::move(names);
    }
}

const std::vector<Tree::LiteralName> *Tree::literalNamesOf(const data_ptr_t &data) const {
    if (data == nullptr) {
        return nullptr;
    }
    const auto it = literalNames_.find(data.get());
    return it == literalNames_.end() ? nullptr : &it->second;
}

void Tree::setLiteralScope(const Node *scope, node_ptr_t literal) {
    if (scope != nullptr && literal != nullptr) {
        literalScopes_[scope] = std::move(literal);
    }
}

node_ptr_t Tree::literalScopeOf(const Node *scope) const {
    if (scope == nullptr) {
        return nullptr;
    }
    const auto it = literalScopes_.find(scope);
    return it == literalScopes_.end() ? nullptr : it->second;
}

void Tree::setHoistedLiteralName(const Node *operand, LiteralName name) {
    if (operand != nullptr) {
        hoistedLiteralNames_[operand] = std::move(name);
    }
}

const Tree::LiteralName *Tree::hoistedLiteralNameOf(const Node *operand) const {
    if (operand == nullptr) {
        return nullptr;
    }
    const auto it = hoistedLiteralNames_.find(operand);
    return it == hoistedLiteralNames_.end() ? nullptr : &it->second;
}

void Tree::setSpreadItems(const data_ptr_t &data, std::vector<SpreadItem> items) {
    if (data != nullptr && !items.empty()) {
        spreadItems_[data.get()] = std::move(items);
    }
}

const std::vector<Tree::SpreadItem> *Tree::spreadItemsOf(const data_ptr_t &data) const {
    if (data == nullptr) {
        return nullptr;
    }
    const auto it = spreadItems_.find(data.get());
    return it == spreadItems_.end() ? nullptr : &it->second;
}

void Tree::setDeferredItems(const data_ptr_t &data, std::vector<DeferredItem> items) {
    if (data != nullptr && !items.empty()) {
        deferredItems_[data.get()] = std::move(items);
    }
}

const std::vector<Tree::DeferredItem> *Tree::deferredItemsOf(const data_ptr_t &data) const {
    if (data == nullptr) {
        return nullptr;
    }
    const auto it = deferredItems_.find(data.get());
    return it == deferredItems_.end() ? nullptr : &it->second;
}

void Tree::setUnwrittenParams(const Node *func, std::vector<UnwrittenParam> params) {
    if (func != nullptr && !params.empty()) {
        unwrittenParams_[func] = std::move(params);
    }
}

const std::vector<Tree::UnwrittenParam> *Tree::unwrittenParamsOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = unwrittenParams_.find(func);
    return it == unwrittenParams_.end() ? nullptr : &it->second;
}

void Tree::setTupleParams(const Node *func, std::vector<TupleParamBinding> params) {
    if (func != nullptr && !params.empty()) {
        tupleParams_[func] = std::move(params);
    }
}

const std::vector<Tree::TupleParamBinding> *Tree::tupleParamsOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = tupleParams_.find(func);
    return it == tupleParams_.end() ? nullptr : &it->second;
}

void Tree::setWhen(const Node *func, WhenClause clause) {
    if (func != nullptr && clause.condition != nullptr) {
        whenClauses_[func] = std::move(clause);
    }
}

const Tree::WhenClause *Tree::whenOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = whenClauses_.find(func);
    return it == whenClauses_.end() ? nullptr : &it->second;
}

void Tree::setCaseGuard(const Node *caseNode, node_ptr_t guard) {
    if (caseNode != nullptr && guard != nullptr) {
        caseGuards_[caseNode] = std::move(guard);
    }
}

node_ptr_t Tree::caseGuardOf(const Node *caseNode) const {
    if (caseNode == nullptr) {
        return nullptr;
    }
    const auto it = caseGuards_.find(caseNode);
    return it == caseGuards_.end() ? nullptr : it->second;
}

void Tree::setCaseKey(const Node *caseNode, node_ptr_t key) {
    if (caseNode != nullptr && key != nullptr) {
        caseKeys_[caseNode] = std::move(key);
    }
}

node_ptr_t Tree::caseKeyOf(const Node *caseNode) const {
    if (caseNode == nullptr) {
        return nullptr;
    }
    const auto it = caseKeys_.find(caseNode);
    return it == caseKeys_.end() ? nullptr : it->second;
}

void Tree::setBodyFormals(const Node *func, std::vector<BodyFormal> formals) {
    if (func != nullptr && !formals.empty()) {
        bodyFormals_[func] = std::move(formals);
    }
}

const std::vector<Tree::BodyFormal> *Tree::bodyFormalsOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = bodyFormals_.find(func);
    return it == bodyFormals_.end() ? nullptr : &it->second;
}

void Tree::setWhereBindings(const Node *name, std::vector<WhereBinding> bindings) {
    if (name != nullptr && !bindings.empty()) {
        whereBindings_[name] = std::move(bindings);
    }
}

const std::vector<Tree::WhereBinding> *Tree::whereBindingsOf(const Node *name) const {
    if (name == nullptr) {
        return nullptr;
    }
    const auto it = whereBindings_.find(name);
    return it == whereBindings_.end() ? nullptr : &it->second;
}

void Tree::setPlacementCall(const Node *name, node_ptr_t call) {
    if (name != nullptr && call != nullptr) {
        placementCalls_[name] = std::move(call);
    }
}

node_ptr_t Tree::placementCallOf(const Node *name) const {
    if (name == nullptr) {
        return nullptr;
    }
    const auto it = placementCalls_.find(name);
    return it == placementCalls_.end() ? nullptr : it->second;
}

void Tree::setFuncArm(const Node *caseNode, FuncArm arm) {
    if (caseNode != nullptr) {
        funcArm_[caseNode] = std::move(arm);
    }
}

const Tree::FuncArm *Tree::funcArmOf(const Node *caseNode) const {
    if (caseNode == nullptr) {
        return nullptr;
    }
    const auto it = funcArm_.find(caseNode);
    return it == funcArm_.end() ? nullptr : &it->second;
}

void Tree::setHeadTypeParams(const Node *func, std::vector<std::string> names) {
    if (func != nullptr && !names.empty()) {
        headTypeParams_[func] = std::move(names);
    }
}

const std::vector<std::string> *Tree::headTypeParamsOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = headTypeParams_.find(func);
    return it == headTypeParams_.end() ? nullptr : &it->second;
}

void Tree::setParameterDefaults(const Node *func, ParameterDefaults defaults) {
    if (func != nullptr && !defaults.empty()) {
        parameterDefaults_[func] = std::move(defaults);
    }
}

const Tree::ParameterDefaults *Tree::parameterDefaultsOf(const Node *func) const {
    if (func == nullptr) {
        return nullptr;
    }
    const auto it = parameterDefaults_.find(func);
    return it == parameterDefaults_.end() ? nullptr : &it->second;
}

void Tree::setArgumentNames(
    const Node *call, std::vector<std::optional<std::string>> names) {
    if (call == nullptr || names.empty()) {
        return;
    }
    const bool named = std::any_of(
        names.begin(), names.end(), [](const auto &name) { return name.has_value(); });
    if (named) {
        argumentNames_[call] = std::move(names);
    }
}

const std::vector<std::optional<std::string>> *Tree::argumentNamesOf(
    const Node *call) const {
    if (call == nullptr) {
        return nullptr;
    }
    const auto it = argumentNames_.find(call);
    return it == argumentNames_.end() ? nullptr : &it->second;
}

Tree *Tree::of(const Node *node) {
    const auto address = reinterpret_cast<uintptr_t>(node);
    return reinterpret_cast<const Chunk *>(address & ~(static_cast<uintptr_t>(kChunkBytes) - 1))
        ->owner;
}

std::string Tree::makeTypeOfPlaceholder(node_ptr_t expression) {
    // One expression node is one placeholder: `typeof e` asked twice about one node is one type,
    // exactly as the placeholder object was one before the front end took it over.
    for (size_t i = 0; i < typeOfOperands_.size(); ++i) {
        if (typeOfOperands_[i] == expression) {
            return std::string(kTypeOfPlaceholderPrefix) + std::to_string(i);
        }
    }
    typeOfOperands_.push_back(expression);
    return std::string(kTypeOfPlaceholderPrefix) + std::to_string(typeOfOperands_.size() - 1);
}

node_ptr_t Tree::typeOfOperandOf(const std::string &name) const {
    const std::string_view written(name);
    const std::string_view prefix(kTypeOfPlaceholderPrefix);
    if (!written.starts_with(prefix)) {
        return nullptr;
    }
    const std::string_view digits = written.substr(prefix.size());
    if (digits.empty()) {
        return nullptr;
    }
    size_t index = 0;
    for (const char digit : digits) {
        if (digit < '0' || digit > '9') {
            return nullptr;
        }
        index = index * 10 + static_cast<size_t>(digit - '0');
        if (index >= typeOfOperands_.size()) {
            return nullptr;
        }
    }
    return typeOfOperands_[index];
}

void *Tree::allocate(size_t bytes) {
    bytes = alignUp(bytes);
    if (bytes > kLargeBytes) {
        largeBlocks_.push_back(std::make_unique<uint64_t[]>(bytes / sizeof(uint64_t)));
        arenaBytes_ += bytes;
        return largeBlocks_.back().get();
    }
    if (chunks_ == nullptr || chunks_->used + bytes > kChunkBytes) {
        auto *chunk =
            static_cast<Chunk *>(::operator new(kChunkBytes, std::align_val_t(kChunkBytes)));
        chunk->owner = this;
        chunk->next  = chunks_;
        chunk->used  = alignUp(sizeof(Chunk));
        chunks_      = chunk;
        arenaBytes_ += kChunkBytes;
    }
    void *memory = reinterpret_cast<std::byte *>(chunks_) + chunks_->used;
    chunks_->used += bytes;
    return memory;
}

Node *Tree::makeNode(NodeKind kind) {
    ++nodeCount_;
    Node *node = new (allocate(sizeof(Node))) Node(kind);
    // The number is the node's place in the order the tree made nodes; a copy (`clone`) makes
    // its nodes afresh and so has numbers of its own, with no records.
    const NodeId id = static_cast<NodeId>(nodesById_.size());
    nodesById_.push_back(node);
    nodeIds_.emplace(node, id);
    return node;
}

const std::string *Tree::intern(std::string_view name) {
    if (const auto known = names_.find(name); known != names_.end()) {
        return &*known;
    }
    return &*names_.emplace(name).first;
}

const std::string *Tree::internReference(std::string_view name) {
    // What Reference accepts: a last part, after any `::`, that is not empty.
    if (name.empty() || name.ends_with("::")) {
        throw std::runtime_error("Invalid reference name: " + std::string(name));
    }
    return intern(name);
}

void Tree::append(Node &parent, Node *child) {
    GUARD(
        (child->flags_ & Node::kAttached) == 0,
        "Node already has a parent: this tree gives a node one parent, so the same expression "
        "hangs here twice and would be evaluated twice");
    const size_t count = parent.childCount_;
    if (count == childCapacity(count)) {
        auto **grown = static_cast<Node **>(allocate(childCapacity(count + 1) * sizeof(Node *)));
        if (count != 0) {
            std::memcpy(grown, parent.children_, count * sizeof(Node *));
        }
        parent.children_ = grown;
    }
    parent.children_[count] = child;
    parent.childCount_      = static_cast<uint32_t>(count + 1);
    child->flags_ |= Node::kAttached;
}

void Tree::releaseChildren(Node &parent) {
    for (size_t i = 0; i < parent.childCount_; ++i) {
        parent.children_[i]->flags_ &= ~Node::kAttached;
    }
    parent.childCount_ = 0;
}

Node &Node::operator<<(node_ptr_t child) {
    if (child != nullptr) {
        Tree::of(this)->append(*this, child);
    }
    return *this;
}

// =============================================================================
// Node factory
// =============================================================================

node_ptr_t Tree::makeData(const data_ptr_t &data) {
    GUARD(data != nullptr, "A DATA node cannot be made of a null data pointer");
    Node *node          = makeNode(NodeKind::DATA);
    node->payload_.data = &constants_.emplace_back(data);
    return node;
}

node_ptr_t Tree::makeType(Type *type) {
    Node *node          = makeNode(NodeKind::TYPE);
    node->payload_.type = type;
    return node;
}

node_ptr_t Tree::makeDecl(const std::string &name, bool isFunc) {
    Node *node          = makeNode(NodeKind::DECL);
    node->payload_.name = internReference(name);
    node->flags_        = isFunc ? Node::kFlagA : 0;
    return node;
}

node_ptr_t Tree::makeFunc(const std::string &name) {
    Node *node          = makeNode(NodeKind::FUNC);
    node->payload_.name = intern(name);
    return node;
}

node_ptr_t Tree::makeNRef(const std::string &name) {
    Node *node          = makeNode(NodeKind::NREF);
    node->payload_.name = internReference(name);
    return node;
}

node_ptr_t Tree::makeDRef(const std::string &name) {
    Node *node          = makeNode(NodeKind::DREF);
    node->payload_.name = internReference(name);
    return node;
}

node_ptr_t Tree::makeDRef(OperId oper, const std::string &name) {
    Node *node          = makeDRef(name);
    operRefs_[node]     = oper;
    return node;
}

node_ptr_t Tree::makeDRef(OperId oper, const std::string &name, std::vector<Type *> typeArgs) {
    Node *node = makeDRef(oper, name);
    if (!typeArgs.empty()) {
        drefTypeArgs_[node] = std::move(typeArgs);
    }
    return node;
}

std::optional<OperId> Tree::operRefOf(const Node *node) const {
    const auto it = operRefs_.find(node);
    if (it == operRefs_.end()) {
        return std::nullopt;
    }
    return it->second;
}

void Tree::setBlockCommit(const Node *call) {
    if (call != nullptr) {
        blockCommits_.insert(call);
    }
}

bool Tree::isBlockCommit(const Node *call) const { return blockCommits_.contains(call); }

void Tree::setBlockEdit(const Node *call) {
    if (call != nullptr) {
        blockEdits_.insert(call);
    }
}

bool Tree::isBlockEdit(const Node *call) const { return blockEdits_.contains(call); }

void Tree::setReferenceWrite(const Node *call) {
    if (call != nullptr) {
        referenceWrites_.insert(call);
    }
}

bool Tree::isReferenceWrite(const Node *call) const { return referenceWrites_.contains(call); }

const std::vector<Type *> *Tree::typeArgsOf(const Node *node) const {
    const auto it = drefTypeArgs_.find(node);
    return it == drefTypeArgs_.end() ? nullptr : &it->second;
}

node_ptr_t Tree::makeVari() { return makeNode(NodeKind::VARI); }

node_ptr_t Tree::makeLink(size_t argCount) {
    Node *node            = makeNode(NodeKind::LINK);
    node->payload_.number = argCount;
    return node;
}

node_ptr_t Tree::makeWith(size_t argCount) {
    Node *node            = makeNode(NodeKind::WITH);
    node->payload_.number = argCount;
    return node;
}

node_ptr_t Tree::makeTypeApplication() { return makeNode(NodeKind::TAPP); }

node_ptr_t Tree::makeAssign(AssignmentForm form, std::string_view compoundGroup) {
    Node *node          = makeNode(NodeKind::ASSIGN);
    node->tag_          = static_cast<uint16_t>(form);
    node->payload_.name = intern(std::string(compoundGroup));
    return node;
}

node_ptr_t Tree::makeAccs(size_t index) {
    Node *node            = makeNode(NodeKind::ACCS);
    node->payload_.number = index;
    node->flags_          = Node::kFlagA;
    return node;
}

node_ptr_t Tree::makeAccs(const std::string &key) {
    Node *node          = makeNode(NodeKind::ACCS);
    node->payload_.name = intern(key);
    return node;
}

node_ptr_t Tree::makePick(BranchKind kind) {
    Node *node = makeNode(NodeKind::PICK);
    node->tag_ = static_cast<uint16_t>(kind);
    return node;
}

node_ptr_t Tree::makeCase(CaseType type, const std::string &binding) {
    Node *node          = makeNode(NodeKind::CASE);
    node->payload_.name = intern(binding);
    node->tag_          = static_cast<uint16_t>(type);
    return node;
}

node_ptr_t Tree::makeTypeMatch() { return makeNode(NodeKind::TMTCH); }

node_ptr_t Tree::makeTypeCase(
    uint16_t patterns, const std::vector<Type *> &types, const std::vector<std::string> &tags) {
    Node *node = makeNode(NodeKind::TCASE);
    node->tag_ = patterns;
    if (!types.empty() || !tags.empty()) {
        auto *lists = static_cast<Node::TypeCaseLists *>(
            allocate(Node::TypeCaseLists::bytesFor(types.size(), tags.size())));
        lists->typeCount = static_cast<uint32_t>(types.size());
        lists->tagCount  = static_cast<uint32_t>(tags.size());
        Type **typeItems = lists->types();
        for (size_t i = 0; i < types.size(); ++i) {
            typeItems[i] = types[i];
        }
        const std::string **tagItems = lists->tags();
        for (size_t i = 0; i < tags.size(); ++i) {
            tagItems[i] = intern(tags[i]);
        }
        node->payload_.caseLists = lists;
    }
    return node;
}

node_ptr_t Tree::makeStaticFor(
    const std::string &valueName, const std::string &typeName, const std::string &tagsName,
    bool byIndices) {
    Node *node = makeNode(NodeKind::SFOR);
    auto *list = static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(3)));
    list->count    = 3;
    list->items[0] = intern(valueName);
    list->items[1] = intern(typeName);
    list->items[2] = intern(tagsName);
    node->payload_.names = list;
    if (byIndices) {
        node->flags_ |= Node::kFlagA;
    }
    return node;
}

node_ptr_t Tree::makeStaticLoop(
    const std::vector<std::string> &state, const std::string &valueName,
    const std::string &typeName, const std::string &tagsName, bool byIndices, bool bySequence) {
    Node *node = makeNode(NodeKind::SLOOP);
    const size_t count = state.size() + 3;
    auto *list = static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(count)));
    list->count = count;
    for (size_t i = 0; i < state.size(); ++i) {
        list->items[i] = intern(state[i]);
    }
    list->items[count - 3] = intern(valueName);
    list->items[count - 2] = intern(typeName);
    list->items[count - 1] = intern(tagsName);
    node->payload_.names = list;
    if (byIndices) {
        node->flags_ |= Node::kFlagA;
    }
    if (bySequence) {
        node->flags_ |= Node::kFlagB;
    }
    return node;
}

node_ptr_t Tree::makeStaticAccess() { return makeNode(NodeKind::SACC); }

node_ptr_t Tree::makeStaticError() { return makeNode(NodeKind::SERR); }

node_ptr_t Tree::makeEnumVariantValue(const std::string &typeName) {
    Node *node          = makeNode(NodeKind::EVAR);
    node->payload_.name = intern(typeName);
    return node;
}

node_ptr_t Tree::makeSpreadArg() { return makeNode(NodeKind::SPRD); }

node_ptr_t Tree::makeComprehension(bool isStruct) {
    Node *node = makeNode(NodeKind::SCOMP);
    node->tag_ = static_cast<uint16_t>(isStruct ? 0 : 1);
    return node;
}

node_ptr_t Tree::makeShapeComprehension() {
    Node *node = makeNode(NodeKind::SCOMP);
    node->tag_ = 2;
    return node;
}

node_ptr_t Tree::makeEnumCase(
    const std::string &label, const std::vector<std::string> &fields,
    const std::vector<std::string> &bindings, bool structShape) {
    GUARD(
        fields.empty() || fields.size() == bindings.size(),
        "Every field of a struct pattern has a binding entry");
    Node *node   = makeNode(NodeKind::CASE);
    node->tag_   = static_cast<uint16_t>(CaseType::Enum);
    node->flags_ = static_cast<uint8_t>(structShape ? Node::kFlagA : 0);
    auto *data = static_cast<Node::EnumCase *>(allocate(Node::EnumCase::bytesFor(bindings.size())));
    auto **names   = reinterpret_cast<const std::string **>(data + 1);
    data->label    = intern(label);
    data->count    = bindings.size();
    data->fields   = names;
    data->bindings = names + bindings.size();
    for (size_t i = 0; i < bindings.size(); ++i) {
        names[i]                   = fields.empty() ? intern("") : intern(fields[i]);
        names[bindings.size() + i] = intern(bindings[i]);
    }
    node->payload_.enumCase = data;
    return node;
}

node_ptr_t Tree::makeCast(Type *targetType, bool annotation) {
    Node *node          = makeNode(NodeKind::CAST);
    node->payload_.type = targetType;
    node->flags_        = annotation ? Node::kFlagA : 0;
    return node;
}

node_ptr_t Tree::makeAnno() { return makeNode(NodeKind::ANNO); }

node_ptr_t Tree::makeExit(ExitType type) {
    Node *node = makeNode(NodeKind::EXIT);
    node->tag_ = static_cast<uint16_t>(type);
    return node;
}

node_ptr_t Tree::makeExec(bool synced, bool operands) {
    Node *node = makeNode(NodeKind::EXEC);
    node->flags_ =
        static_cast<uint8_t>((synced ? Node::kFlagA : 0) | (operands ? Node::kFlagB : 0));
    return node;
}

node_ptr_t Tree::makeExpt(const std::vector<Reference> &exports) {
    Node *node  = makeNode(NodeKind::EXPT);
    auto *list  = static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(exports.size())));
    list->count = exports.size();
    for (size_t i = 0; i < exports.size(); ++i) {
        list->items[i] = intern(exports[i].toString());
    }
    node->payload_.names = list;
    return node;
}

node_ptr_t Tree::makeLoop(
    camel::core::LoopKind kind, const std::vector<std::string> &state,
    const std::vector<std::string> &elements) {
    const bool hasElement     = camel::core::loopHasIterable(kind);
    const size_t elementCount = hasElement ? elements.size() : 0;
    // A loop with `for` names the element of a round: one name, or one per component when the
    // space pairs several sequences by position. A While loop names none, and the count of the
    // states is kept beside that count, because the names alone no longer tell them apart.
    ASSERT(
        hasElement ? !elements.empty() : elements.empty(),
        "A loop's element names do not fit its kind");
    const size_t count = state.size() + elementCount;
    Node *node         = makeNode(NodeKind::LOOP);
    node->tag_         = static_cast<uint16_t>(kind);
    auto *list = static_cast<Node::LoopNameLists *>(allocate(Node::LoopNameLists::bytesFor(count)));
    list->stateCount   = state.size();
    list->elementCount = elementCount;
    for (size_t i = 0; i < state.size(); ++i) {
        list->items[i] = intern(state[i]);
    }
    for (size_t i = 0; i < elementCount; ++i) {
        list->items[state.size() + i] = intern(elements[i]);
    }
    node->payload_.loopNames = list;
    return node;
}

node_ptr_t Tree::makeEach(const std::string &element, bool keep) {
    Node *node           = makeNode(NodeKind::EACH);
    node->tag_           = static_cast<uint16_t>(keep ? 1 : 0);
    auto *list           = static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(1)));
    list->count          = 1;
    list->items[0]       = intern(element);
    node->payload_.names = list;
    return node;
}

node_ptr_t Tree::makeComprehension(
    const std::vector<std::string> &names, bool keep, camel::core::RepetitionForm form,
    bool arrived, bool keyed) {
    Node *node = makeNode(NodeKind::COMPREHENSION);
    // `keep` is how the rounds join: the comprehension wrote an `if`, so the results of the rounds
    // whose condition holds are kept, in the rounds' order; without one, position i of the value is
    // round i's result. It is the same tag an EACH carries (Node::eachKeeps). `arrived` numbers
    // the kept results by the order their rounds finish instead; it is orthogonal to `keep`.
    node->tag_ = static_cast<uint16_t>(
        (keep ? Node::kEachKeepBit : 0) | (arrived ? Node::kEachArrivedBit : 0) |
        (keyed ? Node::kEachKeyedBit : 0) | (static_cast<uint16_t>(form) << Node::kEachFormShift));
    auto *list  = static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(names.size())));
    list->count = static_cast<uint32_t>(names.size());
    for (size_t i = 0; i < names.size(); ++i) {
        list->items[i] = intern(names[i]);
    }
    node->payload_.names = list;
    return node;
}

node_ptr_t Tree::clone(const Node *node) {
    std::unordered_map<const Node *, const Node *> copies;
    return cloneInto(node, copies);
}

node_ptr_t
Tree::cloneInto(const Node *node, std::unordered_map<const Node *, const Node *> &copiedNodes) {
    Node *copy    = makeNode(node->kind_);
    copy->flags_  = static_cast<uint8_t>(node->flags_ & ~Node::kAttached);
    copy->tag_    = node->tag_;
    copy->origin_ = node->origin_;
    if (node->kind_ == NodeKind::FUNC) {
        // A function below is written in the body of this function's copy, when it was
        // written in this function's body: the copy names the copy (see the FUNC block below).
        copiedNodes[node] = copy;
    }
    // What the payload points to is taken into this tree, so that the copy does not depend
    // on the tree of the original for more than its own lifetime requires.
    switch (node->kind_) {
    case NodeKind::DATA:
        copy->payload_.data = &constants_.emplace_back(*node->payload_.data);
        // A literal keeps its exact value through a copy: the copy is the same literal.
        if (const literal::Value *exact = Tree::of(node)->literalValueOf(node)) {
            literalValues_[copy] = *exact;
        }
        // A composite literal keeps the exact value of its elements too (the data object is
        // shared with the original, so the entry is keyed by the same pointer).
        if (const auto *elements = Tree::of(node)->literalElementsOf(*node->payload_.data)) {
            literalElements_[copy->payload_.data->get()] = *elements;
        }
        // The names written at its slots come with it: the copy is the same literal.
        if (const auto *names = Tree::of(node)->literalNamesOf(*node->payload_.data)) {
            literalNames_[copy->payload_.data->get()] = *names;
        }
        break;
    case NodeKind::DECL:
    case NodeKind::FUNC:
    case NodeKind::NREF:
        copy->payload_.name = intern(*node->payload_.name);
        break;
    case NodeKind::DREF:
        copy->payload_.name = intern(*node->payload_.name);
        // A DREF the compiler made for an operator by id stands for the same operator in the
        // copy.
        if (const auto oper = Tree::of(node)->operRefOf(node)) {
            operRefs_[copy] = *oper;
        }
        break;
    case NodeKind::CASE:
        if (node->caseType() == CaseType::Enum) {
            const Node::EnumCase &from = node->enumCase();
            auto *data =
                static_cast<Node::EnumCase *>(allocate(Node::EnumCase::bytesFor(from.count)));
            auto **names   = reinterpret_cast<const std::string **>(data + 1);
            data->label    = intern(*from.label);
            data->count    = from.count;
            data->fields   = names;
            data->bindings = names + from.count;
            for (size_t i = 0; i < from.count; ++i) {
                names[i]              = intern(*from.fields[i]);
                names[from.count + i] = intern(*from.bindings[i]);
            }
            copy->payload_.enumCase = data;
        } else {
            copy->payload_.name = intern(*node->payload_.name);
        }
        break;
    case NodeKind::ACCS:
        if (node->accessByIndex()) {
            copy->payload_.number = node->payload_.number;
        } else {
            copy->payload_.name = intern(*node->payload_.name);
        }
        break;
    case NodeKind::ASSIGN:
        copy->payload_.name = intern(*node->payload_.name);
        break;
    case NodeKind::TCASE:
        if (node->payload_.caseLists != nullptr) {
            const size_t types = node->typeCaseTypeCount();
            const size_t tags  = node->typeCaseTagCount();
            auto *lists        = static_cast<Node::TypeCaseLists *>(
                allocate(Node::TypeCaseLists::bytesFor(types, tags)));
            lists->typeCount = static_cast<uint32_t>(types);
            lists->tagCount  = static_cast<uint32_t>(tags);
            Type **typeItems = lists->types();
            for (size_t i = 0; i < types; ++i) {
                typeItems[i] = node->typeCaseTypeAt(i);
            }
            const std::string **tagItems = lists->tags();
            for (size_t i = 0; i < tags; ++i) {
                tagItems[i] = intern(node->typeCaseTagAt(i));
            }
            copy->payload_.caseLists = lists;
        }
        break;
    case NodeKind::EXPT:
    case NodeKind::EACH:
    case NodeKind::COMPREHENSION:
    case NodeKind::SFOR:
    case NodeKind::SLOOP: {
        const Node::NameList *names = node->payload_.names;
        auto *list =
            static_cast<Node::NameList *>(allocate(Node::NameList::bytesFor(names->count)));
        list->count = names->count;
        for (size_t i = 0; i < names->count; ++i) {
            list->items[i] = intern(*names->items[i]);
        }
        copy->payload_.names = list;
        break;
    }
    case NodeKind::LOOP: {
        // A LOOP keeps two counts beside its names -- the state's and the element's, the second
        // empty for a While loop (`Node::LoopNameLists`). Its block is not a plain name list, so
        // copying it as one would read the two counts as a single count; the copy is made from
        // the counts the node answers.
        const size_t states = node->loopStateCount();
        // A While loop has no element, and its node answers none rather than zero names.
        const size_t elements =
            camel::core::loopHasIterable(node->loopKind()) ? node->loopElementCount() : 0;
        auto *list = static_cast<Node::LoopNameLists *>(
            allocate(Node::LoopNameLists::bytesFor(states + elements)));
        list->stateCount   = static_cast<uint32_t>(states);
        list->elementCount = static_cast<uint32_t>(elements);
        for (size_t i = 0; i < states; ++i) {
            list->items[i] = intern(node->loopStateName(i));
        }
        for (size_t i = 0; i < elements; ++i) {
            list->items[states + i] = intern(node->loopElementName(i));
        }
        copy->payload_.loopNames = list;
        break;
    }
    default:
        copy->payload_ = node->payload_; // a type, a number or nothing
        break;
    }
    // The names a node reads come with it: a copy stands where the original stood, so the same
    // `using` names, the same namespace path and the same tag uses are what it reads. What is
    // deliberately not here is a case's guard: a CASE node is never copied, and a copy of its
    // guard would have to be made into this tree (clone(guard)) rather than pointed at the
    // original's -- a shared pointer would leave the copy naming a node of another tree.
    if (const auto *uses = Tree::of(node)->tagUsesOf(node)) {
        tagUses_[copy] = *uses;
    }
    if (const auto *usingNames = Tree::of(node)->usingsOf(node)) {
        usings_[copy] = *usingNames;
    }
    if (const auto *pattern = Tree::of(node)->eachPatternOf(node)) {
        eachPatterns_[copy] = *pattern;
    }
    if (const auto *locks = Tree::of(node)->atomicLocksOf(node)) {
        std::vector<AtomicLock> copied = *locks;
        for (AtomicLock &lock : copied) {
            if (lock.value != nullptr) {
                lock.value = cloneInto(lock.value, copiedNodes);
            }
        }
        atomicLocks_[copy] = std::move(copied);
    }
    if (const auto *path = Tree::of(node)->namespaceOf(node)) {
        namespaces_[copy] = *path;
    }
    if (const auto *block = Tree::of(node)->blockNamespaceOf(node)) {
        blockNamespaces_[copy] = *block;
    }
    if (const auto *scope = Tree::of(node)->scopeUsingsOf(node)) {
        scopeUsings_[copy] = *scope;
    }
    // A call's written argument names and an explicit type application's arguments are part of
    // what the node means: a copy that drops them turns named and defaulted arguments into
    // positional ones, and `f::<T>` into a call with no type arguments.
    if (const auto *names = Tree::of(node)->argumentNamesOf(node)) {
        argumentNames_[copy] = *names;
    }
    if (const auto *types = Tree::of(node)->typeArgsOf(node)) {
        drefTypeArgs_[copy] = *types;
    }
    // The marks a node carries beside its children are part of what the node means to the type
    // checker and the graph builder: a copied edit block keeps its edit and commit calls and a
    // reference write keeps the mark that says where its source must be a reference, a copied
    // pipeline keeps what the pipe unwraps, a copied `static` call keeps its expansion, and a
    // copied case keeps its guard.
    if (Tree::of(node)->isBlockCommit(node)) {
        blockCommits_.insert(copy);
    }
    if (Tree::of(node)->isBlockEdit(node)) {
        blockEdits_.insert(copy);
    }
    if (Tree::of(node)->isReferenceWrite(node)) {
        referenceWrites_.insert(copy);
    }
    if (Tree::of(node)->isBlockValue(node)) {
        blockValues_.insert(copy);
    }
    if (Tree::of(node)->isTryBlock(node)) {
        tryBlocks_.insert(copy);
    }
    if (Tree::of(node)->isPipe(node)) {
        pipeCalls_.insert(copy);
    }
    if (Tree::of(node)->isStaticCall(node)) {
        staticCalls_.insert(copy);
    }
    if (const auto *fieldTags = Tree::of(node)->fieldTagUsesOf(node)) {
        fieldTagUses_[copy] = *fieldTags;
    }
    if (const auto *guard = Tree::of(node)->caseGuardOf(node)) {
        caseGuards_[copy] = cloneInto(guard, copiedNodes);
    }
    if (const auto *key = Tree::of(node)->caseKeyOf(node)) {
        caseKeys_[copy] = cloneInto(key, copiedNodes);
    }
    if (const auto *formals = Tree::of(node)->bodyFormalsOf(node)) {
        bodyFormals_[copy] = *formals;
    }
    if (const auto *bindings = Tree::of(node)->whereBindingsOf(node)) {
        whereBindings_[copy] = *bindings;
    }
    // A placement's call is a node the tree owns beside the name it stands for: the copy is the
    // same placement, so the call is copied with the name (its callee and arguments have no
    // parent but the call).
    if (const node_ptr_t call = Tree::of(node)->placementCallOf(node)) {
        placementCalls_[copy] = cloneInto(call, copiedNodes);
    }
    if (const auto *arm = Tree::of(node)->funcArmOf(node)) {
        funcArm_[copy] = *arm;
    }
    if (const auto *hoisted = Tree::of(node)->hoistedLiteralNameOf(node)) {
        hoistedLiteralNames_[copy] = *hoisted;
    }
    if (Type *native = Tree::of(node)->nativeValueTypeOf(node)) {
        nativeValues_[copy] = native;
    }
    if (const size_t unpack = Tree::of(node)->unpackCount(node); unpack != 0) {
        unpackCounts_[copy] = unpack;
    }
    for (const Node *child : *node) {
        append(*copy, cloneInto(child, copiedNodes));
    }
    // A composite literal's operand scope comes with its literal: the children are appended in
    // the same order, so the copy of the literal is the copy at its place in the scope.
    if (const node_ptr_t literal = Tree::of(node)->literalScopeOf(node)) {
        for (size_t i = 0; i < node->size(); ++i) {
            if (node->at(i) == literal) {
                literalScopes_[copy] = copy->at(i);
                break;
            }
        }
    }
    if (node->kind_ == NodeKind::FUNC) {
        // The function whose body this one is written in comes with the copy: the copy of the
        // function when the whole body was copied (the instance of a declaration written in a
        // body), and the same function of this tree when only the function itself was copied.
        // The identity is the node, not its origin: the node keeps its id across a copy, while a
        // declaration's origin is its statement's.
        if (const Node *enclosing = Tree::of(node)->enclosingFunctionOf(node);
            enclosing != nullptr) {
            const auto copied = copiedNodes.find(enclosing);
            if (copied != copiedNodes.end()) {
                enclosingFunctions_[copy] = idOf(copied->second);
            } else if (Tree::of(enclosing) == this) {
                enclosingFunctions_[copy] = idOf(enclosing);
            }
        }
        // A lambda's unwritten parameters come with it: the copy is the same lambda.
        if (const auto *params = Tree::of(node)->unwrittenParamsOf(node)) {
            unwrittenParams_[copy] = *params;
        }
        if (const auto *tuples = Tree::of(node)->tupleParamsOf(node)) {
            tupleParams_[copy] = *tuples;
        }
        // A declaration's `when` condition is part of the copy too: the copy is instantiated
        // with the same rules.
        if (const auto *when = Tree::of(node)->whenOf(node)) {
            whenClauses_[copy] =
                WhenClause{cloneInto(when->condition, copiedNodes), when->text, when->origin};
        }
        if (const auto *head = Tree::of(node)->headTypeParamsOf(node)) {
            headTypeParams_[copy] = *head;
        }
        // The module a headed block's body reads comes with it too: the copy is a block head of
        // the same kind, so its body resolves names in the same module.
        if (auto module = Tree::of(node)->blockHeadModuleOf(node); module != nullptr) {
            blockHeadModules_[copy] = std::move(module);
        }
        if (const int kind = Tree::of(node)->blockKindOf(node); kind != 0) {
            blockKinds_[copy] = kind;
        }
        if (const auto *types = Tree::of(node)->typeArgsOf(node); types != nullptr) {
            drefTypeArgs_[copy] = *types;
        }
        // The construction mark comes with the copy, and names the copy: a specialized body's
        // commit call is the same construction the block's lowering made, and the original's
        // address would name a node this copy is not.
        if (Tree::of(node)->isBlockCommit(node)) {
            blockCommits_.insert(copy);
        }
        // The defaults of the declaration's parameters come with it too: the copy is called
        // with the same rules.
        if (const auto *defaults = Tree::of(node)->parameterDefaultsOf(node)) {
            const auto copyOf = [&](const std::vector<ParameterDefault> &written) {
                std::vector<ParameterDefault> copies;
                copies.reserve(written.size());
                for (const ParameterDefault &one : written) {
                    copies.push_back(
                        {one.expr != nullptr ? cloneInto(one.expr, copiedNodes) : nullptr,
                         one.origin});
                }
                return copies;
            };
            parameterDefaults_[copy] =
                ParameterDefaults{copyOf(defaults->with), copyOf(defaults->norm)};
        }
    }
    return copy;
}

// =============================================================================
// Text
// =============================================================================

std::string Node::toString() const {
    switch (kind_) {
    case NodeKind::DATA: {
        const data_ptr_t &value = data();
        std::string text        = "DATA: " + pointerToHex(value.get()) + ", ";
        text += value->type() ? value->type()->toString() : std::string("null");
        return text + ", " + value->toString();
    }
    case NodeKind::TYPE:
        return "TYPE: " + dataType()->toString();
    case NodeKind::DECL:
        return "DECL: " + std::string(isFunc() ? "func " : "type ") + name();
    case NodeKind::FUNC:
        return "FUNC: " + (name().empty()
                               ? std::string(decoratedBlock() ? "(decorated block)" : "(anonymous)")
                               : name());
    case NodeKind::NREF:
        return "NREF: " + name();
    case NodeKind::DREF:
        return "DREF: " + name();
    case NodeKind::LINK:
        return "LINK: argcnt=" + std::to_string(argCount());
    case NodeKind::ASSIGN: {
        std::string text = "ASSIGN: " + to_string(assignmentForm());
        if (!assignmentOperator().empty()) {
            text += " " + assignmentOperator();
        }
        return text;
    }
    case NodeKind::WITH:
        return "WITH: argcnt=" + std::to_string(argCount());
    case NodeKind::TAPP:
        return "TAPP";
    case NodeKind::ACCS:
        return "ACCS: " + (accessByIndex() ? std::to_string(accessIndex()) : accessKey());
    case NodeKind::PICK:
        switch (branchKind()) {
        case BranchKind::NullThen:
            return "PICK: ??";
        case BranchKind::ErrorThen:
            return "PICK: !!";
        case BranchKind::LogicalAnd:
            return "PICK: &&";
        case BranchKind::LogicalOr:
            return "PICK: ||";
        case BranchKind::Unwrap:
            return "PICK: !";
        default:
            return "PICK";
        }
    case NodeKind::CASE:
        switch (caseType()) {
        case CaseType::Value:
            return "CASE: (value)";
        case CaseType::True:
            return "CASE: (true)";
        case CaseType::Else:
            return "CASE: (else)";
        case CaseType::Bind:
            return "CASE: (bind " + binding() + ")";
        case CaseType::Enum: {
            const EnumCase &pattern = enumCase();
            std::string text        = "CASE: (" + *pattern.label;
            if (const node_ptr_t key = Tree::of(this)->caseKeyOf(this)) {
                text += "::[" + key->toString() + "]";
            }
            text += enumStructPattern() ? " { " : "(";
            for (size_t i = 0; i < pattern.count; ++i) {
                if (i > 0) {
                    text += ", ";
                }
                if (enumStructPattern()) {
                    text += *pattern.fields[i];
                    if (!pattern.bindings[i]->empty() &&
                        *pattern.bindings[i] != *pattern.fields[i]) {
                        text += ": " + *pattern.bindings[i];
                    }
                } else {
                    text += pattern.bindings[i]->empty() ? "_" : *pattern.bindings[i];
                }
            }
            text += enumStructPattern() ? " }" : ")";
            return text + ")";
        }
        default:
            return "CASE: (error " + binding() + ")";
        }
    case NodeKind::TMTCH:
        return "TMTCH";
    case NodeKind::SFOR: {
        std::string text = "SFOR: " + staticForValueName() + ", " + staticForTypeName();
        if (staticForTagsName() != "_" && !staticForTagsName().empty()) {
            text += ", " + staticForTagsName();
        }
        return text;
    }
    case NodeKind::SACC:
        return "SACC";
    case NodeKind::SERR:
        return "SERR";
    case NodeKind::EVAR:
        return "EVAR: " + enumVariantValueTypeName();
    case NodeKind::SPRD:
        return "SPRD";
    case NodeKind::SCOMP: {
        const char *kind = comprehensionSameShape() ? "same shape"
                           : comprehensionIsStruct() ? "struct"
                                                     : "tuple";
        return std::string("SCOMP: ") + kind;
    }
    case NodeKind::SLOOP: {
        std::string text = "SLOOP: ";
        for (size_t j = 0; j < staticLoopStateCount(); ++j) {
            text += (j == 0 ? "" : ", ") + staticLoopStateName(j);
        }
        text += " for (" + staticLoopValueName() + ", " + staticLoopTypeName();
        if (staticLoopTagsName() != "_" && !staticLoopTagsName().empty()) {
            text += ", " + staticLoopTagsName();
        }
        return text + ")";
    }
    case NodeKind::TCASE: {
        std::string text = "TCASE: (";
        bool first       = true;
        for (const TypeCaseKind kind :
             {TypeCaseKind::Struct,
              TypeCaseKind::Tuple,
              TypeCaseKind::Array,
              TypeCaseKind::Func,
              TypeCaseKind::Nullable,
              TypeCaseKind::Fallible,
              TypeCaseKind::Map,
              TypeCaseKind::Set,
              TypeCaseKind::Wildcard}) {
            if ((typeCasePatterns() & typeCaseBit(kind)) == 0) {
                continue;
            }
            text += first ? "" : " | ";
            first = false;
            switch (kind) {
            case TypeCaseKind::Struct:
                text += "struct";
                break;
            case TypeCaseKind::Tuple:
                text += "tuple";
                break;
            case TypeCaseKind::Array:
                text += "array";
                break;
            case TypeCaseKind::Func:
                text += "func";
                break;
            case TypeCaseKind::Nullable:
                text += "nullable";
                break;
            case TypeCaseKind::Fallible:
                text += "fallible";
                break;
            case TypeCaseKind::Map:
                text += "map";
                break;
            case TypeCaseKind::Set:
                text += "set";
                break;
            case TypeCaseKind::Wildcard:
                text += "_";
                break;
            case TypeCaseKind::Identity:
            case TypeCaseKind::Tag:
                break;
            }
        }
        for (size_t i = 0; i < typeCaseTagCount(); ++i) {
            text += first ? "" : " | ";
            first = false;
            text += "#" + typeCaseTagAt(i);
        }
        for (size_t i = 0; i < typeCaseTypeCount(); ++i) {
            text += first ? "" : " | ";
            first = false;
            text += typeCaseTypeAt(i)->toString();
        }
        return text + ")";
    }
    case NodeKind::CAST:
        return "CAST: " + targetType()->toString();
    case NodeKind::EXIT:
        return "EXIT: " + to_string(exitType());
    case NodeKind::EXEC:
        return synced() ? "SYNC" : atomic() ? "ATOMIC" : "EXEC";
    case NodeKind::EACH: {
        return std::string("EACH: ") + (eachKeeps() ? "keep" : "position") + " (" +
               eachElementName() + ")";
    }
    case NodeKind::COMPREHENSION: {
        std::string text = std::string("COMPREHENSION: ") +
                           camel::core::repetitionFormName(eachForm()) +
                           (eachArrived() ? " arrived" : "") + " (";
        for (size_t i = 0; i < eachNameCount(); ++i) {
            text += (i == 0 ? "" : ", ") + eachElementName(i);
        }
        return text + ")";
    }
    case NodeKind::LOOP: {
        std::string text = std::string("LOOP: ") + camel::core::loopKindName(loopKind()) + " (";
        for (size_t j = 0; j < loopStateCount(); ++j) {
            text += (j == 0 ? "" : ", ") + loopStateName(j);
        }
        text += ")";
        if (camel::core::loopHasIterable(loopKind())) {
            text += loopElementCount() == 1 ? " in " : " in (";
            for (size_t i = 0; i < loopElementCount(); ++i) {
                text += (i == 0 ? "" : ", ") + loopElementName(i);
            }
            text += loopElementCount() == 1 ? "" : ")";
        }
        return text;
    }
    case NodeKind::EXPT: {
        std::string text = "EXPT: [";
        for (size_t i = 0; i < exportCount(); ++i) {
            text += (i == 0 ? "" : ", ") + exportName(i);
        }
        return text + "]";
    }
    default:
        return to_string(kind_); // VARI, ANNO
    }
}

namespace {

/// One line per node, children below their parent. `ancestorsLast[i]` says whether the
/// ancestor at depth i + 1 is the last child of its parent: under such an ancestor the
/// column is blank, under any other it carries the line down to the next sibling.
void printNode(
    std::ostream &os, const Node &node, std::vector<bool> &ancestorsLast, bool isRoot,
    bool isLast) {
    if (!isRoot) {
        for (const bool last : ancestorsLast) {
            os << (last ? "   " : "|  ");
        }
        os << (isLast ? "\\-" : "|-");
    }
    os << node.toString() << std::endl;
    if (!isRoot) {
        ancestorsLast.push_back(isLast);
    }
    for (size_t i = 0; i < node.size(); ++i) {
        printNode(os, *node.at(i), ancestorsLast, false, i + 1 == node.size());
    }
    if (!isRoot) {
        ancestorsLast.pop_back();
    }
}

} // namespace

void Tree::print(std::ostream &os) const {
    if (root_ != nullptr) {
        std::vector<bool> ancestorsLast;
        printNode(os, *root_, ancestorsLast, true, true);
    }
}

std::string
sourceTextOf(const camel::source::SourceContext *sourceContext, const node_ptr_t &expr) {
    if (sourceContext == nullptr || expr == nullptr) {
        return {};
    }
    // The span of a node covers what the node itself was made from (the argument list of a
    // call, the operator of an expression): the expression is the union with its operands.
    camel::source::source_file_id_t fileId = camel::source::kInvalidSourceFileId;
    size_t start = 0, end = 0;
    bool consistent                                    = true;
    std::function<void(const node_ptr_t &, int)> cover = [&](const node_ptr_t &node, int depth) {
        if (node == nullptr || depth > 32) {
            return;
        }
        const auto *record = sourceContext->origin(node->origin());
        const auto *span   = record ? sourceContext->span(record->primarySpan) : nullptr;
        if (span != nullptr && span->valid() && span->endOffset > span->startOffset) {
            if (fileId == camel::source::kInvalidSourceFileId) {
                fileId = span->fileId;
                start  = span->startOffset;
                end    = span->endOffset;
            } else if (fileId != span->fileId) {
                consistent = false;
            } else {
                start = std::min(start, span->startOffset);
                end   = std::max(end, span->endOffset);
            }
        }
        for (size_t i = 0; i < node->size(); ++i) {
            cover(node->at(i), depth + 1);
        }
    };
    cover(expr, 0);
    const auto *file =
        fileId != camel::source::kInvalidSourceFileId ? sourceContext->sourceFile(fileId) : nullptr;
    if (!consistent || file == nullptr || end > file->content.size() || end - start > 60) {
        return {};
    }
    const std::string text = file->content.substr(start, end - start);
    // Quoted only when it is certainly one expression on one line.
    int depth = 0;
    for (const char c : text) {
        if (c == '\r' || c == '\n') {
            return {};
        }
        depth += (c == '(' || c == '[' || c == '{')   ? 1
                 : (c == ')' || c == ']' || c == '}') ? -1
                                                      : 0;
        if (depth < 0) {
            return {};
        }
    }
    return depth == 0 ? text : std::string();
}

} // namespace camel::compile::gct
