// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/parse/ast/rule_head.h"

#include "camel/parse/syntax/cst.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace camel::parse::ast {

namespace {

/// The arguments a call was given: the nodes of its argument list, without the commas. `(a, b)` is a
/// `ParentArgues` holding an `ArgumentList` holding an `IndexValues`, and the commas are tokens at
/// the level that holds the arguments -- so counting the children of the list counts the commas too
/// and `f(a, b)` comes out as three operands. Descend to the level that holds the arguments and count
/// its nodes.
uint32_t argumentCountOf(syntax::Node argues) {
    syntax::Node list = argues;
    for (;;) {
        syntax::Node inner;
        for (size_t index = 0; index < list->childCount() && !inner; ++index) {
            const syntax::Child child = list->child(index);
            if (!child->isNode()) {
                continue;
            }
            const std::string_view kind = syntax::nodeKindName(child->node()->kind());
            if (kind == "ArgumentList" || kind == "IndexValues") {
                inner = child->node();
            }
        }
        if (!inner) {
            break;
        }
        list = inner;
    }
    uint32_t count = 0;
    for (size_t index = 0; index < list->childCount(); ++index) {
        if (list->child(index)->isNode()) {
            ++count;
        }
    }
    return count;
}

/// The expression a block hands on: its last statement when that is an expression (a block hands
/// on the expression its own last statement is), and none when the block ends in a declaration,
/// a `return` or nothing. A side written as `{ s1; s2; e }` is answered by `e`, the value whose
/// operator the rule is filed under; the statements before it are the pattern the engine reads.
syntax::Node valueOfBlock(syntax::Node block) {
    for (;;) {
        if (!block || std::string_view(syntax::nodeKindName(block->kind())) != "StmtBlock") {
            return block;
        }
        syntax::Node list;
        for (size_t index = 0; index < block->childCount() && !list; ++index) {
            const syntax::Child child = block->child(index);
            if (child->isNode() &&
                std::string_view(syntax::nodeKindName(child->node()->kind())) == "StmtList") {
                list = child->node();
            }
        }
        if (!list) {
            return {};
        }
        syntax::Node last;
        for (size_t index = 0; index < list->childCount(); ++index) {
            const syntax::Child child = list->child(index);
            if (child->isNode()) {
                last = child->node();
            }
        }
        if (!last) {
            return {};
        }
        if (last->isExpr()) {
            return last;
        }
        if (std::string_view(syntax::nodeKindName(last->kind())) != "StmtBlock") {
            return {};
        }
        block = last;
    }
}

/// The initializer a `let` in the block binds `name` to: `{ let m = x * y; m }` binds `m` to
/// `x * y`. A name the block does not bind with a `let` (a `var`, a rule parameter, a name from
/// outside the block) gives nothing.
syntax::Node letInitializerOf(syntax::Node block, const std::string &name) {
    if (!block || std::string_view(syntax::nodeKindName(block->kind())) != "StmtBlock") {
        return {};
    }
    syntax::Node list;
    for (size_t index = 0; index < block->childCount() && !list; ++index) {
        const syntax::Child child = block->child(index);
        if (child->isNode() &&
            std::string_view(syntax::nodeKindName(child->node()->kind())) == "StmtList") {
            list = child->node();
        }
    }
    if (!list) {
        return {};
    }
    for (size_t index = 0; index < list->childCount(); ++index) {
        const syntax::Child child = list->child(index);
        if (!child->isNode()) {
            continue;
        }
        syntax::Node statement = child->node();
        if (std::string_view(syntax::nodeKindName(statement->kind())) != "DataDecl" ||
            !statement->has(syntax::TokenKind::KwLet)) {
            continue;
        }
        const auto idents = statement->get<syntax::cst::IdentList>();
        if (!idents) {
            continue;
        }
        bool binds = false;
        for (const auto ident : idents->all<syntax::cst::IdentDef>()) {
            if (ident->text() == name) {
                binds = true;
                break;
            }
        }
        if (!binds) {
            continue;
        }
        const auto values = statement->get<syntax::cst::DataList>();
        if (!values || values->exprs().empty()) {
            return {};
        }
        return values->expr(0);
    }
    return {};
}

} // namespace

