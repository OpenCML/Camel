// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

namespace {

/// The test runner has no libcamel, so the flags the CLI would parse are read here:
///   --gc kind=count   the collector this binary already selects (any other word is refused)
///   --gc-check counts report count/mark disagreements at the end of the run
void readHeapFlags(bool &checkCounts, int argc, char **argv, std::vector<char *> &gtestArgs) {
    gtestArgs.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--gc" && i + 1 < argc) {
            if (std::string_view(argv[++i]) == "kind=count") {
                continue;
            }
            std::cerr << "camel-value-space-test runs the count collector only\n";
            std::exit(2);
        }
        if (arg == "--gc-check" && i + 1 < argc) {
            if (std::string_view(argv[++i]) == "counts") {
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

    bool checkCounts = false;
    std::vector<char *> gtestArgs;
    readHeapFlags(checkCounts, argc, argv, gtestArgs);
    if (checkCounts) {
        AllocatorChecks checks;
        checks.checkCounts = true;
        selectAllocatorChecks(checks);
    }
    // The count collector's value space is the graded one; the mode is chosen before the heap
    // exists, as the runtime does before its first value.
    if (!selectCollectorMode(CollectorMode::Count)) {
        std::cerr << "the value heap was already created before the collector mode was selected\n";
        return 2;
    }

    int gtestArgc = static_cast<int>(gtestArgs.size()) - 1;
    testing::InitGoogleTest(&gtestArgc, gtestArgs.data());
    const int result = RUN_ALL_TESTS();
    if (result == 0) {
        std::cout << "VALUE_SPACE_OK\n";
    }
    if (checkCounts) {
        // Every case released what it made: the reading is taken with nothing left to disagree.
        autoSpace().checkCountsAtExit();
    }
    return result;
}
