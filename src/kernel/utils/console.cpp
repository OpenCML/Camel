// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/utils/console.h"

#include <iostream>
#include <mutex>

namespace camel::utils {

namespace {

std::mutex &consoleMutex() {
    static std::mutex mutex;
    return mutex;
}

} // namespace

void writeStdout(std::string_view text, bool flush) {
    std::lock_guard lock(consoleMutex());
    std::cout.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (flush) {
        std::cout.flush();
    }
}

void flushStdout() {
    std::lock_guard lock(consoleMutex());
    std::cout.flush();
}

void writeStderr(std::string_view text) {
    std::lock_guard lock(consoleMutex());
    std::cout.flush();
    std::cerr.write(text.data(), static_cast<std::streamsize>(text.size()));
    std::cerr.flush();
}

} // namespace camel::utils
