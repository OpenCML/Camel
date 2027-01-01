// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "camel/utils/assert.h"
#include "camel/utils/log.h"

template <typename load_t, typename node_t> // node_t is a derived class of AbstractTreeNode (CRTP)
class AbstractTreeNode : public std::enable_shared_from_this<AbstractTreeNode<load_t, node_t>> {
  protected:
    using node_ptr_t           = std::shared_ptr<node_t>;
    using children_container_t = std::vector<node_ptr_t>;

    node_t *parent_;
    load_t load_;
    children_container_t children_;

  public:
    using iterator       = typename children_container_t::iterator;
    using const_iterator = typename children_container_t::const_iterator;

    AbstractTreeNode(load_t load) : parent_(nullptr), load_(std::move(load)) {}
    virtual ~AbstractTreeNode() = default;

    // ------------------ Iterator Support ------------------
    iterator begin() { return children_.begin(); }
    iterator end() { return children_.end(); }
    const_iterator begin() const { return children_.begin(); }
    const_iterator end() const { return children_.end(); }
    const_iterator cbegin() const { return children_.cbegin(); }
    const_iterator cend() const { return children_.cend(); }

    // ------------------ Accessors ------------------
    node_t *parent() const { return parent_; }

    load_t &load() { return load_; }
    const load_t &load() const { return load_; }

    void setParent(node_t *parent) { parent_ = parent; }

    node_ptr_t clone() { // no parent in the cloned node
        node_ptr_t newNode = std::make_shared<node_t>(load_);
        for (const auto &child : children_) {
            *newNode << child->clone();
        }
        return newNode;
    }

    // ------------------ Add Child ------------------
    /// Room for `count` children, so that adding them does not grow the container step by step.
    void reserveChildren(size_t count) { children_.reserve(count); }

    node_t &operator<<(const node_ptr_t &node) {
        if (node != nullptr) {
            // A node belongs to one parent. Refusing the second attach has to outlive `NDEBUG`:
            // in a release build an `ASSERT` is `((void)0)` and this line would give the node the
            // new parent while the old one still lists it, leaving the two containers disagreeing
            // about who owns it. The report names the node and the parent it already has, so the
            // caller that attached it twice can be found.
            GUARD(
                node->parent_ == nullptr,
                std::format(
                    "node \"{}\" already belongs to parent \"{}\"; attaching it to \"{}\" would "
                    "give it two parents",
                    node->toString(),
                    node->parent_->toString(),
                    static_cast<node_t *>(this)->toString()));
            node->parent_ = static_cast<node_t *>(this);
            children_.push_back(node);
        }
        return *static_cast<node_t *>(this);
    }

    // ------------------ Give a Child Up ------------------
    /// Hands the child at `index` to the caller: it leaves this container and keeps no parent, so
    /// the caller may attach it to another one. The other half of `operator<<`, which takes a node
    /// only while it belongs to no container, and what a builder uses to move a subtree.
    node_ptr_t takeAt(size_t index) {
        const node_ptr_t node = children_.at(index);
        children_.erase(children_.begin() + static_cast<std::ptrdiff_t>(index));
        node->parent_ = nullptr;
        return node;
    }

    // ------------------ Index & Size ------------------
    node_ptr_t at(size_t index) const { return children_.at(index); }
    node_ptr_t operator[](size_t index) const { return children_.at(index); }

    node_ptr_t front() const {
        if (children_.empty())
            throw std::out_of_range("No children in the node");
        return children_.front();
    }
    node_ptr_t back() const {
        if (children_.empty())
            throw std::out_of_range("No children in the node");
        return children_.back();
    }

    size_t size() const { return children_.size(); }
    bool empty() const { return children_.empty(); }

    // ------------------ Search ------------------
    std::optional<size_t> find(const load_t &load) const {
        auto it = std::find_if(children_.begin(), children_.end(), [&](const node_ptr_t &node) {
            return node->load_ == load;
        });
        if (it == children_.end())
            return std::nullopt;
        return std::distance(children_.begin(), it);
    }

    template <typename func_t> std::optional<size_t> find(func_t cmp) const {
        auto it = std::find_if(children_.begin(), children_.end(), cmp);
        if (it == children_.end())
            return std::nullopt;
        return std::distance(children_.begin(), it);
    }

    void reverseChildren() { std::reverse(children_.begin(), children_.end()); }

    // ------------------ Tree Traversal ------------------
    template <typename func_t> void foreach (func_t f) const {
        for (const auto &child : children_) {
            f(*child);
        }
    }

    template <typename func_t> void traverse(func_t f) const {
        f(*static_cast<const node_t *>(this));
        foreach ([&](const node_t &child) { child.traverse(f); })
            ;
    }

    template <typename func_t> void traverse(func_t f, size_t &level, size_t &index) {
        f(*static_cast<node_t *>(this));
        level++;
        size_t tmpIdx     = index;
        size_t childIndex = 0;
        for (auto &child : children_) {
            index = childIndex++;
            child->traverse(f, level, index);
        }
        level--;
        index = tmpIdx;
    }


    // ------------------ Print ------------------
    void dumpTree(std::ostream &os) {
        std::vector<bool> visible;
        size_t depth = 0;
        size_t index = 0;

        traverse(
            [&](node_t &node) {
                try {
                    bool isLast = false;
                    if (visible.size() <= depth)
                        visible.push_back(true);
                    if (depth > 0) {
                        if (node.parent_ == nullptr) {
                            camel::log::warn_lazy("Tree.dumpTree", [&] {
                                return std::format("Node <{}> has no parent!", node.toString());
                            });
                        } else if (index == node.parent_->size() - 1) {
                            isLast                = true;
                            visible.at(depth - 1) = false;
                        }
                    }
                    auto getHead = [&]() -> std::string {
                        size_t i = 0;
                        std::string ret;
                        while (depth > 0 && i < depth - 1) {
                            ret += visible[i] ? "|  " : "   ";
                            ++i;
                        }
                        if (depth > 0)
                            ret += isLast ? "\\-" : "|-";
                        return ret;
                    };
                    os << getHead() << node.toString() << std::endl;

                    // Reset visibility
                    if (depth > 0)
                        for (size_t i = depth; i < visible.size(); ++i)
                            visible[i] = true;

                } catch (const std::exception &e) {
                    os << "ERROR: " << e.what() << std::endl;
                }
            },
            depth,
            index);
    }

    void print(std::ostream &os = std::cout) { dumpTree(os); }

    // ------------------ Virtual ------------------
    virtual std::string toString() const = 0;
};