std::string leftHeadOf(syntax::Node left, std::string &shape, uint32_t &arity) {
    shape.clear();
    arity = 0;
    if (!left) {
        shape = "nothing";
        return {};
    }
    // A block side is filed under the head of the expression it hands on (`{ set(r, v); get(r) }`
    // is a `get` rule): the value is what the match replaces and the pattern's root.
    if (std::string_view(syntax::nodeKindName(left->kind())) == "StmtBlock") {
        syntax::Node block = left;
        left               = valueOfBlock(block);
        if (!left) {
            shape = "statementblock";
            return {};
        }
        // A block that names its value with a `let` (`{ let m = x * y; m }`): the value is the
        // name, and the head is the head of what the name was bound to. The name is the matched
        // value's own (graph-editing README 16.1), so the rule is filed under how the value is
        // written -- the pattern's root -- and not under the name.
        for (int depth = 0; depth < 8; ++depth) {
            syntax::Node expr = left;
            while (expr && expr->childCount() == 1) {
                const syntax::Child only = expr->child(0);
                if (!only->isNode()) {
                    break;
                }
                expr = only->node();
            }
            if (!expr) {
                break;
            }
            // A name operand is a `RefData` holding the token it was written with, not a node
            // with no children: the kind is what says the expression is just a name.
            if (std::string_view(syntax::nodeKindName(expr->kind())) != "RefData") {
                break;
            }
            const std::string name = expr->text();
            if (name.empty()) {
                break;
            }
            syntax::Node bound = letInitializerOf(block, name);
            if (!bound) {
                break;
            }
            left = bound;
        }
    }
    // Down through the layers that hold one expression: the expression grammar has a level per
    // precedence, so `x + w` reaches the operator only after the single-child layers above it
    // (assign, logical or, ...) are stepped through.
    syntax::Node current = left;
    while (current && current->childCount() == 1) {
        const syntax::Child only = current->child(0);
        if (!only->isNode()) {
            break;
        }
        current = only->node();
    }
    if (!current) {
        shape = "nothing";
        return {};
    }
    // The operator: the one token among the children of a binary or prefix node (`a + b` has
    // three children, `-a` two), and the callee's name for a call, whose children are the
    // callee and the argument list and no operator token at all.
    size_t tokenCount = 0;
    size_t nodeCount  = 0;
    syntax::TokenRef operatorToken;
    syntax::Node firstNode;
    syntax::Node secondNode;
    syntax::Node argues;
    for (size_t index = 0; index < current->childCount(); ++index) {
        const syntax::Child child = current->child(index);
        if (child->isToken()) {
            ++tokenCount;
            operatorToken = child->token();
        } else if (child->isNode()) {
            if (nodeCount == 0) {
                firstNode = child->node();
            } else if (nodeCount == 1) {
                secondNode = child->node();
            }
            if (std::string_view(syntax::nodeKindName(child->node()->kind())) == "ParentArgues") {
                argues = child->node();
            }
            ++nodeCount;
        }
    }
    if (tokenCount == 1 && nodeCount >= 1) {
        // How many operands the operator was given, not how it is spelled: `-a` has one and
        // `a - b` has two, and they are `__neg__` and `__sub__` to the compiler.
        arity = static_cast<uint32_t>(nodeCount);
        return operatorToken.text();
    }
    if (tokenCount == 0 && firstNode && argues) {
        // `f(a, b)` is filed under `f` with one operand per argument: the argument list is the
        // `ParentArgues` child, and its arguments are what it holds, not the commas between them. The
        // head is the callee written before it, whether or not it also names its own types
        // (`f::<T>(a, b)`: the `TypeArguments` child sits between the callee and the arguments).
        arity = argumentCountOf(argues);
        return firstNode->text();
    }
    if (tokenCount == 0 && nodeCount >= 2 && firstNode) {
        // No `ParentArgues` was found: a two-node node with no operator token. Nothing in the tree is
        // filed this way today; the count descends into an argument list the way a call's does, so a
        // shape that reaches here is filed by its arguments rather than by its apostrophes.
        arity = argumentCountOf(secondNode);
        return firstNode->text();
    }
    shape = std::string(syntax::nodeKindName(current->kind()));
    return {};
}

