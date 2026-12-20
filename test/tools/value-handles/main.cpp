// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The hand-written program a generated program resembles: only the public runtime facade, the
// static kernel archive, Count mode before any space is made, handles and a region. The allocation
// readings macro prints the exit line; a normal build runs the same program without it.

#include "camel/rt.h"

#include <cstdio>

int main() {
    camel::core::mm::selectCollectorMode(camel::core::mm::CollectorMode::Count);
    return camel::rt::run(1000, [] {
        using namespace camel::rt::heap;

        const camel::rt::Site site{};
        Region region;
        bool ok = true;
        {
            Str a      = Str::make(region, "region ");
            Str b      = Str::make(region, "text");
            Str joined = Str::concat(region, a, b);
            ok = ok && a.get() != nullptr && b.get() != nullptr && joined.get() != nullptr;

            camel::rt::heap::Array<int64_t> values =
                camel::rt::heap::Array<int64_t>::make(region, 3);
            camel::rt::heap::Array<int64_t> changed = set(values, 1, int64_t{42}, site);
            ok = ok && at(changed, 1, site) == 42;
        }
        region.reset();

        std::printf("VALUE_HANDLES_MINI %s\n", ok ? "OK" : "FAILED");
        return ok ? 0 : 1;
    });
}