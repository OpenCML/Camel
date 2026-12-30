// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness that one function-value call site does not keep an entry pc after the version entry
 * it came from has been retired and the bytecode range has been given back.
 *
 * The case has an entry graph calling `main` through a function value, and a `filler` function
 * that nothing calls. The pass invokes the entry graph through the fast VM, so the call site
 * records the entry pc of `main`'s closure program. It then retires every entry of `main` except
 * the one this run's program holds, which retires the closure program's entry and gives its
 * bytecode range back. Invoking `filler` compiles it into the first free range, which is the range
 * `main`'s entry just gave back, so the old pc now holds `filler`'s code. The case keeps `main`'s
 * bytecode longer than `filler`'s so the freed range fits it. Invoking the entry graph again must
 * run `main` from its new entry, not jump to the old pc. The reading is whether the range was
 * reused for the call site's old pc (`filler_reused_old_pc`) and whether the second call compiled
 * `main` again (`rebuilt`); the case's own output shows the second call ran `main`.
 */

#include "camel/passes/test/indirect_entry.h"

#include "camel/core/context/context.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program.h"
#include "fvm/fastvm.h"
#include "fvm/version_state.h"

#include <cstddef>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>

namespace {

constexpr const char *kTag = "[INDIRECT] ";

camel::runtime::GCGraph *
graphNamed(camel::runtime::Program const &program, std::string_view name) {
    for (camel::runtime::GCGraph *graph : program.graphs()) {
        if (graph != nullptr && graph->name() == name) {
            return graph;
        }
    }
    return nullptr;
}

std::size_t entryCount(const camel::runtime::FastVmVersionState &state) {
    std::size_t count = 0;
    state.forEachEntry([&](const camel::runtime::FastVmCodeEntry &) { ++count; });
    return count;
}

// What a graph's state says after its compile: the entry matched by program/table, and the pc of any
// current entry, preferring that one. A state may have an entry under another table, and an entry
// created for a compile but not published still has pc 0, so the fallback scans the current entries.
struct CompiledPc {
    camel::runtime::FastVmVersionState *state    = nullptr;
    const camel::runtime::FastVmCodeEntry *entry = nullptr;
    std::size_t pc                                  = 0;
    std::size_t entries                             = 0;
    bool hasPc                                      = false;
};

CompiledPc
compiledPcOf(camel::runtime::GCGraph *graph, const camel::runtime::Program *program) {
    CompiledPc out;
    out.state = &camel::runtime::fastVmStateOf(*graph);
    out.entry = out.state->findEntry(program, program->envTables());
    out.state->forEachEntry([&](const camel::runtime::FastVmCodeEntry &entry) {
        ++out.entries;
        if (entry.entryPc == 0) {
            return;
        }
        const std::size_t pc = static_cast<std::size_t>(entry.entryPc - 1);
        if (!out.hasPc || (&entry == out.entry)) {
            out.pc    = pc;
            out.hasPc = true;
        }
    });
    return out;
}

// A failure line's view of a state's current entries: pc (or ~0 for an empty entry) and whether the
// entry names this program, this table, and is ready.
std::string entriesOf(
    const camel::runtime::FastVmVersionState &state, const camel::runtime::Program *program) {
    std::string out;
    state.forEachEntry([&](const camel::runtime::FastVmCodeEntry &entry) {
        if (!out.empty()) {
            out += " ";
        }
        out += std::to_string(entry.entryPc != 0 ? entry.entryPc - 1 : ~std::size_t{0});
        out += entry.program == program ? "P" : "C";
        out += entry.tables == program->envTables() ? "T" : "O";
        out += entry.ready.load() ? "R" : "N";
    });
    return out;
}

} // namespace

