// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The stable description of a type: bytes that name a type by its content, not by the TypeId this
 * process gave it. A graph block and a unit body carry these bytes and map every type they name to
 * an index of the body's own type table; a reader interns the entries again and rewrites the
 * indices to the TypeIds of its own table.
 *
 * A description states everything a type's identity is. The parts a type is made of are written
 * in the same grammar, so a reader constructs the type through the same constructors its process
 * uses and gets the type its own type table already holds. A type the grammar cannot state is a
 * gap: encoding refuses with the type and the reason, the unit is not cached, and a reader never
 * meets bytes it can only guess at.
 */

#pragma once

#include "camel/core/resource_semantics.h"
#include "camel/core/type/base.h"
#include "camel/core/type/intern.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace camel::core::type {

class OtherType;
class Type;
class TypeTable;

/// What a reader needs to resolve a named type (a struct or enum declaration, its module and its
/// type arguments). A declaration is process-local; the description names it by its module's
/// identity (`Context::moduleIdentity`, the producer `typeIdentityText` names a declaration's
/// module by) and its qualified name, and the reader answers the instance the same declaration
/// gives in its own program. Two units of one program may share a module name; their module
/// identities differ, so the description still names one unit. No resolver, or a declaration the
/// program does not have, is a refusal, not a new type.
struct StableTypeContext {
    /// `isEnum` tells the two declarations apart. `moduleIdentity` is the identity
    /// (`moduleIdentityText`), never the module's name. `args` are already interned types of the
    /// reader's type table. Return nullptr and set `detail` when the declaration or its arguments
    /// cannot be resolved.
    std::function<Type *(
        bool isEnum, std::string_view moduleIdentity, std::string_view name,
        std::span<Type *const> args, std::string &detail)>
        named;
};

/// How a module type (an `OtherType` whose identity only its own class knows) describes itself.
/// A module that owns such a type registers one pair per type name; a type with no pair is a gap.
/// `encode` appends the payload after the type name, using `encodeStableType` for any type it
/// names; `decode` reads the whole payload, leaves `in` empty, and returns the interned type.
/// The pair is the registration: without both a writer and a reader the type has no description
/// the table can write and none it can read back, so a registration names both and neither may be
/// empty.
struct StableOtherTypeHooks {
    using Encode =
        std::function<bool(const OtherType &, std::string &payload, std::string &detail)>;
    using Decode = std::function<Type *(
        std::string_view &in, const StableTypeContext *context, std::string &detail)>;

    /// The writer and the reader of one description: both are asked for together.
    StableOtherTypeHooks(Encode encode, Decode decode);

    Encode encode;
    Decode decode;
};

/// Registers the pair under the type name `OtherType::typeName()` answers. Called by the module
/// that owns the type when the type is first made; a later registration with the same name
/// replaces the earlier pair.
void registerStableOtherType(std::string_view typeName, StableOtherTypeHooks hooks);

/// These two bytes are the one resource-signature grammar: the unit cache's record uses them and
/// a function or stream type in a stable description carries them.
bool encodeStableResources(
    const sem::ResourceSignature &resources, std::string &bytes, std::string &detail);
bool decodeStableResources(
    std::string_view bytes, sem::ResourceSignature &resources, std::string &detail);

/// The description of one type, appended to `out`.
bool encodeStableType(const Type *type, std::string &out, std::string &detail);

/// Reads one description from the front of `bytes` (which must hold exactly one after a
/// successful read). The type it names is interned in this process's type table.
bool decodeStableType(
    std::string_view bytes, Type *&type, std::string &detail,
    const StableTypeContext *context = nullptr);

/// The same, for one entry of a unit body's type table: the TypeId the entry names now.
bool internStableType(
    std::string_view bytes, TypeId &id, std::string &detail,
    const StableTypeContext *context = nullptr);

/// The writer of one unit body's type table. Index 0 is "no type"; every other index is an entry
/// of the body, in the order the writer first saw the type. The writer answers the local index of
/// any TypeId a graph block names, and refuses an id its table does not hold or a type the
/// grammar cannot describe.
class StableTypeTableWriter {
  public:
    StableTypeTableWriter()                                         = default;
    StableTypeTableWriter(const StableTypeTableWriter &)            = delete;
    StableTypeTableWriter &operator=(const StableTypeTableWriter &) = delete;

    bool indexOf(TypeId id, std::uint32_t &index, std::string &detail);
    const std::vector<std::string> &entries() const { return entries_; }
    /// Takes a table another writer wrote as this table's own: a unit whose rows were read against
    /// that table keeps the rows as they were written, so their indices stay what they were. The
    /// writer must be empty; a type a later id names that an adopted entry already describes is
    /// given that entry's index.
    void adopt(std::vector<std::string> entries);
    void clear();

  private:
    std::vector<std::string> entries_;
    std::unordered_map<TypeId, std::uint32_t> byId_;
};

} // namespace camel::core::type