// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * camel-staticcheck: a closed host for the static components and module archives.
 *
 * It links `camel-kernel-static`, `camel-std-static` and the static archives of five modules
 * (`math`, `str`, `random`, `time`, `env`), and no `libcamel` or `camel-compiler`. It calls the
 * kernel's install entries and the five module entries, creates a context whose modules come only
 * from static registration, and calls one operator of each module through the executor table:
 * `math:sqrt`, `str:to_upper`, `rand:philox`, `time:strftime` and `env:get_env`. The node case
 * beside it runs the interpreter on the same fixed inputs and compares the printed values.
 *
 * The same context is then asked for a `.cmo`. Both the direct loader and a module import refuse
 * it with the static-deployment diagnostic. A second, ordinary context in the same process still
 * attempts a dynamic load, which is the reading that the refusal belongs to the context and not to
 * the process.
 */

#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/mm.h"
#include "camel/core/module/dynamic.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/base.h"
#include "camel/execute/executor.h"
#include "camel/runtime/install.h"
#include "camel/utils/number_text.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

extern "C" camel::core::module::Module *
camel_module_create_math(camel::core::context::Context *ctx);
extern "C" camel::core::module::Module *
camel_module_create_str(camel::core::context::Context *ctx);
extern "C" camel::core::module::Module *
camel_module_create_random(camel::core::context::Context *ctx);
extern "C" camel::core::module::Module *
camel_module_create_time(camel::core::context::Context *ctx);
extern "C" camel::core::module::Module *
camel_module_create_env(camel::core::context::Context *ctx);

namespace {

using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;
namespace mm = camel::core::mm;

/// A call's arguments, as the executor's operator receives them. The five operators read only
/// scalars and slots, so the type is answered from the code the call carries; no shape or result
/// type is consulted.
struct TestArgsView final : ArgsView {
    std::vector<slot_t> slots;
    std::vector<TypeCode> codes;

