// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "operators.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/utils/random.h"

#include <cmath>

using namespace camel::core::error;
using namespace camel::core::context;
// camel/utils/random.h, not <random>: the same seed gives the same result on every platform.
namespace rnd = camel::utils::random;

std::unordered_map<std::string, operator_t> getSimOpsMap() {
    return {
        {"pi_hits", __sim_pi_hits__},
        {"asian_call_price", __sim_asian_call_price__},
    };
}

slot_t __sim_pi_hits__(ArgsView &with, ArgsView &norm, Context &ctx) {
    int64_t samples = norm.get<int64_t>(0);
    int64_t seed    = norm.get<int64_t>(1);
    if (samples < 0) {
        throwRuntimeFault(RuntimeDiag::RuntimeError, "<pi_hits> requires samples >= 0");
    }

    rnd::Engine rng(static_cast<rnd::Engine::result_type>(seed));

    int64_t hits = 0;
    for (int64_t i = 0; i < samples; ++i) {
        double x = rnd::uniformDouble(rng, -1.0, 1.0);
        double y = rnd::uniformDouble(rng, -1.0, 1.0);
        if (x * x + y * y <= 1.0) {
            ++hits;
        }
    }
    return camel::core::rtdata::toSlot(hits);
}

slot_t __sim_asian_call_price__(ArgsView &with, ArgsView &norm, Context &ctx) {
    int64_t paths = norm.get<int64_t>(0);
    int64_t steps = norm.get<int64_t>(1);
    int64_t seed  = norm.get<int64_t>(2);
    if (paths < 0 || steps <= 0) {
        throwRuntimeFault(
            RuntimeDiag::RuntimeError,
            "<asian_call_price> requires paths >= 0 and steps > 0");
    }

    constexpr double s0    = 100.0;
    constexpr double k     = 100.0;
    constexpr double r     = 0.05;
    constexpr double sigma = 0.2;
    constexpr double t     = 1.0;
    double dt              = t / static_cast<double>(steps);
    double drift           = (r - 0.5 * sigma * sigma) * dt;
    double vol             = sigma * std::sqrt(dt);

    rnd::Engine rng(static_cast<rnd::Engine::result_type>(seed));
    rnd::NormalSource<double> normal;

    double payoff_sum = 0.0;
    for (int64_t p = 0; p < paths; ++p) {
        double s   = s0;
        double avg = 0.0;
        for (int64_t step = 0; step < steps; ++step) {
            double z = normal(rng);
            s *= std::exp(drift + vol * z);
            avg += s;
        }
        avg /= static_cast<double>(steps);
        double payoff = avg > k ? (avg - k) : 0.0;
        payoff_sum += payoff;
    }

    double price = std::exp(-r * t) * (payoff_sum / static_cast<double>(paths == 0 ? 1 : paths));
    return camel::core::rtdata::toSlot(price);
}
