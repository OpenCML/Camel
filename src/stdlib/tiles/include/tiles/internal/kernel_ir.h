// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Structured physical kernel bodies. No raw-source statement escape hatch.

#pragma once
#include "tiles/internal/access.h"
#include "tiles/internal/scalar_expr.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace camel::tiles {
struct Program;
struct Launch;
struct Node;
} // namespace camel::tiles
namespace camel::tiles::kernel {
enum class MemorySpace { Global, Shared, Constant };
struct Buffer {
    MemorySpace space;
    ScalarType type;
    size_t slot; // Global: the Program node; shared: local identity.
    size_t extent;
    bool writable;
    std::vector<ScalarValue> constants; // Typed immutable static table, no float staging.
};
struct IndexBinding {
    std::string name;
    IndexExpr value;
};
struct ScalarBinding {
    std::string name;
    ScalarExpr value;
};
struct Assignment {
    std::string name;
    ScalarExpr value;
};
struct Load {
    std::string name;
    Access source;
    ScalarValue fallback;
};
struct Store {
    Access target;
    ScalarExpr value;
};
struct Statement;
using Block = std::vector<Statement>;
struct Loop {
    std::string index;
    IndexExpr begin, end;
    uint64_t step;
    Block body;
    bool unroll = false;
};
struct While {
    ScalarPredicate condition;
    Block body;
};
struct Conditional {
    std::variant<Predicate, ScalarPredicate> condition;
    Block body;
    // Both arms have independent lexical scopes and share the incoming bindings.
    Block otherwise;
};
// Keep the check in the address conversion: only the success block can use the unsigned index.
struct CheckedIndex {
    std::string name;
    ScalarExpr value;
    int64_t extent;
    Block inBounds, otherwise;
};
struct Barrier {};
// A fault ordinal competes for the status record. Only the winning lane runs onWin.
struct ReportFault {
    uint32_t source;
    Block onWin;
};
struct StoreFaultIndex {
    ScalarExpr value;
};
struct Return {};
struct Statement : std::variant<
                       IndexBinding, ScalarBinding, Assignment, Load, Store, Loop, While,
                       Conditional, CheckedIndex, Barrier, ReportFault, StoreFaultIndex, Return> {
    using variant::variant;
};
struct KernelBody {
    std::vector<Buffer> buffers;
    Block statements;
    std::optional<size_t> faultSlot;
    // Whether emitting this body writes the fault record at `faultSlot`: a `ReportFault` or the
    // winning lane's `StoreFaultIndex`. A body may reserve a fault slot without writing it, so the
    // slot's presence alone is not the answer the runtime needs.
    bool writesFault() const;
};
// Checks lexical bindings, types, memory permissions and block-uniform barriers.
// Memory bounds and producer/consumer races remain the physical planner's proof obligation.
void validateBody(const KernelBody &body);
std::string emitBody(const KernelBody &body);
IndexExpr
pointwiseAddress(const Program &program, const Node &node, size_t operand, const IndexExpr &linear);
struct ReductionAccess {
    size_t count = 0;
    IndexExpr address;
};
inline bool orderedReduction(std::string_view op) {
    return op == "sum_axis" || op == "mean_axis" || op == "mean_all";
}
ReductionAccess reductionAccess(
    const Program &program, const Node &node, const IndexExpr &row, const IndexExpr &reduction);
bool emptyAxisMean(const Program &program, const Node &node);
bool canonicalAxisReduction(const Program &program, const Node &node);
bool canonicalPointwise(const Program &program, const Node &node);
void validateMatmulContract(const Program &program, const Node &node);
bool canonicalLibraryMatmul(const Program &program, const Node &node);
void configureMatmulLaunch(const Program &program, Launch &launch);
KernelBody scalarBody(const Program &program, Launch &launch);
KernelBody loopBody(const Program &program, Launch &launch);
void validateLoopRegion(const Program &program, const Node &node);
KernelBody parallelMaxBody(const Program &program, Launch &launch);
KernelBody serialBody(const Program &program, Launch &launch);
size_t launchWorkItems(const Program &program, const Launch &launch);
KernelBody takeBody(const Program &program, Launch &launch);
KernelBody crossEntropyLabelsBody(const Program &program, Launch &launch);
KernelBody softmaxGradientBody(const Program &program, const Launch &launch);
KernelBody layerNormBody(const Program &program, const Launch &launch);
KernelBody adamLeafBody(const Program &program, const Launch &launch);
KernelBody adamRatesBody(const Program &program, const Launch &launch, bool certified);
KernelBody matmulBody(const Program &program, Launch &launch);
} // namespace camel::tiles::kernel