namespace {

/// The first call inside `node`, as the name it calls: a node with no operator token of its own
/// and at least two children, the callee and its argument list (`f(a, b)`). The right side of a
/// rule is `(dx, dw) => add_tangent(x, w, dx, dw)`, so this finds `add_tangent`. A call may also
/// name its own type arguments -- `(bx: Lift<T>) => mul_batch::<T>(bx)` -- and then the arguments are
/// the third child, behind the `TypeArguments` the callee carries: the name to call is still the
/// callee, and a rule whose right side needs an explicit type argument is a rule like any other.
std::string firstCallIn(syntax::Node node) {
    if (!node) {
        return {};
    }
    size_t nodes = 0;
    syntax::Node first;
    syntax::Node second;
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (!child->isNode()) {
            continue;
        }
        if (nodes == 0) {
            first = child->node();
        } else if (nodes == 1) {
            second = child->node();
        }
        ++nodes;
    }
    if (nodes >= 2 && first && second) {
        // The callee is the first child and the arguments (or the type arguments the callee carries
        // before them, `f::<T>(a)`) the second. No token requirement: a callee that names its own
        // types writes its `::` `<` and `>` among the children of the same node, so requiring none
        // would read exactly the calls this case is here for as "calls nothing".
        const std::string_view kind = syntax::nodeKindName(second->kind());
        if (kind == "ParentArgues" || kind == "TypeArguments") {
            return first->text();
        }
    }
    // The layers above an expression hold one child each for the precedence levels; a lambda
    // holds its parameters and its body. Descend into every child and take the first answer.
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (!child->isNode()) {
            continue;
        }
        std::string found = firstCallIn(child->node());
        if (!found.empty()) {
            return found;
        }
    }
    return {};
}

/// The names the left side binds, collected in order: a leaf that is written as an identifier.
/// The layers above an expression hold one child each (the precedence levels), so they are stepped
/// through; an operator node is stepped into for its operands; a leaf is where a name is written.
void collectNames(syntax::Node node, std::vector<std::string> &names) {
    if (!node) {
        return;
    }
    size_t tokens = 0;
    std::vector<syntax::Node> children;
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (child->isToken()) {
            ++tokens;
        } else if (child->isNode()) {
            children.push_back(child->node());
        }
    }
    if (tokens == 0 && children.size() == 1) {
        collectNames(children.front(), names);
        return;
    }
    if (children.empty()) {
        const std::string text = node->text();
        if (!text.empty() &&
            (std::isalpha(static_cast<unsigned char>(text.front())) || text.front() == '_')) {
            if (std::find(names.begin(), names.end(), text) == names.end()) {
                names.push_back(text);
            }
        }
        return;
    }
    for (const syntax::Node &child : children) {
        collectNames(child, names);
    }
}

} // namespace

namespace {

/// Whether the subtree holds a spread (`...xs`): a `RestValue` node.
bool restIn(syntax::Node node) {
    if (!node) {
        return false;
    }
    if (std::string_view(syntax::nodeKindName(node->kind())) == "RestValue") {
        return true;
    }
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (child->isNode() && restIn(child->node())) {
            return true;
        }
    }
    return false;
}

/// The argument nodes of a call node (`h(a, b)` gives `a` and `b`, without the commas), or the
/// node children of any other node. The layers between a call and its arguments (`ParentArgues`,
/// `ArgumentList`, `IndexValues`) hold no operand of the graph, so they are stepped through.
std::vector<syntax::Node> operandChildrenOf(syntax::Node node) {
    std::vector<syntax::Node> children;
    syntax::Node list = node;
    // A call's arguments live behind `ParentArgues` and its list layers; descend to the level
    // that holds the arguments (`argumentCountOf` steps the same way).
    for (;;) {
        syntax::Node inner;
        for (size_t index = 0; index < list->childCount() && !inner; ++index) {
            const syntax::Child child = list->child(index);
            if (!child->isNode()) {
                continue;
            }
            const std::string_view kind = syntax::nodeKindName(child->node()->kind());
            if (kind == "ParentArgues" || kind == "ArgumentList" || kind == "IndexValues") {
                inner = child->node();
            }
        }
        if (!inner) {
            break;
        }
        list = inner;
    }
    for (size_t index = 0; index < list->childCount(); ++index) {
        const syntax::Child child = list->child(index);
        if (child->isNode()) {
            children.push_back(child->node());
        }
    }
    if (!children.empty() && list != node) {
        return children; // the arguments of a call
    }
    // Not a call: every node child is an operand (an operator's operands, a tuple's members).
    return children;
}

