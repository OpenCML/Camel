// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Reproduce lost parameter resource identities in body inference and signature widening.

#include "camel/core/context/context.h"
#include "camel/core/operator_table.h"
#include "camel/core/type/composite/func.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/frozen_resource_owner.h"

#include <array>
#include <iostream>

namespace rt  = camel::runtime;
namespace sem = camel::core::sem;

int main() {
    using camel::core::type::FunctionTypeFactory;
    using camel::core::type::Type;
    using sem::AccessMode;
    using sem::ResourceClass;
    using sem::ResourceSignature;

    constexpr auto uri    = "mixed_resource_probe:exec_block";
    constexpr auto device = "tiles:device";
    constexpr auto driver = "tiles:driver";
    camel::core::OperatorTable::instance().declareResources(
        uri,
        sem::ResourceSpec{
            .accesses =
                {
                    sem::operandAccess(ResourceClass::Object, 0, AccessMode::Read),
                    sem::operandAccess(ResourceClass::Foreign, 0, AccessMode::Read, device),
                    sem::ambientAccess(driver, AccessMode::ReadModifyWrite),
                },
            .externalEffect = true,
        });

    ResourceSignature object{.mode = ResourceSignature::Mode::Concrete};
    object.params.push_back({0, ResourceClass::Object, {}, AccessMode::Read});
    ResourceSignature foreign{.mode = ResourceSignature::Mode::Concrete};
    foreign.params.push_back({0, ResourceClass::Foreign, device, AccessMode::Read});

    const auto separatelyWidened = rt::widened(object, foreign);
    const bool wideningCoversBoth =
        sem::covers(separatelyWidened, object) && sem::covers(separatelyWidened, foreign);
    std::cout << "widened signature covers both parameter uses: " << std::boolalpha
              << wideningCoversBoth << '\n';

    FunctionTypeFactory factory;
    auto *type = Type::Int64();
    factory.addNormArg("input", type, false);
    factory.setExitType(type);
    factory.setResources(object);
    auto *initialType = factory.build();

    auto context     = camel::core::context::Context::create();
    const auto id    = static_cast<rt::GraphId>(1);
    auto *base       = context->reserveProgram();
    auto transaction = rt::GraphTransaction::open(id, initialType);
    auto &initial    = transaction->edit();
    const auto port  = initial.addPortNode(type, initial.allocateRuntimeSlot(type));
    initial.appendNormPort(port);
    initial.setReturnNode(port, rt::GCReturnKind::Self);
    initial.setOutputNode(port);
    initial.setExitNode(port);
    auto *original = initial.encode("mixed_resource_probe", "mixed_resource_probe");
    base->bind(id, original);
    base->setRoot(original);

    rt::RuntimeGraphDraftSession session(context, base);
    rt::RuntimeGraphDraftSession::RootScope roots(session);
    auto &draft     = session.edit(original).edit();
    const auto call = draft.addOperNode(type, nullptr, uri);
    const std::array inputs{port};
    draft.setNormInputs(call, inputs);
    draft.setReturnNode(call, rt::GCReturnKind::Self);
    draft.setOutputNode(call);
    draft.setExitNode(call);

    const auto *preview             = session.prepared();
    const rt::ResourceOwner owner   = rt::frozenResourceOwner(*preview);
    const auto body                 = rt::bodySignature(owner, *preview->graph(id));
    const bool bodyCoversBoth = sem::covers(body, object) && sem::covers(body, foreign);
    std::cout << "inferred body signature covers both parameter uses: " << bodyCoversBoth << '\n';

    draft.setFuncType(initialType->withResources(rt::widened(object, body)));
    try {
        session.commit();
        std::cout << "commit accepted\n";
    } catch (const rt::GraphCommitRefused &refusal) {
        std::cerr << refusal.what() << '\n';
        return 1;
    }
    return wideningCoversBoth && bodyCoversBoth ? 0 : 1;
}