const Function *IndirectEntryTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (reported_) {
        return passResultFunction(program);
    }
    reported_ = true;
    auto *root   = program != nullptr ? program->root() : nullptr;
    auto *main   = program != nullptr ? graphNamed(*program, "main") : nullptr;
    auto *filler = program != nullptr ? graphNamed(*program, "filler") : nullptr;
    auto *filler2 = program != nullptr ? graphNamed(*program, "filler2") : nullptr;
    if (root == nullptr || main == nullptr || filler == nullptr || filler2 == nullptr) {
        os << kTag << "MISSING graph\n";
        return passResultFunction(program);
    }

    auto vm = std::make_shared<FastVMSchedPass>(context_);
    // A direct `invoke` leaves the filler graphs uncompiled; the pass's `applyFrom` would
    // precompile every graph the root's tables reach, fillers included, before the first call.
    (void)vm->invoke(context_, program, root, {}, {}, {});

    auto &mainState = camel::runtime::fastVmStateOf(*main);
    const std::string mainBefore = entriesOf(mainState, program);
    std::size_t closurePc = 0;
    mainState.forEachEntry([&](const camel::runtime::FastVmCodeEntry &entry) {
        if (entry.entryPc != 0 && entry.program != program) {
            closurePc = static_cast<std::size_t>(entry.entryPc - 1);
        }
    });
    // The entry graph's function value resolves `main` in a closure program, so the call site's
    // entry belongs to that program and not to the run's program. Retiring the others returns the
    // closure program's range while leaving the run's own entry of `main` alone.
    mainState.retireEntriesExcept(
        program,
        program->envTables(),
        [](camel::runtime::FastVmCodeEntry &) {});
    const std::size_t afterRetire = entryCount(mainState);
    const std::string mainAfter  = entriesOf(mainState, program);
    std::size_t programPc        = 0;
    mainState.forEachEntry([&](const camel::runtime::FastVmCodeEntry &entry) {
        if (entry.entryPc != 0 && entry.program == program &&
            entry.tables == program->envTables()) {
            programPc = static_cast<std::size_t>(entry.entryPc - 1);
        }
    });

    // The first call also compiled the fillers under the run's program (the root's tables reach
    // them), so invoking them there would reuse those entries and leave the retired range free. A
    // satellite program over the same tables has no entry for them: compiling a filler there takes
    // the range the retired entry gave back.
    camel::runtime::GCGraph *fillerGraphs[] = {filler, filler2};
    const camel::runtime::Program *fillerProgram =
        camel::runtime::makeProgram(*context_, program, fillerGraphs);
    (void)vm->invoke(context_, fillerProgram, filler, {}, {}, {});
    const CompiledPc first = compiledPcOf(filler, fillerProgram);
    (void)vm->invoke(context_, fillerProgram, filler2, {}, {}, {});
    const CompiledPc second = compiledPcOf(filler2, fillerProgram);
    const bool reused = closurePc != 0 &&
                        ((first.hasPc && first.pc == closurePc) ||
                         (second.hasPc && second.pc == closurePc));

    (void)vm->invoke(context_, program, root, {}, {}, {});
    const std::size_t afterSecond = entryCount(mainState);
    const bool rebuilt            = afterSecond == afterRetire + 1;
    os << kTag << "filler_reused_old_pc=" << (reused ? 1 : 0)
       << " rebuilt=" << (rebuilt ? 1 : 0) << "\n";
    if (!reused || !rebuilt) {
        os << kTag << "MISSING filler_reused_old_pc=" << (reused ? 1 : 0)
           << " rebuilt=" << (rebuilt ? 1 : 0) << " entries=" << afterRetire << "->"
           << afterSecond << " closure_pc=" << closurePc << " program_pc=" << programPc
           << " filler_pc=" << first.pc << " filler2_pc=" << second.pc
           << " filler_entries=" << first.entries << " filler2_entries=" << second.entries
           << " filler_found=" << (first.entry != nullptr)
           << " filler2_found=" << (second.entry != nullptr) << "\n";
        os << kTag << "STATE main_before=[" << mainBefore << "] main_after=[" << mainAfter
           << "] filler=[" << entriesOf(*first.state, fillerProgram) << "] filler2=["
           << entriesOf(*second.state, fillerProgram) << "] root=["
           << entriesOf(camel::runtime::fastVmStateOf(*root), program) << "]\n";
    }
    return passResultFunction(program);
}

// The kernels this file implements, registered by the table the module's load entry walks.
CAMEL_PASS_KERNEL(
    indirectEntryKernel, kIndirectEntryTestPass, camel::execute::makePass<IndirectEntryTestPass>());
