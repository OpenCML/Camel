// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/builtin/operators/io.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/base.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/complex.h"

#include "complex_format.h"
#include "float_format.h"
#include "fmt/args.h"
#include "text_format.h"

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::type;
using namespace camel::core::rtdata;
#include "fmt/core.h"

#include "camel/utils/console.h"

#include <sstream>

#include "complex_format.h"
#include "float_format.h"

namespace {

/// What `print` and `println` write for their arguments, without a line end: the arguments
/// separated by one space, or, with a format (`print<fmt>(...)`), the format with the
/// arguments put in. The write gives back nothing (design principles 3.1): the program's own
/// output is an effect, not a value. `count` is how many ordinary arguments to write, so the
/// operation that writes an observed value can leave out the position its call was given.
/// `formatted` says whether a format was given.
void writeArguments(
    ArgsView &with, ArgsView &norm, std::ostringstream &out, bool &formatted, size_t count) {
    formatted = with.size() > 0;
    if (!formatted) {
        for (size_t i = 0; i < count; i++) {
            if (i > 0) {
                out << " ";
            }
            printSlot(out, norm.slot(i), norm.type(i));
        }
        return;
    }
    String *fmtStrObj  = with.get<String *>(0);
    std::string fmtStr = fmtStrObj->toString();

    fmt::dynamic_format_arg_store<fmt::format_context> store;
    for (size_t i = 0; i < count; ++i) {
        TypeCode code = norm.code(i);
        switch (code) {
        case TypeCode::Int32:
            store.push_back(norm.get<Int32>(i));
            break;
        case TypeCode::Int64:
            store.push_back(norm.get<Int64>(i));
            break;
        case TypeCode::Float32:
            store.push_back(camel::builtin::LanguageFloat<Float32>{norm.get<Float32>(i)});
            break;
        case TypeCode::Float64:
            store.push_back(
                camel::builtin::LanguageFloat<Float64>{
                    norm.get<Float64>(i),
                    camel::builtin::FloatTextFormat::Float64});
            break;
        case TypeCode::BFloat16:
            // A bf16 or an f16 in a format is printed by its own type's text (7.7):
            // the value widens to f32 exactly, and the format says whose text a
            // plain `{}` writes.
            store.push_back(
                camel::builtin::LanguageFloat<Float32>{
                    rtdata::halfValueFloat(norm.slot(i), code),
                    camel::builtin::FloatTextFormat::BFloat16});
            break;
        case TypeCode::Float16:
            store.push_back(
                camel::builtin::LanguageFloat<Float32>{
                    rtdata::halfValueFloat(norm.slot(i), code),
                    camel::builtin::FloatTextFormat::Float16});
            break;
        case TypeCode::Complex64: {
            const Complex *value = norm.get<Complex *>(i);
            store.push_back(
                camel::builtin::LanguageComplex<Float32>{
                    value != nullptr ? value->realF() : Float32{0},
                    value != nullptr ? value->imaginaryF() : Float32{0}});
            break;
        }
        case TypeCode::Complex128: {
            const Complex *value = norm.get<Complex *>(i);
            store.push_back(
                camel::builtin::LanguageComplex<Float64>{
                    value != nullptr ? value->real() : Float64{0},
                    value != nullptr ? value->imaginary() : Float64{0}});
            break;
        }
        default:
            std::ostringstream oss;
            printSlot(oss, norm.slot(i), norm.type(i));
            store.push_back(camel::builtin::CodePointText{oss.str()});
            break;
        }
    }
    try {
        out << fmt::vformat(fmtStr, store);
    } catch (const fmt::format_error &e) {
        throwRuntimeFault(RuntimeDiag::FormatFailed, std::string(fmtStr), std::string(e.what()));
    }
}

} // namespace