/// Whether `node` is a call: it has a `ParentArgues` child and a callee before it.
bool isCallNode(syntax::Node node, syntax::Node &argues) {
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (child->isNode() &&
            std::string_view(syntax::nodeKindName(child->node()->kind())) == "ParentArgues") {
            argues = child->node();
            return true;
        }
    }
    return false;
}

/// How many fixed items the list writes before and after the one that holds the spread:
/// `h(a, ...xs, b)` gives 1 and 1, `(a, ...xs)` gives 1 and 0. A spread is a direct item or an
/// item that holds it (`h((...xs))` is not a site: the tuple is).
bool spreadPosition(const std::vector<syntax::Node> &operands, uint32_t &before, uint32_t &after) {
    for (size_t i = 0; i < operands.size(); ++i) {
        if (restIn(operands[i])) {
            before = static_cast<uint32_t>(i);
            after  = static_cast<uint32_t>(operands.size() - 1 - i);
            return true;
        }
    }
    return false;
}

/// The innermost call, tuple or operator node the left side writes a spread within, read into the
/// site the rule index files: the head the node answers by (`h` for `h(a, ...xs)`, the operator
/// token for `a + b`), how many operands it is written with, whether it is a tuple, the path of
/// operand indices from the expression's root down to it (empty for the root itself), and how many
/// fixed items the list writes before and after the spread. `graph.cn.md` 3.1: a pack parameter
/// matches a run in the argument list or tuple it is written in, and the commutative question is
/// asked of that call alone -- `h(...xs) + 1` writes the pack in `h`, not in `+`.
bool packSiteOf(syntax::Node node, camel::core::RulePackSite &site) {
    if (!node) {
        return false;
    }
    if (std::string_view(syntax::nodeKindName(node->kind())) == "RestValue") {
        return false; // the spread itself is written in its parent's argument list or tuple
    }
    syntax::Node argues;
    const bool call      = isCallNode(node, argues);
    const bool tupleNode = std::string_view(syntax::nodeKindName(node->kind())) == "TupleData";
    size_t tokens        = 0;
    size_t nodeChildren  = 0;
    for (size_t index = 0; index < node->childCount(); ++index) {
        const syntax::Child child = node->child(index);
        if (child->isToken()) {
            ++tokens;
        } else if (child->isNode()) {
            ++nodeChildren;
        }
    }
    const bool operatorNode = !call && !tupleNode && tokens == 1 && nodeChildren >= 1;
    const std::vector<syntax::Node> operands = operandChildrenOf(node);
    // A wrapper (one expression layer, no token of its own): not an operand edge, and it adds no
    // step to the path.
    if (!call && !tupleNode && !operatorNode && operands.size() == 1 && tokens == 0) {
        return packSiteOf(operands.front(), site);
    }
    // `(e)` is a parenthesized expression, not a tuple (the tuple of one member is `(e,)`): the
    // AST gives it the node of `e`, and the parser's brackets are the only children around the
    // list. It is therefore no operand edge either, and adds no step to the path.
    if (tupleNode && tokens == 2 && nodeChildren == 1) {
        syntax::Node held;
        for (size_t index = 0; index < node->childCount(); ++index) {
            const syntax::Child child = node->child(index);
            if (child->isNode()) {
                held = child->node();
            }
        }
        if (held && std::string_view(syntax::nodeKindName(held->kind())) == "DataList") {
            return packSiteOf(held, site);
        }
    }
    // The innermost node that writes the spread: a child that has one answers first.
    for (size_t i = 0; i < operands.size(); ++i) {
        camel::core::RulePackSite child;
        if (packSiteOf(operands[i], child)) {
            site = std::move(child);
            site.path.insert(site.path.begin(), static_cast<uint32_t>(i));
            return true;
        }
    }
    if (!restIn(node)) {
        return false;
    }
    if (call) {
        // `h(a, ...xs)`: the callee names the head, the argument list counts the arguments.
        for (size_t index = 0; index < node->childCount(); ++index) {
            const syntax::Child child = node->child(index);
            if (child->isNode() && child->node() != argues) {
                site.head  = child->node()->text();
                site.arity = argumentCountOf(argues);
                spreadPosition(operands, site.before, site.after);
                return true;
            }
        }
        return false;
    }
    if (tupleNode) {
        site.tuple = true;
        site.arity = argumentCountOf(node);
        spreadPosition(operands, site.before, site.after);
        return true;
    }
    if (operatorNode) {
        for (size_t index = 0; index < node->childCount(); ++index) {
            const syntax::Child child = node->child(index);
            if (child->isToken()) {
                site.head = child->token().text();
                break;
            }
        }
        site.arity = static_cast<uint32_t>(nodeChildren);
        site.token = true;
        spreadPosition(operands, site.before, site.after);
        return true;
    }
    return false;
}

} // namespace

