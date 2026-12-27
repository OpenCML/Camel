// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include <ostream>

#ifndef CAMEL_CLI_TIMEIT_H
#define CAMEL_CLI_TIMEIT_H

#include <iosfwd>

/**
 * Timeit mode runs a single named pass repeatedly from a freshly rebuilt graph. A pass that ends
 * with an error value is reported through `diagnosticsOut` when one is given (the command line's
 * one report), and on standard error otherwise.
 */
int runTimeitMode(std::ostream &os, bool useJsonFormat, std::ostream *diagnosticsOut = nullptr);

#endif
