// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The generic templates a unit's interface carries: the code behind
 * `Builder::templateInterfaceFacts`, whose declaration says what the facts are. A generic
 * function is a template, not a graph of the unit -- its instances are built by the units that
 * call it -- so an importer compiles its instances against the declaration, body included. The
 * digest is the declaration as a name-resolved declaration: the GCT of the template (node kinds
 * and payloads, positions left out, so comments and spacing are not in it), with the interface
 * facts of the declarations its names reach. A non-generic function reaches by its interface
 * (declared signature, the resources and the captures its body settled to) and not by its body;
 * a top-level value and a type reach by their declaration; a template reaches by its own digest,
 * and templates that reach each other are one digest.
 *
 * The names are resolved against the unit's own top-level declarations, the templates included.
 * A name of another module is covered by that module's interface fingerprint: every importer's
 * key carries the interfaces of its whole import closure, which holds the templates' digests of
 * every module the closure names.
 */

#include "builder.h"

#include "camel/compile/cache/unit_interface.h"
#include "camel/compile/gct.h"
#include "camel/compile/template.h"
#include "camel/core/type/composite/func.h"
#include "camel/utils/sha256.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::compile::gir {

namespace {

/// The canonical text of one declaration subtree: kind and payload of every node, in pre-order.
/// A constant prints its type and its value text, never the address of the value it holds.
void appendNodeText(const GCT::Node *node, std::string &out) {
    if (node == nullptr) {
        out += "(null)\n";
        return;
    }
    if (node->type() == GCT::NodeKind::DATA) {
        const auto &value = node->data();
        out += "DATA: ";
        out += (value != nullptr && value->type() != nullptr) ? value->type()->toString() : "null";
        out += " = ";
        out += value != nullptr ? value->toString() : "";
        out += "\n";
    } else {
        out += node->toString();
        out += "\n";
    }
    for (std::size_t i = 0; i < node->size(); ++i) {
        appendNodeText(node->at(i), out);
    }
}

/// The names and type texts a template's body carries, for resolving the declarations it reaches.
void collectReachedNames(
    const GCT::Node *node, std::set<std::string> &names, std::set<std::string> &types) {
    if (node == nullptr) {
        return;
    }
    if (node->type() == GCT::NodeKind::NREF || node->type() == GCT::NodeKind::DREF) {
        if (!node->name().empty() && node->name() != GCT::kDiscardName) {
            names.insert(node->name());
        }
    } else if (node->type() == GCT::NodeKind::TYPE) {
        if (node->dataType() != nullptr) {
            types.insert(node->dataType()->toString());
        }
    }
    for (std::size_t i = 0; i < node->size(); ++i) {
        collectReachedNames(node->at(i), names, types);
    }
}

/// The part of a written name after its last `::`; a name without one is its own part.
std::string leafOf(const std::string &name) {
    const auto at = name.rfind("::");
    return at == std::string::npos ? name : name.substr(at + 2);
}

/// Whether a written name may name a declaration the module calls `candidate`.
bool namesDeclaration(const std::string &written, const std::string &candidate) {
    return written == candidate || leafOf(written) == candidate || written == leafOf(candidate) ||
           leafOf(written) == leafOf(candidate);
}

/// One template the unit declares at its top level, with its body's text and reached names.
struct TemplateNode {
    const camel::compile::Template *tmpl = nullptr;
    std::string body;
    std::set<std::string> names;
    std::set<std::string> types;
};

} // namespace