camel::core::RulePackSite packSiteHeadOf(syntax::Node left) {
    camel::core::RulePackSite site;
    if (!left) {
        return site;
    }
    if (std::string_view(syntax::nodeKindName(left->kind())) == "StmtBlock") {
        syntax::Node block = left;
        left               = valueOfBlock(block);
        if (!left) {
            return site;
        }
        // A block that names its value with a `let` (`{ let m = h(...xs) + 1; m }`) is filed under
        // the head of what the name was bound to (`leftHeadOf`); the pack site is read from that
        // expression for the same reason.
        for (int depth = 0; depth < 8; ++depth) {
            syntax::Node expr = left;
            while (expr && expr->childCount() == 1) {
                const syntax::Child only = expr->child(0);
                if (!only->isNode()) {
                    break;
                }
                expr = only->node();
            }
            if (!expr || std::string_view(syntax::nodeKindName(expr->kind())) != "RefData") {
                break;
            }
            const std::string name = expr->text();
            if (name.empty()) {
                break;
            }
            syntax::Node bound = letInitializerOf(block, name);
            if (!bound) {
                break;
            }
            left = bound;
        }
    }
    // The layers that hold one expression (the precedence levels) are not a site of their own.
    if (!packSiteOf(left, site)) {
        return {};
    }
    return site;
}

std::string rightCalleeOf(syntax::Node right) {
    // A block right side calls the function its value calls; the statements before the value are
    // the order of the block, not the function a family transform would hand the batch to.
    if (right && std::string_view(syntax::nodeKindName(right->kind())) == "StmtBlock") {
        right = valueOfBlock(right);
    }
    return firstCallIn(right);
}

std::string variableNamesOf(syntax::Node left) {
    std::vector<std::string> names;
    collectNames(left, names);
    std::string joined;
    for (const std::string &name : names) {
        if (!joined.empty()) {
            joined += ',';
        }
        joined += name;
    }
    return joined;
}

std::string outerNamesUsedInRight(syntax::Node left, syntax::Node right) {
    // The same leaf walk on both sides: the left answers which names the pattern binds, the right
    // which names it writes, and what both answer is the dependency the refusal is about. The right
    // side's own parameters (`bx`, `bw`), its type names and the functions it calls are not the
    // left's names, so they do not appear in the answer.
    std::vector<std::string> bound;
    collectNames(left, bound);
    if (bound.empty()) {
        return {};
    }
    std::vector<std::string> written;
    collectNames(right, written);
    std::string used;
    for (const std::string &name : written) {
        if (std::find(bound.begin(), bound.end(), name) == bound.end()) {
            continue;
        }
        if (!used.empty()) {
            used += ',';
        }
        used += name;
    }
    return used;
}

} // namespace camel::parse::ast
