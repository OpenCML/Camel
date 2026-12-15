// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/execute/pass/runtime_trans.h"

namespace ctx = camel::core::context;

class BytecodeDumpPass : public RuntimeGraphTranslatePass {
  public:
    BytecodeDumpPass(const ctx::context_ptr_t &ctx) : RuntimeGraphTranslatePass(ctx) {}
    virtual ~BytecodeDumpPass() = default;

    virtual const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

class LinkedBytecodeDumpPass : public RuntimeGraphTranslatePass {
  public:
    LinkedBytecodeDumpPass(const ctx::context_ptr_t &ctx) : RuntimeGraphTranslatePass(ctx) {}
    virtual ~LinkedBytecodeDumpPass() = default;

    virtual const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};

/// The two images of one program side by side: the one std::fvm compiles (the one strategy, no
/// fork points) and the one the parallel scheduler's host image compiles (the same strategy, fork
/// points asked for). Per graph it prints whether the second is the first plus the chain
/// instructions and nothing else, comparing the instruction sequences with every pc each
/// instruction names replaced by the instruction it lands on -- the addresses differ between two
/// images of the same program, the instructions must not.
class ForkMirrorPass : public RuntimeGraphTranslatePass {
  public:
    ForkMirrorPass(const ctx::context_ptr_t &ctx) : RuntimeGraphTranslatePass(ctx) {}
    virtual ~ForkMirrorPass() = default;

    virtual const camel::runtime::Program *
    apply(const camel::runtime::Program *program, std::ostream &os) override;
};