// The text of one call is built whole and handed to the console in one write
// (camel/utils/console.h), so calls running at the same time never cut each other's lines.
// `print` ends nothing with a line end, with a format or without; `println` ends what it
// writes with exactly one (design principles 13.2). Neither gives back the value it wrote: the
// program's output is an effect and not a value (design principles 3.1), and watching a value is
// `debug::print`.
slot_t __op_print__(ArgsView &with, ArgsView &norm, Context &ctx) {
    std::ostringstream out;
    bool formatted = false;
    writeArguments(with, norm, out, formatted, norm.size());
    // A formatted print is flushed as it was when it ended a line.
    camel::utils::writeStdout(out.str(), formatted);
    return NullSlot;
}

slot_t __op_println__(ArgsView &with, ArgsView &norm, Context &ctx) {
    std::ostringstream out;
    bool formatted = false;
    writeArguments(with, norm, out, formatted, norm.size());
    out << '\n';
    camel::utils::writeStdout(out.str(), true);
    return NullSlot;
}

// `eprintln` is `println` on the standard error stream: same text, one line end, and nothing given
// back (design principles 3.1). It is in the prelude (the rule on question 2), so a program writes
// it without an import.
slot_t __op_eprintln__(ArgsView &with, ArgsView &norm, Context &ctx) {
    std::ostringstream out;
    bool formatted = false;
    writeArguments(with, norm, out, formatted, norm.size());
    out << '\n';
    camel::utils::writeStderr(out.str());
    return NullSlot;
}

// `debug::print` (design principles 3.1): the observation of a value on its way through a
// pipeline. It writes what `print` writes -- the arguments' own text, or the text their format
// makes of them -- to the standard error after the place the call was written, and gives back
// its first argument, so it can stand in a chain (`x->debug::print->f`) and in a pure function
// without changing the function's type. The place is the last ordinary argument: `debug:print`
// declares `CallSpec::callSiteAtArity`, and the builder adds the position of the call as one more
// constant argument (src/compile/src/gir/builder_call.cpp), which is the second position of the
// declaration in `debug.cml`. The write names the `channel` resource the library declares
// `observed`: in the semantics it changes nothing -- it enters no resource set, it orders nothing
// and a differential test compares nothing of it -- and in the build it is the output the debugger
// asked for. It goes to the standard error, not the console, so what the program itself outputs
// stays apart from what the debugger sees.
//
// A value the format cannot render changes no program result: one explanatory line goes to the
// debug channel, the original value is returned, and no fault enters the program (design
// principles 3.1; docs/design/evaluation/resources.cn.md 3). `print` and `println` still report the
// same formatting failure as a fault of the program; the observation owns the failure because its
// write is the debugger's, not the program's.
slot_t __op_debug_print__(ArgsView &with, ArgsView &norm, Context &ctx) {
    const bool hasPlace = norm.size() > 1;
    const size_t values = hasPlace ? norm.size() - 1 : norm.size();
    String *place       = hasPlace ? norm.get<String *>(values) : nullptr;
    std::ostringstream out;
    bool formatted = false;
    try {
        writeArguments(with, norm, out, formatted, values);
    } catch (const RuntimeFault &fault) {
        if (fault.diag() != RuntimeDiag::FormatFailed) {
            throw;
        }
        // The reason is what the formatter refused, not the whole diagnostic: the line says where
        // the observation stands and why nothing was written for it, and never changes the value
        // the expression hands on.
        const std::vector<std::string> &args = fault.formatArgs();
        const std::string reason = args.size() > 1 ? args[1] : std::string(fault.what());
        const std::string where  = place != nullptr && !place->toString().empty()
                                       ? fmt::format("[{}] ", place->toString())
                                       : std::string();
        camel::utils::writeStderr(fmt::format("{}<cannot format: {}>\n", where, reason));
        return norm.size() > 0 ? norm.slot(0) : NullSlot;
    }
    std::string line;
    if (hasPlace) {
        line = fmt::format(
            "[{}] {}\n",
            place != nullptr ? place->toString() : std::string(),
            out.str());
    } else {
        line = fmt::format("{}\n", out.str());
    }
    camel::utils::writeStderr(line);
    return norm.size() > 0 ? norm.slot(0) : NullSlot;
}
