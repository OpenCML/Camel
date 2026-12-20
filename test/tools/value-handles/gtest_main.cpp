// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/core/mm.h"

#include <gtest/gtest.h>

#include <iostream>

int main(int argc, char **argv) {
    camel::core::mm::selectCollectorMode(camel::core::mm::CollectorMode::Count);
    testing::InitGoogleTest(&argc, argv);
    const int result = RUN_ALL_TESTS();
    if (result == 0) {
        std::cout << "VALUE_HANDLES_OK\n";
    }
    return result;
}