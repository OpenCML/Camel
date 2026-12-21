// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The resources a function touches, as one representation (docs/design/release/principles.cn.md
 * 3.3, 5.2). This header is the target shape described in the rebuild spec, section 2.1: an access
 * is a key, a direction and, for a write, its own decorum; a key is one of exactly three things;
 * a set of accesses carries one extra flag ("global", for a host value whose resources nothing
 * declares); and a clause on a function type is one of four forms.
 *
 * Three kinds of key, and no fourth:
 *
 *   external   a resource a declaration names: the console, the file system, a module's device
 *   handle     a value of a `Ref` or named reference type, told apart by the origin it was made by
 *   parameter  the resources carried by parameter i of a function (this is the resource variable)
 *
 * There is no class for `var` cells and none for objects: a `var` parameter hands one more value
 * out rather than naming a resource, and an object changed in place is reached through a handle.
 *
 * A set's "global" flag is not a fourth key. It says the set is unknown rather than empty, and it
 * is used for exactly two things: a function value the host passes in and no declaration covers,
 * and a native operator with no record.
 *
 * A clause is open (nothing written), at least S, or only a list of selectors, with `pure` being
 * the shorthand for "only `*`" and therefore an "only" here rather than a form of its own. A
 * selector matches by "at least": what it leaves unset is a wildcard. A resource's declaration
 * carries its direction, the default decorum of a write to it, and its tags (ResourceFacts), and a
 * selector's properties are read against those.
 *
 * The types live in camel::core::sem::resource because camel::core::sem already names the index
 * access of an operand (`Access`, `AccessKind` in index_semantics.h): two concepts, two
 * sub-namespaces.
 *
 * Nothing in this header reads the graph or the tables: it is the shape, and the analysis, the
 * records and the sort order that use it come in the steps after this one. Equalities and printing
 * are here so that those steps have one spelling of a set to compare and to print.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::core::sem {
namespace resource {

/// The direction a resource's declaration gives it (spec 2.1, "方向与规律分开").
enum class Direction : uint8_t {
    /// Readable and writable.
    ReadWrite,
    /// Writable nowhere: a write to it is a contradiction, reported where it is declared.
    ReadOnly,
    /// Written by the host as well; a write to it satisfies every decorum.
    Observed,
};

/// The decorum of one write (spec 2.1): what a later write to the same resource may do with it.
/// `overwriting` implies `idempotent`; `observed` resources imply nothing and satisfy everything.
enum class Decorum : uint8_t {
    /// Two writes may be exchanged: neither is required to be seen by the other.
    Unordered,
    /// Writing the same value again changes nothing, so two such writes may be merged.
    Idempotent,
    /// A later write replaces the value; between two of them, no read is needed.
    Overwriting,
};

/// Whether an access reads a resource or writes it.
enum class AccessKind : uint8_t { Read, Write };

/// Whether `actual` may stand where `required` is asked for. The implicatures of spec 2.1 are
/// here and nowhere else: `overwriting` is an `idempotent` write, and a write to an `observed`
/// resource satisfies every decorum.
bool decorumSatisfies(Decorum required, Decorum actual, Direction resource);

/// The three kinds of key a resource can have (spec 2.1). There is no "any of the others".
enum class ResourceKeyKind : uint8_t { External, Handle, Parameter };

/// One thing an access touches.
class ResourceKey {
  public:
    /// A resource a declaration names, by the qualified name it is declared under.
    static ResourceKey external(std::string qualifiedName);
    /// A value of a `Ref` or named reference type, told apart by the origin it was made by.
    static ResourceKey handle(size_t origin);
    /// The resources carried by parameter `index` of a function: the resource variable.
    static ResourceKey parameter(size_t index);

    ResourceKeyKind kind() const noexcept { return kind_; }
    /// The declared name of an `external` key; empty for the other two kinds.
    std::string_view qualifiedName() const noexcept { return name_; }
    /// The origin of a `handle` key; zero for the other two kinds.
    size_t origin() const noexcept { return index_; }
    /// The parameter position of a `parameter` key; zero for the other two kinds.
    size_t parameterIndex() const noexcept { return index_; }

    bool operator==(const ResourceKey &other) const noexcept;
    bool operator!=(const ResourceKey &other) const noexcept { return !(*this == other); }

    std::string toString() const;

  private:
    ResourceKey(ResourceKeyKind kind, std::string name, size_t index);

    ResourceKeyKind kind_;
    std::string name_;
    size_t index_ = 0;
};

/// What a resource's declaration says about it (spec 2.1, "资源声明带方向与写操作的默认规律"
/// and "资源声明可带库定义的标签"). A selector's properties are read against this.
struct ResourceFacts {
    Direction direction = Direction::ReadWrite;
    /// The decorum a write gets when the write records none of its own.
    Decorum writeDecorum = Decorum::Unordered;
    std::vector<std::string> tags;

    bool hasTag(std::string_view tag) const;
};

/// An access: a key, whether it reads or writes, and, for a write, the decorum that write records.
struct Access {
    ResourceKey key;
    AccessKind kind = AccessKind::Read;
    /// The write's own decorum; unset means the resource's default (ResourceFacts::writeDecorum).
    std::optional<Decorum> decorum;

    /// The decorum this access writes under, given the resource's facts: a read carries none, and a
    /// write without its own takes the resource's default.
    std::optional<Decorum> effectiveDecorum(const ResourceFacts &facts) const;

    bool operator==(const Access &other) const noexcept;
    bool operator!=(const Access &other) const noexcept { return !(*this == other); }

    std::string toString() const;
};

/// A set of accesses, plus the one flag that says "unknown" rather than "empty" (spec 2.1).
class ResourceSet {
  public:
    /// The flag that says this set is unknown rather than empty: a function value the host passed
    /// in with no declaration behind it, or a native operator with no record.
    bool isGlobal() const noexcept { return global_; }

    /// Adds one access. Adding the same access twice leaves the set a set; adding a write to a key
    /// that a read already names keeps both, because a read and a write are two accesses.
    void add(Access access);
    /// Merges another set into this one. A global set absorbs the other: an unknown set united
    /// with anything is still unknown.
    void unite(const ResourceSet &other);

    bool contains(const Access &access) const noexcept;
    bool empty() const noexcept { return accesses_.empty() && !global_; }
    std::span<const Access> accesses() const noexcept { return accesses_; }

    bool operator==(const ResourceSet &other) const noexcept;
    bool operator!=(const ResourceSet &other) const noexcept { return !(*this == other); }

    std::string toString() const;

  private:
    std::vector<Access> accesses_;
    bool global_ = false;
};

/// One entry of an "only" list (spec 2.1). What it leaves unset is a wildcard: matching is "at
/// least", never "exactly".
enum class SelectorKind : uint8_t { Star, Handle, Name, Properties };

class Selector {
  public:
    /// `*`: every resource, which is what makes `pure` the shorthand for "only `*`".
    static Selector any(bool writable = false);
    /// `handle`: every handle, whatever origin made it.
    static Selector handles(bool writable = false);
    /// A resource by the qualified name it is declared under.
    static Selector named(std::string qualifiedName, bool writable = false);
    /// A group of properties: direction, decorum (by implication) and tag; unset ones are
    /// wildcards.
    static Selector properties(
        std::optional<Direction> direction, std::optional<Decorum> decorum,
        std::optional<std::string> tag, bool writable = false);

    SelectorKind kind() const noexcept { return kind_; }
    std::string_view name() const noexcept { return name_; }
    /// Whether this entry was written with `var`: with it a write is allowed, without it the
    /// selector allows reads only.
    bool writable() const noexcept { return writable_; }

    /// Whether this entry accepts the access, read against the resource's declaration: a write is
    /// accepted only when the selector was written `var`; the direction must be the one asked for
    /// (an `observed` resource also satisfies `ReadWrite`), the decorum must be implied by the
    /// write's own (DecorumSatisfies), and the tag must be present.
    bool matches(const Access &access, const ResourceFacts &facts) const;

    bool operator==(const Selector &other) const noexcept;
    bool operator!=(const Selector &other) const noexcept { return !(*this == other); }

    std::string toString() const;

  private:
    SelectorKind kind_ = SelectorKind::Star;
    bool writable_     = false;
    std::string name_;
    std::optional<Direction> direction_;
    std::optional<Decorum> decorum_;
    std::optional<std::string> tag_;
};

/// A resource clause on a function type (spec 2.1): open, at least S, or only a selector list.
/// `pure` is `only` with the single selector `*`; the form is therefore not a fourth value here.
enum class ClauseForm : uint8_t { Open, AtLeast, Only };

class ResourceClause {
  public:
    /// Nothing written: a resource variable, filled from an argument's static type at the call.
    static ResourceClause open();
    /// At least S: the body may touch these and nothing else directly.
    static ResourceClause atLeast(ResourceSet required);
    /// Only the listed selectors: an instantiation's filled set must fall inside them.
    static ResourceClause only(std::vector<Selector> selectors);
    /// `pure`: the shorthand for "only `*`".
    static ResourceClause pure();

    ClauseForm form() const noexcept { return form_; }
    /// Whether this clause is the `pure` shorthand, so that a printer can spell it that way.
    bool isPure() const;

    /// Whether a set of accesses falls under this clause. `facts` holds one entry per access of
    /// `given`, in the same order, saying what that resource's declaration says about it.
    /// `atLeast` accepts a set that contains every required access; `only` accepts a set whose
    /// every access one of the selectors matches; `open` accepts anything.
    bool accepts(const ResourceSet &given, std::span<const ResourceFacts> facts) const;

    /// The required set of an `atLeast` clause; empty for the other forms.
    const ResourceSet &required() const noexcept { return required_; }
    /// The selectors of an `only` clause; empty for the other forms.
    std::span<const Selector> selectors() const noexcept { return selectors_; }

    bool operator==(const ResourceClause &other) const noexcept;
    bool operator!=(const ResourceClause &other) const noexcept { return !(*this == other); }

    std::string toString() const;

  private:
    ClauseForm form_ = ClauseForm::Open;
    ResourceSet required_;
    std::vector<Selector> selectors_;
};

} // namespace resource
} // namespace camel::core::sem