std::vector<camel::compile::cache::UnitInterfaceTemplate>
Builder::templateInterfaceFacts(const ModuleUnit &unit) const {
    using camel::compile::cache::UnitInterfaceTemplate;
    std::vector<UnitInterfaceTemplate> out;
    if (program_ == nullptr || unit.module == nullptr || unit.tree == nullptr) {
        return out;
    }
    const std::string moduleKey = unit.module->name();
    const GCT::node_ptr_t root  = unit.tree->root();
    if (root == nullptr) {
        return out;
    }

    // The unit's top-level templates, in declaration order: a function child of the module's root
    // that the template store knows. A template declared inside a function's body is part of that
    // function's declaration (its GCT is in the function's subtree) and is not a template of the
    // module.
    std::vector<TemplateNode> nodes;
    std::unordered_map<const GCT::Node *, std::size_t> nodeOf;
    std::function<void(const GCT::node_ptr_t &, bool)> walk = [&](const GCT::node_ptr_t &node,
                                                                  bool insideBody) {
        if (node == nullptr) {
            return;
        }
        if (node->type() == GCT::NodeKind::FUNC) {
            if (!insideBody) {
                if (const camel::compile::Template *tmpl = program_->templateStore_.find(node);
                    tmpl != nullptr && nodeOf.find(tmpl->func) == nodeOf.end()) {
                    TemplateNode one;
                    one.tmpl = tmpl;
                    appendNodeText(node, one.body);
                    collectReachedNames(node, one.names, one.types);
                    nodeOf.emplace(tmpl->func, nodes.size());
                    nodes.push_back(std::move(one));
                }
            }
            // Children after the type are the body, the `when` clause and the defaults: a
            // function written inside any of them is not a template of the module.
            for (std::size_t i = 1; i < node->size(); ++i) {
                walk(node->at(i), true);
            }
            return;
        }
        for (std::size_t i = 0; i < node->size(); ++i) {
            walk(node->at(i), insideBody);
        }
    };
    walk(root, false);

    // Which of them the module exports, read from the export surface itself: the entity whose
    // template payload holds the template.
    std::unordered_set<const GCT::Node *> exported;
    exports().forEachExportedEntity(
        *unit.module,
        [&](const ::Reference &, const camel::core::module::entity &ent) {
            for (const auto &tmpl : camel::compile::templatesOfEntity(ent)) {
                if (tmpl != nullptr && tmpl->func != nullptr &&
                    nodeOf.find(tmpl->func) != nodeOf.end()) {
                    exported.insert(tmpl->func);
                }
            }
        });
    if (exported.empty()) {
        return out;
    }

    // The unit's own top-level declarations the names reach: function graphs by the names they
    // bind, values by the names they bind, types by the names the tree declares.
    std::vector<std::string> typeDeclarationNames;
    for (std::size_t i = 0; i < root->size(); ++i) {
        const GCT::node_ptr_t &child = root->at(i);
        if (child != nullptr && child->type() == GCT::NodeKind::DECL && !child->name().empty()) {
            typeDeclarationNames.push_back(child->name());
        }
    }
    // A type declaration's own subtree, by name, for the fact that stands for it.
    const auto typeDeclarationText = [&](const std::string &written) -> std::string {
        for (std::size_t i = 0; i < root->size(); ++i) {
            const GCT::node_ptr_t &child = root->at(i);
            if (child == nullptr || child->type() != GCT::NodeKind::DECL || child->name().empty()) {
                continue;
            }
            if (namesDeclaration(written, child->name())) {
                std::string text;
                appendNodeText(child, text);
                return text;
            }
        }
        return {};
    };

    // The base text of each template: its body and the facts of the non-template declarations its
    // names reach; the templates among the reached names are the edges the digests follow.
    std::vector<std::string> bases(nodes.size());
    std::vector<std::set<std::size_t>> edges(nodes.size());
    std::vector<std::set<std::string>> reachedLines(nodes.size());
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        const TemplateNode &one = nodes[index];
        std::set<std::string> lines;
        const auto addDeclarationFacts = [&](const TopLevelDeclaration &declaration) {
            for (const std::string &name : declaration.names) {
                if (declaration.graph != nullptr && !declaration.isVar &&
                    declaration.graph->funcType() != nullptr) {
                    // A non-generic function reaches by its interface, never by its body: the
                    // declared signature and the resources the body settled to are the type's, and
                    // the captures are named in capture order.
                    std::vector<std::string> captures;
                    for (const std::string_view capture : declaration.graph->captureNames()) {
                        captures.emplace_back(capture);
                    }
                    std::sort(captures.begin(), captures.end());
                    std::string line = "function " + moduleKey + "::" + name +
                                       " sig=" + declaration.graph->funcType()->toString() +
                                       " captures=";
                    for (std::size_t c = 0; c < captures.size(); ++c) {
                        if (c > 0) {
                            line += ",";
                        }
                        line += captures[c];
                    }
                    lines.insert(std::move(line));
                } else {
                    // A top-level value reaches by its declaration: its name, its type and its
                    // value are one fact.
                    std::string text;
                    appendNodeText(declaration.gct, text);
                    lines.insert("value " + moduleKey + "::" + name + " " + text);
                }
            }
        };
        for (const auto &held : unit.declarations) {
            const TopLevelDeclaration *declaration = held.get();
            if (declaration == nullptr || declaration->names.empty()) {
                continue;
            }
            bool named = false;
            for (const std::string &declared : declaration->names) {
                for (const std::string &written : one.names) {
                    if (namesDeclaration(written, declared)) {
                        named = true;
                        break;
                    }
                }
                if (named) {
                    break;
                }
            }
            if (named) {
                addDeclarationFacts(*declaration);
            }
        }
        // A type the body names or whose text its type nodes carry.
        for (const std::string &declared : typeDeclarationNames) {
            bool named = false;
            for (const std::string &written : one.names) {
                if (namesDeclaration(written, declared)) {
                    named = true;
                    break;
                }
            }
            if (!named) {
                for (const std::string &text : one.types) {
                    if (text.find(declared) != std::string::npos) {
                        named = true;
                        break;
                    }
                }
            }
            if (named) {
                lines.insert(
                    "type " + moduleKey + "::" + declared + " " + typeDeclarationText(declared));
            }
        }
        // A template the body names: an edge to its digest; the line is filled after the groups.
        for (std::size_t other = 0; other < nodes.size(); ++other) {
            if (other == index) {
                // A template that names itself reaches itself: its own group is its digest.
                bool selfNamed = false;
                for (const std::string &written : one.names) {
                    if (namesDeclaration(written, nodes[other].tmpl->name) ||
                        namesDeclaration(written, nodes[other].tmpl->qualifiedName)) {
                        selfNamed = true;
                        break;
                    }
                }
                if (selfNamed) {
                    edges[index].insert(other);
                }
                continue;
            }
            for (const std::string &written : one.names) {
                if (namesDeclaration(written, nodes[other].tmpl->name) ||
                    namesDeclaration(written, nodes[other].tmpl->qualifiedName)) {
                    edges[index].insert(other);
                    break;
                }
            }
        }
        std::string base = "template " + moduleKey + "::" + one.tmpl->qualifiedName + " body\n";
        base += one.body;
        base += "reached\n";
        for (const std::string &line : lines) {
            base += line;
            base += "\n";
        }
        bases[index]        = std::move(base);
        reachedLines[index] = std::move(lines);
    }

    // The digests: templates that reach each other are one group (a strongly connected component
    // of the reached-template graph) and share one digest; a group's digest folds in the digests
    // of the groups it reaches. Tarjan's algorithm, then the components in reverse topological
    // order (the order Tarjan finishes them in).
    const std::size_t count = nodes.size();
    std::vector<int> order(count, -1);
    std::vector<int> low(count, 0);
    std::vector<bool> onStack(count, false);
    std::vector<std::size_t> stack;
    std::vector<std::vector<std::size_t>> groups;
    std::vector<std::size_t> groupOf(count, 0);
    int next                                 = 0;
    std::function<void(std::size_t)> connect = [&](std::size_t at) {
        order[at] = low[at] = next++;
        stack.push_back(at);
        onStack[at] = true;
        for (const std::size_t to : edges[at]) {
            if (order[to] < 0) {
                connect(to);
                low[at] = std::min(low[at], low[to]);
            } else if (onStack[to]) {
                low[at] = std::min(low[at], order[to]);
            }
        }
        if (low[at] == order[at]) {
            std::vector<std::size_t> group;
            while (true) {
                const std::size_t member = stack.back();
                stack.pop_back();
                onStack[member] = false;
                groupOf[member] = groups.size();
                group.push_back(member);
                if (member == at) {
                    break;
                }
            }
            groups.push_back(std::move(group));
        }
    };
    for (std::size_t at = 0; at < count; ++at) {
        if (order[at] < 0) {
            connect(at);
        }
    }
    std::vector<std::string> groupDigest(groups.size());
    for (std::size_t group = 0; group < groups.size(); ++group) {
        std::vector<std::string> members;
        for (const std::size_t member : groups[group]) {
            members.push_back(bases[member]);
        }
        std::sort(members.begin(), members.end());
        std::string text;
        for (const std::string &member : members) {
            text += std::to_string(member.size());
            text += ':';
            text += member;
            text += ';';
        }
        // The groups this one reaches, each already digested (Tarjan finishes a group after every
        // group it reaches).
        std::set<std::pair<std::string, std::string>> outward;
        for (const std::size_t member : groups[group]) {
            for (const std::size_t to : edges[member]) {
                if (groupOf[to] != group) {
                    outward.insert({nodes[to].tmpl->qualifiedName, groupDigest[groupOf[to]]});
                }
            }
        }
        text += "outward\n";
        for (const auto &[name, digest] : outward) {
            text += name;
            text += '=';
            text += digest;
            text += '\n';
        }
        groupDigest[group] = "sha256:" + camel::utils::sha256Hex(text);
    }

    // What each exported template's entry carries: the digest of its group, and the reached facts,
    // with a template it reaches named by the digest that template's group has.
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        const TemplateNode &one = nodes[index];
        if (exported.find(one.tmpl->func) == exported.end()) {
            continue;
        }
        UnitInterfaceTemplate entry;
        entry.module    = moduleKey;
        entry.name      = one.tmpl->qualifiedName;
        entry.overload  = one.tmpl->overload;
        entry.signature = one.tmpl->funcType != nullptr ? one.tmpl->funcType->toString() : "";
        entry.digest    = groupDigest[groupOf[index]];
        for (const std::string &line : reachedLines[index]) {
            entry.reached.push_back(line);
        }
        for (const std::size_t to : edges[index]) {
            if (to == index) {
                continue;
            }
            entry.reached.push_back(
                "template " + moduleKey + "::" + nodes[to].tmpl->qualifiedName + "#" +
                nodes[to].tmpl->overload + " digest=" + groupDigest[groupOf[to]]);
        }
        out.push_back(std::move(entry));
    }
    std::sort(
        out.begin(),
        out.end(),
        [](const UnitInterfaceTemplate &a, const UnitInterfaceTemplate &b) {
            if (a.name != b.name) {
                return a.name < b.name;
            }
            if (a.overload != b.overload) {
                return a.overload < b.overload;
            }
            return a.signature < b.signature;
        });
    return out;
}

} // namespace camel::compile::gir
