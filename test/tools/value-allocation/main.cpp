// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"

#include <gtest/gtest.h>

#include <iostream>
#include <string_view>
#include <vector>

namespace {

/// Selects the collector mode and the count reading before the value heap exists. The test runner
/// has no libcamel, so the flags the CLI would parse are read here:
///   --gc kind=count|kind=mark-sweep   choose the collector
///   --gc-check counts                 report count/mark disagreements after the run
void readHeapFlags(
    int argc, char **argv, bool &markSweep, bool &checkCounts, std::vector<char *> &gtestArgs) {
    gtestArgs.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--gc" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            if (value == "kind=count") {
                markSweep = false;
                continue;
            }
            if (value == "kind=mark-sweep") {
                markSweep = true;
                continue;
            }
        }
        if (arg == "--gc-check" && i + 1 < argc) {
            const std::string_view value(argv[++i]);
            if (value == "counts") {
                checkCounts = true;
                continue;
            }
        }
        gtestArgs.push_back(argv[i]);
    }
    gtestArgs.push_back(nullptr);
}

} // namespace

int main(int argc, char **argv) {
    using namespace camel::core::mm;

    bool markSweep  = false;
    bool checkCounts = false;
    std::vector<char *> gtestArgs;
    readHeapFlags(argc, argv, markSweep, checkCounts, gtestArgs);

    if (checkCounts) {
        AllocatorChecks checks;
        checks.checkCounts = true;
        selectAllocatorChecks(checks);
    }
    if (!selectCollectorMode(markSweep ? CollectorMode::MarkSweep : CollectorMode::Count)) {
        std::cerr << "the value heap was already created before the collector mode was selected\n";
        return 2;
    }

    int gtestArgc = static_cast<int>(gtestArgs.size()) - 1;
    testing::InitGoogleTest(&gtestArgc, gtestArgs.data());
    const int result = RUN_ALL_TESTS();
    if (result == 0) {
        std::cout << "VALUE_ALLOCATION_OK\n";
    }
    // A count reading is taken at a collection. Count mode reports nothing there (the count is the
    // lifetime); the mark-sweep run does, after every test released what it made.
    if (checkCounts && markSweep) {
        autoSpace().majorGC();
    }
    return result;
}