    size_t size() const override { return slots.size(); }
    slot_t slot(size_t index) const override { return slots.at(index); }
    void setSlot(size_t index, slot_t value) override { slots.at(index) = value; }
    TypeCode code(size_t index) const override { return codes.at(index); }
    Type *type(size_t) const override { return nullptr; }
};

void add(TestArgsView &view, slot_t value, TypeCode code) {
    view.slots.push_back(value);
    view.codes.push_back(code);
}

String *text(const std::string &value) {
    return String::from(value, mm::autoSpace());
}

std::optional<slot_t> call(
    Context &context, const std::string &uri, TestArgsView &with, TestArgsView &norm) {
    auto op = context.execMgr().find(uri);
    if (!op) {
        return std::nullopt;
    }
    return (*op)(with, norm, context);
}

bool namedRefusal(const std::string &message) {
    return message.find("static deployment refuses") != std::string::npos;
}

int run() {
    camel_install_kernel();
    camel_install_builtin();
    std::cout << "install: kernel and builtin; std not installed\n";

    EntryConfig config;
    config.staticModulesOnly = true;
    config.requireEntry       = false;
    auto context              = Context::create(config, camel::core::error::DiagsConfig{});
    std::cout << "context: staticModulesOnly=" << (context->staticModulesOnly() ? 1 : 0) << "\n";

    struct Entry {
        const char *label;
        camel::core::module::CamelModuleFactory factory;
    };
    const Entry entries[] = {
        {"math", &camel_module_create_math},
        {"str", &camel_module_create_str},
        {"random", &camel_module_create_random},
        {"time", &camel_module_create_time},
        {"env", &camel_module_create_env},
    };
    for (const Entry &entry : entries) {
        std::string error;
        auto module = camel::core::module::registerStaticModule(context, entry.factory, &error);
        if (!module) {
            std::cerr << "FAIL static module '" << entry.label << "': " << error << "\n";
            return 1;
        }
        std::cout << "module: " << module->name() << " registered\n";
    }

    TestArgsView empty;

    {
        TestArgsView norm;
        add(norm, toSlot(Float64(2.0)), TypeCode::Float64);
        auto result = call(*context, "math:sqrt", empty, norm);
        if (!result) {
            std::cerr << "FAIL math:sqrt not in the executor table\n";
            return 1;
        }
        std::cout << "math:sqrt "
                  << camel::utils::floatText(fromSlot<Float64>(*result)) << "\n";
    }

    {
        TestArgsView norm;
        add(norm, toSlot(text("camel")), TypeCode::String);
        auto result = call(*context, "str:to_upper", empty, norm);
        if (!result) {
            std::cerr << "FAIL str:to_upper not in the executor table\n";
            return 1;
        }
        auto *out = fromSlot<String *>(*result);
        std::cout << "str:to_upper " << (out ? out->view() : std::string_view("<null>")) << "\n";
    }

    {
        Struct *key = Struct::create(2, mm::autoSpace());
        key->set<Int64>(0, 0);
        key->set<Int64>(1, 42);
        TestArgsView norm;
        add(norm, toSlot(key), TypeCode::Struct);
        add(norm, toSlot(Int64(0)), TypeCode::Int64);
        auto result = call(*context, "rand:philox", empty, norm);
        if (!result) {
            std::cerr << "FAIL rand:philox not in the executor table\n";
            return 1;
        }
        auto *words = fromSlot<Array *>(*result);
        if (!words || words->size() != 4) {
            std::cerr << "FAIL rand:philox returned no four words\n";
            return 1;
        }
        Int64 w[4];
        std::cout << "rand:philox.words";
        for (size_t i = 0; i < 4; ++i) {
            w[i] = words->get<Int64>(i);
            std::cout << ' ' << w[i];
        }
        std::cout << "\n";
        // The interpreter's `key(42)->randint<1, 7>` is `1 + bits62 % 6`; for this key the first
        // draw is below the rejection limit. The reading prints that derived value beside the four
        // words, so the comparison with the interpreter is a comparison of the same operator.
        const std::uint64_t bits =
            (static_cast<std::uint64_t>(w[0]) % 1073741824ull) * 4294967296ull +
            static_cast<std::uint64_t>(w[1]);
        const std::uint64_t limit = (4611686018427387904ull / 6ull) * 6ull;
        if (bits >= limit) {
            std::cout << "rand:philox retry-needed\n";
        } else {
            std::cout << "rand:philox " << (1ull + bits % 6ull) << "\n";
        }
    }

    {
        TestArgsView with;
        add(with, toSlot(text("%Y-%m-%d %H:%M:%S")), TypeCode::String);
        TestArgsView norm;
        add(norm, toSlot(Float64(0.0)), TypeCode::Float64);
        auto result = call(*context, "time:strftime", with, norm);
        if (!result) {
            std::cerr << "FAIL time:strftime not in the executor table\n";
            return 1;
        }
        auto *out = fromSlot<String *>(*result);
        std::cout << "time:strftime " << (out ? out->view() : std::string_view("<null>")) << "\n";
    }

    {
        TestArgsView norm;
        add(norm, toSlot(text("CAMEL_STATICCHECK")), TypeCode::String);
        auto result = call(*context, "env:get_env", empty, norm);
        if (!result) {
            std::cerr << "FAIL env:get_env not in the executor table\n";
            return 1;
        }
        if (isNullWord(*result)) {
            std::cout << "env:get_env <unset>\n";
        } else {
            auto *out = fromSlot<String *>(nullablePayload(*result));
            std::cout << "env:get_env " << (out ? out->view() : std::string_view("<null>")) << "\n";
        }
    }

    auto importedMath = context->importModule("math");
    std::cout << "import: registered math "
              << ((importedMath && importedMath->name() == "math") ? "found" : "missing") << "\n";

    std::string loadError;
    auto loaded =
        camel::core::module::loadCmoModule("math", "camel-staticcheck-missing.cmo", context, &loadError);
    std::cout << "refusal: loadCmoModule result=" << (loaded ? "module" : "null")
              << " named=" << (namedRefusal(loadError) ? "yes" : "no") << "\n";
    std::cout << "refusal: " << loadError << "\n";

    try {
        auto unregistered = context->importModule("camel_staticcheck_unregistered");
        std::cout << "refusal: importModule result="
                  << (unregistered ? "module" : "null") << " named=no\n";
    } catch (const camel::core::error::Diagnostic &diagnostic) {
        const std::string message = diagnostic.toText();
        std::cout << "refusal: importModule named=" << (namedRefusal(message) ? "yes" : "no")
                  << "\n";
        std::cout << "refusal: " << message << "\n";
    }

    // Control: in the same process, an ordinary context still tries the dynamic load. The refusal
    // above is the static context's property, not a process-wide flag.
    EntryConfig dynamicConfig;
    dynamicConfig.requireEntry = false;
    auto dynamicContext =
        Context::create(dynamicConfig, camel::core::error::DiagsConfig{});
    std::string dynamicError;
    auto dynamicLoaded = camel::core::module::loadCmoModule(
        "math", "camel-staticcheck-missing.cmo", dynamicContext, &dynamicError);
    std::cout << "control: dynamic_context staticModulesOnly="
              << (dynamicContext->staticModulesOnly() ? 1 : 0)
              << " attempted_dynamic_load=" << (namedRefusal(dynamicError) ? 0 : 1)
              << " result=" << (dynamicLoaded ? "module" : "null") << "\n";
    return 0;
}

} // namespace

int main() {
    try {
        return run();
    } catch (const camel::core::error::Diagnostic &diagnostic) {
        std::cerr << diagnostic.toText() << "\n";
        return 1;
    }
}