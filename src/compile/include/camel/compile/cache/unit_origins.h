// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The source origins of a cached unit's graphs, outside the graph blocks.
 *
 * A graph block is origin-free (the graph format's own business); a body's origin table
 * (`unit_body.h`) carries the origins a graph's nodes, regions and graph entity were made from.
 * This file is the bridge between that table and a `SourceContext`: gathering and encoding the
 * origins of graphs that are being written, resolving the R1 file identities to the source files
 * of the target process, and making the origin records again with the reader's own ids.
 */

#pragma once

#include "camel/compile/cache/unit_body.h"
#include "camel/core/source/ids.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace camel::source {
class SourceContext;
}

namespace camel::runtime {
class GCGraph;
}

namespace camel::compile::cache {

/// One source file the body's origins name, resolved in the reading process. `identity` is the
/// R1 module identity the body stores; `path` is the path the reading process gives that module
/// and `content` is the text the origin's byte offsets are relative to.
struct UnitBodyOriginSource {
    std::string identity;
    std::string path;
    std::string content;
};

/// Resolves one R1 identity of a body's origin table to the reading process's source file and
/// its text. False with `detail` when this process does not know the identity.
using UnitBodyOriginLookup = std::function<bool(
    std::string_view identity, std::string &path, std::string &content, std::string &detail)>;

/// Names the R1 identity of a source file the writer is about to store. False with `detail` when
/// the file belongs to no module of this program.
using UnitBodyOriginIdentityForPath =
    std::function<bool(std::string_view path, std::string &identity, std::string &detail)>;

/// Fills `body.origins` and the graphs' node, region and graph origin indices from `graphs`.
///
/// `graphs` must hold every graph of the body in the body's unit-local order: the declared graphs
/// (segment 0), the instance graphs (segment 1), and then the nested graphs in pre-order -- the
/// same order `body.graphs` walks when it lists each graph's `nested` list. The block bytes are
/// not read. Every origin reachable from a node, a region or a graph entity through `parent` and
/// `inputs` is stored once in dependency order. A node, region or graph origin that this source
/// context does not hold, or whose file has no R1 identity, is refused with `detail`; the caller
/// then leaves the unit uncached rather than writing a body that would misplace it. The body's
/// existing origin data is replaced.
bool attachUnitBodyOrigins(
    UnitBody &body, std::span<const camel::runtime::GCGraph *const> graphs,
    const camel::source::SourceContext &source,
    const UnitBodyOriginIdentityForPath &identityForPath, std::string &detail);

/// Resolves every file identity a body's origin table names, once each, in first-seen order.
bool resolveUnitBodyOriginSources(
    const UnitBody &body, const UnitBodyOriginLookup &lookup,
    std::vector<UnitBodyOriginSource> &sources, std::string &detail);

/// Checks the origin table's spans against the resolved source files before a hit is accepted.
/// The identity lookup and the origin-table shape are checked elsewhere; this asks that every
/// non-empty span lies inside its file and every span-less record has no offsets.
bool preflightUnitBodyOrigins(
    const UnitBody &body, std::span<const UnitBodyOriginSource> sources, std::string &detail);

/// Registers the body's origins in `source`, in order, and returns their new ids: `ids[0]` is no
/// origin and `ids[i]` is the id of body origin `i`. Parent and input references are remapped to
/// the new ids. `sources` is the result of `resolveUnitBodyOriginSources` for the same body.
bool materializeUnitBodyOrigins(
    const UnitBody &body, std::span<const UnitBodyOriginSource> sources,
    camel::source::SourceContext &source, std::vector<camel::source::origin_id_t> &ids,
    std::string &detail);

} // namespace camel::compile::cache