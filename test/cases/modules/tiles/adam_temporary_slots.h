// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT
#pragma once

#include "tiles/program.h"
#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

namespace adam_temporary_test {
using namespace camel::tiles;

// Both iterations run in one submission. Keeping all initial inputs observable
// makes the three dead first-step results the only available same-stage slots.
inline Program program(bool keepOld, bool repeatMoment = false) {
    const Shape shape{4};
    Program p;
    for (const auto &values : {std::vector{1.f, -2.f, 3.f, -4.f},
                                std::vector{.25f, -.5f, .125f, .75f},
                                std::vector{.1f, -.1f, 0.f, .2f},
                                std::vector{.1f, .1f, .25f, .5f}})
        p.nodes.push_back(Node{.op = "input", .shape = shape, .data = values});
    for (double scalar : {.01, .9, .999, 1e-8, .1, .001})
        p.nodes.push_back(Node{.op = "input", .scalarBits = std::bit_cast<uint64_t>(scalar),
                               .dtype = DType::F64});
    std::vector<size_t> inputs{0, 1, 2, 3, 4, 5, 6, 7, 8, 9};
    std::array<size_t, 3> state{};
    for (int step = 0; step < 2; ++step) {
        const auto id = p.nodes.size();
        p.nodes.push_back(Node{.op = "adam_leaf", .shape = shape, .inputs = inputs,
                               .results = {{shape}, {shape}, {shape}}});
        for (int64_t i = 0; i < 3; ++i) {
            state[i] = p.nodes.size();
            p.nodes.push_back(Node{.op = "result", .shape = shape, .inputs = {id}, .attributes = {i}});
        }
        inputs[0] = state[0];
        inputs[2] = state[1];
        inputs[3] = repeatMoment ? state[1] : state[2];
    }
    p.outputs.assign(state.begin(), state.end());
    for (size_t i = 0; i < 10; ++i)
        p.outputs.push_back(i);
    if (keepOld)
        p.outputs.insert(p.outputs.end(), {11, 12, 13});
    generate(p);
    return p;
}

inline void checkPlan() {
    const auto live = program(true), dead = program(false), repeat = program(false, true);
    if (dead.storage.bytes.size() != 13 || live.storage.bytes.size() != 16 ||
        std::ranges::count(dead.storage.slots, SIZE_MAX) != 2 ||
        std::ranges::count(live.storage.slots, SIZE_MAX) != 2)
        throw std::runtime_error("two Adam leaves must materialize 16 values in 13 or 16 slots");
    for (size_t i = 0; i < 3; ++i) {
        if (dead.storage.slots[15+i] != dead.storage.slots[11+i] ||
            live.storage.slots[15+i] == live.storage.slots[11+i])
            throw std::runtime_error("Adam temporary reuse must respect old-state liveness");
    }
    if (repeat.storage.slots[16] == repeat.storage.slots[12] ||
        repeat.storage.slots[17] == repeat.storage.slots[12])
        throw std::runtime_error("a duplicated moment was donated");
    auto bad = live;
    bad.storage.slots[15] = bad.storage.slots[11];
    try {
        validatePlan(bad);
    } catch (const std::runtime_error &e) {
        if (std::string_view(e.what()).find("overlapping buffer lifetimes") != std::string_view::npos)
            return;
        throw;
    }
    throw std::runtime_error("validator accepted overwrite of a returned old parameter");
}
} // namespace adam_temporary_test
