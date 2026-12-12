// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * onnx module wiring: the `export_model` operator group and its executor. `supported_operators`
 * has a fixed signature and is declared in stdlib/onnx.cml; the module keeps its
 * kernel in the executor below.
 */

#include "module.h"

#include "../tensor/tensor.h"
#include "../tensor/type.h"
#include "emitter.h"
#include "exporter.h"
#include "lowering.h"
#include "model.h"
#include "passes/export.h"
#include "proto/onnx_writer.h"

#include "../tensor/interop.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/native.h"

#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm/gen.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/resolver.h"
#include "camel/execute/executor.h"
#include "camel/runtime/node_roles.h"
#include "camel/utils/path.h"
#include "ort_library.h"

#include "../tensor/ops/support.h"
#include "registrations.gen.h"
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <span>
#include <string>
#include <vector>

using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::type;
using camel::core::rtdata::makeError;
using camel::core::rtdata::makeOk;

namespace {

/// The name an error value carries when the operator itself made it: an operator does not know
/// its call site, so a report of such a value names the operator instead of a position
/// (docs/technical/29_nullable_and_fallible_values.md 8).
constexpr std::string_view kExportOperator = "<onnx::export_model>";

/// The name an error value carries when `onnx::model` itself made it.
constexpr std::string_view kModelOperator = "<onnx::model>";

/// The name an error value carries when `onnx::save` itself made it.
constexpr std::string_view kSaveOperator = "<onnx::save>";

/// The name an error value carries when `onnx::run` itself made it.
constexpr std::string_view kRunOperator = "<onnx::run>";

/// The result type of the call form: writing the model can fail, so the call gives `void!`
/// (a refusal to translate the function, or a file that cannot be written).
TupleType *fallibleVoid() {
    static TupleType *type = TupleType::fallible(Type::Void());
    return type;
}

// The stage form of the export (`onnx::export_model` as a pass): the same translation
// `onnx::model` makes, with the file written out. A program that wants the value writes
// `model(fn, example)->save<out: path>` instead; this entry stays for the pass, which names the
// stage and gets its path from the pipeline's `out` parameter.
//
// The names and the defaults of the `with` parameters are the declaration's
// (`stdlib/onnx.cml`), which is the one source of the operator's signature (design principles
// 6.4): a call names them, skips one that has a default, and the value it left out arrives here
// as that default -- an empty axis list, the target the model is checked against.
// `example` is the argument of a one-parameter `fn`, or a tuple with one example per parameter.
// A refusal to translate the function and a file that cannot be written are error values
// (`ExportUnsupported`, `IOError`): exporting is a tool, and the caller decides how to report
// what it could not do.
/// The examples a call gives the export: the argument of a one-parameter function, or a tuple with
/// one example per parameter. The export and the model entry read them the same way.
std::vector<camel::onnx::Example> examplesOf(::Function *fn, ArgsView &norm) {
    std::vector<camel::onnx::Example> examples;
    const size_t params = fn && fn->graph() ? fn->graph()->normPorts().size() : 0;
    if (params == 1 || norm.type(1)->code() != TypeCode::Tuple) {
        examples.push_back({norm.slot(1), norm.type(1)});
    } else {
        auto *tupleType = static_cast<TupleType *>(norm.type(1));
        auto *tuple     = norm.get<::Tuple *>(1);
        for (size_t i = 0; i < tupleType->size(); ++i) {
            examples.push_back({tuple->get<slot_t>(i), tupleType->typeAt(i)});
        }
    }
    return examples;
}

slot_t exportKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn   = norm.get<::Function *>(0);
    auto *path = with.get<::String *>(0);
    camel::onnx::ExportOptions options;
    if (with.size() > 1) {
        options.dynamicAxes = camel::tensor::parseIntArray(with.get<::Array *>(1), with.type(1));
    }
    if (with.size() > 2) {
        options.target = with.get<::String *>(2)->toString();
    }
    std::vector<camel::onnx::Example> examples = examplesOf(fn, norm);
    try {
        // The export simplifies the function with the passes of the pipeline, macro expansion
        // included, and the macro evaluator reaches safepoints. This kernel and the exporter
        // hold the function, the examples, the path and every constant they translate as raw
        // slots (and key tables by their addresses), so nothing may move until it is done.
        // Its allocation is bounded by the size of the exported graph.
        camel::core::mm::NoCollectionScope noCollection;
        const camel::onnx::Model model = camel::onnx::exportFunction(ctx, fn, examples, options);
        camel::onnx::writeModelFile(model, camel::utils::pathFromUtf8(path->toString()));
    } catch (const camel::onnx::ExportError &e) {
        // The refusal names the construct it is about, and that position travels in the error
        // value: a value nobody handles is reported where the export stopped (design
        // principles 3.9; entry_args.cpp#reportUnhandledError). The message stays what the
        // exporter said -- the kind says it was the export, so it is not repeated.
        return makeError(
            "ExportUnsupported",
            e.what(),
            e.location().empty() ? kExportOperator : e.location());
    } catch (const camel::onnx::FileWriteError &e) {
        // The file could not be written: everything else about the request was accepted.
        return makeError("IOError", e.what(), kExportOperator);
    } catch (const std::runtime_error &e) {
        // A refusal the runtime made in the graph's own terms (a loop whose shape this export
        // cannot read, for one): nothing about the file, so it is answered as a refusal of the
        // export rather than as a write that failed.
        return makeError("ExportUnsupported", e.what(), kExportOperator);
    }
    return makeOk(NullSlot, fallibleVoid());
}

// model<dynamic_axes: int[] = [], target: string = 'onnxruntime-cpu'>(fn, example) => Model<F>!
//
// The translation itself is the export's: this entry and `export_model` call the same
// `camel::onnx::exportFunction`, against the same lowering table, and refuse with the same
// diagnostics. What differs is where the result goes: the file form writes it, this one answers
// it as a value so `save` and `run` can take it.
//
// What the value holds is the serialized bytes and nothing else (see model.h): the export reads
// the function, the examples and the constants inside a `NoCollectionScope`, and this value
// outlives that call, so it must not borrow any of them.
slot_t modelKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *fn = norm.get<::Function *>(0);
    camel::onnx::ExportOptions options;
    if (with.size() > 0) {
        options.dynamicAxes = camel::tensor::parseIntArray(with.get<::Array *>(0), with.type(0));
    }
    if (with.size() > 1) {
        options.target = with.get<::String *>(1)->toString();
    }
    std::vector<camel::onnx::Example> examples = examplesOf(fn, norm);
    TupleType *resultType = TupleType::fallible(camel::onnx::ModelType::of(norm.type(0)));
    try {
        camel::core::mm::NoCollectionScope noCollection;
        const camel::onnx::Model model = camel::onnx::exportFunction(ctx, fn, examples, options);
        const std::vector<std::byte> bytes = camel::onnx::serialize(model);
        auto *value                        = camel::onnx::ModelValue::create(
            std::span<const std::byte>(bytes.data(), bytes.size()),
            camel::core::mm::autoSpace());
        return makeOk(camel::core::rtdata::toSlot(value), resultType);
    } catch (const camel::onnx::ExportError &e) {
        return makeError(
            "ExportUnsupported",
            e.what(),
            e.location().empty() ? kModelOperator : e.location());
    }
}

// save<out: string>(m: Model<F>) => void!
//
// Writes the bytes a model holds and nothing else: the file is the model, and it is the same file
// `export_model` wrote, because both write the bytes of one translation. `out` is a `with`
// parameter for the same reason `export_model`'s is: it decides which file, not what is written.
slot_t saveKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)ctx;
    auto *model = norm.get<camel::onnx::ModelValue *>(0);
    const std::filesystem::path path =
        camel::utils::pathFromUtf8(with.get<::String *>(0)->toString());
    try {
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw camel::onnx::FileWriteError(
                "onnx: cannot open '" + camel::utils::pathToUtf8(path) + "' for writing");
        }
        const std::span<const std::byte> bytes = model->bytes();
        out.write(
            reinterpret_cast<const char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            throw camel::onnx::FileWriteError(
                "onnx: failed to write '" + camel::utils::pathToUtf8(path) + "'");
        }
    } catch (const camel::onnx::FileWriteError &e) {
        return makeError("IOError", e.what(), kSaveOperator);
    } catch (const std::runtime_error &e) {
        return makeError("ExportUnsupported", e.what(), kSaveOperator);
    }
    return makeOk(NullSlot, fallibleVoid());
}

// run<model: Model<F>>(args) => ResultOf<F>!
//
// Running a model means the translated function applied to `args`; the ONNX runtime is only how
// it is computed, so the effect of the call is the effect of that function. The model is a value
// the translation already finished: its bytes are the whole of what there is to run, which is why
// the call needs no graph of its own and why `model` is a `with` parameter (it decides which
// model, not what is computed).
//
// No runtime is loaded in this build: the module does not link or open the ONNX runtime, so every
// call answers the error value the declaration promises (`ExportUnsupported`) instead of a result.
// A caller that wants a result reports it as an error; one that does not gets the unhandled-error
// diagnostic of the run, which names this operator's place in the program. The session, the
// dlopen of the C API and the DLPack handover of the tensors are the next step, and they replace
// the body of this function alone.
/// The ONNX tensor element type of a Camel element type, 0 when ONNX has none.
int onnxElementTypeOf(camel::core::type::TypeCode code) {
    using camel::core::type::TypeCode;
    switch (code) {
    case TypeCode::Float32:
        return 1;
    case TypeCode::Float64:
        return 11;
    case TypeCode::Float16:
        return 10;
    case TypeCode::BFloat16:
        return 16;
    case TypeCode::Int32:
        return 6;
    case TypeCode::Int64:
        return 7;
    case TypeCode::Bool:
        return 9;
    default:
        return 0;
    }
}

/// The Camel element type of an ONNX tensor element type, null when this build has none.
camel::core::type::Type *nativeTypeOfOnnx(int element) {
    using camel::core::type::Type;
    switch (element) {
    case 1:
        return Type::Float32();
    case 11:
        return Type::Float64();
    case 10:
        return Type::Float16();
    case 16:
        return Type::BFloat16();
    case 6:
        return Type::Int32();
    case 7:
        return Type::Int64();
    case 9:
        return Type::Bool();
    default:
        return nullptr;
    }
}

/// An element type and a shape the way a program writes them, for a diagnostic that has to say what
/// the two sides are: `f32[2]` against `f32[3]`.
std::string describeTensor(const char *element, std::span<const std::int64_t> shape) {
    std::string text = element;
    text += "[";
    for (std::size_t i = 0; i < shape.size(); ++i) {
        if (i != 0) {
            text += ",";
        }
        text += shape[i] < 0 ? "?" : std::to_string(shape[i]);
    }
    text += "]";
    return text;
}

/// The name ONNX gives an element type, as a diagnostic says it.
const char *onnxElementName(int element) {
    switch (element) {
    case 1:
        return "f32";
    case 11:
        return "f64";
    case 10:
        return "f16";
    case 16:
        return "bf16";
    case 6:
        return "i32";
    case 7:
        return "i64";
    case 9:
        return "bool";
    default:
        return "?";
    }
}

/// The name this language gives an element type, as a diagnostic says it.
const char *camelElementName(camel::core::type::TypeCode code) {
    using camel::core::type::TypeCode;
    switch (code) {
    case TypeCode::Float32:
        return "f32";
    case TypeCode::Float64:
        return "f64";
    case TypeCode::Float16:
        return "f16";
    case TypeCode::BFloat16:
        return "bf16";
    case TypeCode::Int32:
        return "i32";
    case TypeCode::Int64:
        return "i64";
    case TypeCode::Bool:
        return "bool";
    default:
        return "?";
    }
}

slot_t runKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    (void)norm;
    (void)ctx;
    auto *model = with.get<camel::onnx::ModelValue *>(0);
    if (model == nullptr) {
        return makeError("RuntimeUnavailable", "onnx: no model was given to `run`", kRunOperator);
    }
    const std::span<const std::byte> bytes = model->bytes();

    camel::onnx::ort::Library runtime;
    if (!runtime.open()) {
        return makeError("RuntimeUnavailable", runtime.message(), kRunOperator);
    }
    // The runtime is loaded and speaks the API version this build drives. What follows builds the
    // session from `model->bytes()` -- those bytes are the whole content of a model -- and reads
    // back what the model asks for, so that the step that hands the arguments over knows the names,
    // the element types and the shapes. Running is not implemented yet, and the error path says so
    // with what the session reported: a model the runtime refuses and a table this build misreads
    // then say different things instead of both crashing.
    const camel::onnx::ort::ApiView api = runtime.table();
    using ApiView                       = camel::onnx::ort::ApiView;
    const auto messageOf                = [&api](ApiView::Status *status) {
        std::string text = "onnx: the runtime reported an error without a message";
        if (status != nullptr) {
            const char *message = api.getErrorMessage(status);
            if (message != nullptr) {
                text = message;
            }
            api.releaseStatus(status);
        }
        return text;
    };

    // Everything below is released on the one way out, whatever happened on the way there: the
    // borrowed tensors first, then the session and what it was made from.
    ApiView::Env *env                = nullptr;
    ApiView::SessionOptions *options = nullptr;
    ApiView::Session *session        = nullptr;
    ApiView::Allocator *allocator    = nullptr;
    ApiView::MemoryInfo *memoryInfo  = nullptr;
    std::vector<ApiView::Value *> inputValues;
    std::vector<ApiView::Value *> outputValues;
    std::vector<const char *> inputNames;
    std::vector<const char *> outputNames;
    std::vector<char *> allocatedNames;
    ::Array *result = nullptr;

    const auto releaseAll = [&]() {
        for (ApiView::Value *value : outputValues) {
            api.releaseValue(value);
        }
        for (ApiView::Value *value : inputValues) {
            api.releaseValue(value);
        }
        outputValues.clear();
        inputValues.clear();
        if (memoryInfo != nullptr) {
            api.releaseMemoryInfo(memoryInfo);
            memoryInfo = nullptr;
        }
        for (char *name : allocatedNames) {
            if (ApiView::Status *freed = api.allocatorFree(allocator, name); freed != nullptr) {
                api.releaseStatus(freed);
            }
        }
        allocatedNames.clear();
        if (session != nullptr) {
            api.releaseSession(session);
            session = nullptr;
        }
        if (options != nullptr) {
            api.releaseSessionOptions(options);
            options = nullptr;
        }
        if (env != nullptr) {
            api.releaseEnv(env);
            env = nullptr;
        }
    };
    const auto fail = [&](const char *kind, const std::string &text) -> slot_t {
        releaseAll();
        return makeError(kind, text, kRunOperator);
    };

    ApiView::Status *status = api.createEnv(2 /* ORT_LOGGING_LEVEL_WARNING */, "camel-onnx", &env);
    if (status == nullptr) {
        status = api.createSessionOptions(&options);
    }
    if (status == nullptr) {
        status = api.createSessionFromArray(env, bytes.data(), bytes.size(), options, &session);
    }
    if (status != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() +
                " could not turn this model into a session: " + messageOf(status));
    }

    std::size_t inputCount  = 0;
    std::size_t outputCount = 0;
    if (ApiView::Status *read = api.sessionGetInputCount(session, &inputCount); read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() +
                " would not state its inputs: " + messageOf(read));
    }
    if (ApiView::Status *read = api.sessionGetOutputCount(session, &outputCount); read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() +
                " would not state its outputs: " + messageOf(read));
    }
    if (ApiView::Status *read = api.getAllocatorWithDefaultOptions(&allocator); read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() + " has no default allocator: " + messageOf(read));
    }

    // The names, in the model's order: `Run` binds by name, and the arguments of `run` bind by
    // position, which is the order the function's parameters were translated in.
    for (std::size_t i = 0; i < inputCount; ++i) {
        char *name = nullptr;
        if (ApiView::Status *read = api.sessionGetInputName(session, i, allocator, &name);
            read != nullptr) {
            return fail(
                "RuntimeUnavailable",
                "onnx: runtime " + runtime.version() + " would not name input " +
                    std::to_string(i) + ": " + messageOf(read));
        }
        allocatedNames.push_back(name);
        inputNames.push_back(name);
    }
    for (std::size_t i = 0; i < outputCount; ++i) {
        char *name = nullptr;
        if (ApiView::Status *read = api.sessionGetOutputName(session, i, allocator, &name);
            read != nullptr) {
            return fail(
                "RuntimeUnavailable",
                "onnx: runtime " + runtime.version() + " would not name output " +
                    std::to_string(i) + ": " + messageOf(read));
        }
        allocatedNames.push_back(name);
        outputNames.push_back(name);
    }

    if (inputCount != norm.size()) {
        return fail(
            "ExportUnsupported",
            "onnx: the model takes " + std::to_string(inputCount) +
                " input(s) and `run` was given " + std::to_string(norm.size()));
    }
    if (outputCount != 1) {
        return fail(
            "ExportUnsupported",
            "onnx: the model has " + std::to_string(outputCount) +
                " outputs and this build hands back one");
    }

    if (ApiView::Status *read = api.createCpuMemoryInfo(
            1 /* OrtArenaAllocator */,
            0 /* OrtMemTypeDefault */,
            &memoryInfo);
        read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() + " has no CPU memory: " + messageOf(read));
    }

    // What the model asks for, against what the program handed over: the element type and every
    // extent, compared before a tensor is made, so that a wrong shape is a diagnostic and not a
    // failed `CreateTensor`. A dynamic extent (a name instead of a number) takes whatever is given.
    for (std::size_t i = 0; i < inputCount; ++i) {
        auto *argument = norm.get<::Array *>(i);
        if (argument == nullptr) {
            return fail(
                "ExportUnsupported",
                "onnx: argument " + std::to_string(i) + " of `run` is not a tensor");
        }
        ApiView::TypeInfo *typeInfo = nullptr;
        if (ApiView::Status *read = api.sessionGetInputTypeInfo(session, i, &typeInfo);
            read != nullptr) {
            return fail(
                "RuntimeUnavailable",
                "onnx: runtime " + runtime.version() + " would not describe input '" +
                    std::string(inputNames[i]) + "': " + messageOf(read));
        }
        const ApiView::TensorTypeAndShapeInfo *tensorInfo = nullptr;
        ApiView::Status *read    = api.castTypeInfoToTensorInfo(typeInfo, &tensorInfo);
        std::int32_t elementType = 0;
        std::size_t extents      = 0;
        if (read == nullptr) {
            read = api.getTensorElementType(tensorInfo, &elementType);
        }
        if (read == nullptr) {
            read = api.getDimensionsCount(tensorInfo, &extents);
        }
        std::vector<std::int64_t> shape(extents, 0);
        if (read == nullptr && extents > 0) {
            read = api.getDimensions(tensorInfo, shape.data(), extents);
        }
        api.releaseTypeInfo(typeInfo);
        if (read != nullptr) {
            return fail(
                "RuntimeUnavailable",
                "onnx: runtime " + runtime.version() + " would not describe input '" +
                    std::string(inputNames[i]) + "': " + messageOf(read));
        }
        const int wanted = onnxElementTypeOf(argument->dtype());
        if (wanted == 0 || wanted != elementType) {
            return fail(
                "ExportUnsupported",
                "onnx: model input '" + std::string(inputNames[i]) + "' is " +
                    describeTensor(onnxElementName(elementType), shape) + ", the argument is " +
                    describeTensor(camelElementName(argument->dtype()), argument->shapeSpan()));
        }
        const std::span<const std::int64_t> given = argument->shapeSpan();
        bool sameShape                            = given.size() == shape.size();
        for (std::size_t d = 0; sameShape && d < given.size(); ++d) {
            sameShape = shape[d] < 0 || shape[d] == given[d];
        }
        if (!sameShape) {
            return fail(
                "ExportUnsupported",
                "onnx: model input '" + std::string(inputNames[i]) + "' is " +
                    describeTensor(onnxElementName(elementType), shape) + ", the argument is " +
                    describeTensor(camelElementName(argument->dtype()), argument->shapeSpan()));
        }
        // The array's bytes are lent to the runtime here and give it no reference of their own:
        // the slot of the argument keeps the array alive for as long as this call runs, and this
        // vector states that the borrow ends with `releaseAll`.
        ApiView::Value *value = nullptr;
        if (ApiView::Status *made = api.createTensorWithDataAsOrtValue(
                memoryInfo,
                argument->rawData(),
                argument->byteSize(),
                shape.data(),
                shape.size(),
                elementType,
                &value);
            made != nullptr) {
            return fail(
                "RuntimeUnavailable",
                "onnx: runtime " + runtime.version() + " would not take input '" +
                    std::string(inputNames[i]) + "': " + messageOf(made));
        }
        inputValues.push_back(value);
    }

    outputValues.assign(outputCount, nullptr);
    if (ApiView::Status *ran = api.run(
            session,
            nullptr,
            inputNames.data(),
            inputValues.data(),
            inputValues.size(),
            outputNames.data(),
            outputValues.size(),
            outputValues.data());
        ran != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() + " could not run the model: " + messageOf(ran));
    }

    // The one output, copied into an array of this heap: the runtime owns the bytes of a value and
    // hands them out only for reading, so they are copied here and the value is released with the
    // rest (`releaseAll`), never after the copy.
    ApiView::Value *output                      = outputValues.front();
    ApiView::TensorTypeAndShapeInfo *outputInfo = nullptr;
    if (ApiView::Status *read = api.getTensorTypeAndShape(output, &outputInfo); read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() +
                " would not describe what it produced: " + messageOf(read));
    }
    std::int32_t outputElement = 0;
    std::size_t outputRank     = 0;
    ApiView::Status *read      = api.getTensorElementType(outputInfo, &outputElement);
    if (read == nullptr) {
        read = api.getDimensionsCount(outputInfo, &outputRank);
    }
    std::vector<std::int64_t> outputShape(outputRank, 0);
    if (read == nullptr && outputRank > 0) {
        read = api.getDimensions(outputInfo, outputShape.data(), outputRank);
    }
    void *outputData = nullptr;
    if (read == nullptr) {
        read = api.getTensorMutableData(output, &outputData);
    }
    api.releaseTensorTypeAndShapeInfo(outputInfo);
    if (read != nullptr) {
        return fail(
            "RuntimeUnavailable",
            "onnx: runtime " + runtime.version() +
                " would not hand back what it produced: " + messageOf(read));
    }
    camel::core::type::Type *element = nativeTypeOfOnnx(outputElement);
    if (element == nullptr || outputData == nullptr) {
        return fail(
            "ExportUnsupported",
            "onnx: the model's output is " +
                describeTensor(onnxElementName(outputElement), outputShape) +
                " and this build has no such element type");
    }
    const camel::core::type::ArrayType *arrayType =
        camel::core::type::ArrayType::create(element, outputShape);
    result = ::Array::create(camel::tensor::ops::resultAllocator(), arrayType, outputShape);
    std::memcpy(result->rawData(), outputData, result->byteSize());

    // What the operator owes its caller is the value the function type says: an array when the
    // translated function returns one, and the one element itself when it returns a scalar -- the
    // runtime keeps an f32 as its bit pattern in a slot, and a model hands every tensor back with
    // a shape, so a one-element output of a scalar function is that element. The declared type, not
    // the element count, is what tells the two apart: a function that returns `f32[1]` answers the
    // array, a function that returns `f32` answers the element. Left as the array, a scalar call's
    // slot held the array's handle where the caller reads a float -- `chain_vjp_onnx` printed
    // `runtime=-897.31396` and `runtime=-9.318241e+36` in two runs, the bits of a handle read as an
    // f32, a different number each run.
    const camel::core::type::Type *wanted = with.resultType();
    // `ResultOf<F>!` arrives as the fallible tuple `(value, error)`: what the model's function
    // answers is its first element. A call that declares only the value keeps `wanted` itself.
    const camel::core::type::Type *wantedValue = wanted;
    if (wanted != nullptr && wanted->code() == camel::core::type::TypeCode::Tuple &&
        static_cast<const camel::core::type::TupleType *>(wanted)->size() > 0) {
        wantedValue = static_cast<const camel::core::type::TupleType *>(wanted)->typeAt(0);
    }
    const bool wantedIsArray =
        wantedValue != nullptr && wantedValue->code() == camel::core::type::TypeCode::Array;
    const bool wantedIsTuple =
        wantedValue != nullptr && wantedValue->code() == camel::core::type::TypeCode::Tuple;
    slot_t value = 0;
    if (wantedValue != nullptr && !wantedIsArray && !wantedIsTuple && result->numel() == 1) {
        const std::size_t bytes =
            result->elementSize() < sizeof(slot_t) ? result->elementSize() : sizeof(slot_t);
        std::memcpy(&value, result->rawData(), bytes);
    } else {
        value = camel::tensor::ops::wrap(nullptr, result);
    }
    // The call declares what it reads back: a fallible result arrives as a tuple of the value and
    // its error, so the one value travels in a two-element tuple; a call that declares only the
    // value reads it directly.
    if (wanted != nullptr && wanted->code() == camel::core::type::TypeCode::Tuple) {
        auto *tuple = ::Tuple::create(2, camel::tensor::ops::resultAllocator());
        tuple->set(0, value);
        tuple->set(1, 0);
        releaseAll();
        return camel::core::rtdata::toSlot(tuple);
    }
    releaseAll();
    return value;
}

slot_t supportedOperatorsKernel(ArgsView &, ArgsView &, Context &) {
    const auto uris =
        camel::onnx::LoweringRegistry::instance().supported(camel::onnx::kDefaultOpset);
    ::Array *result = ::Array::create(camel::core::mm::autoSpace(), uris.size());
    for (size_t i = 0; i < uris.size(); ++i) {
        result->set(i, ::String::from(uris[i], camel::core::mm::autoSpace()));
    }
    return camel::core::rtdata::toSlot(result);
}

class OnnxExecutor : public Executor {
  public:
    explicit OnnxExecutor(context_ptr_t ctx)
        : Executor(
              std::move(ctx), {{"export_model", &exportKernel},
                               {"run", &runKernel},
                               {"model", &modelKernel},
                               {"save", &saveKernel},
                               {"supported_operators", &supportedOperatorsKernel}}) {}
};

} // namespace

OnnxModule::OnnxModule(context_ptr_t ctx) : BuiltinModule("onnx", ctx) {
    // No operator group: `export_model`'s signature is the declaration in `stdlib/onnx.cml`
    // (`with <out: string, dynamic_axes: int[]? = null, target: string? = null>` and two ordinary
    // parameters), and the module keeps the kernel, the executor and the purity. When the
    // declaration is compiled it replaces the group of this name, so a group here would be one
    // signature in two places (design principles 6.4).
    camel::onnx::passes::registerOnnxPasses();
}

module_ptr_t OnnxModule::create(context_ptr_t ctx) { return std::make_shared<OnnxModule>(ctx); }

bool OnnxModule::load() {
    if (loaded_) {
        return true;
    }
    ::camel::registrations::onnx::installExecutorFactories(context_);
    // The purity of every operator (design principles 3.3). `model` translates a function value and
    // answers the result as a value, so it writes nothing outside the program;
    // supported_operators only reads the lowering table compiled into the module, which is why
    // stdlib/onnx.cml declares it pure. The file-writing form is the `export_model` *pass* below,
    // whose purity is set with its traits.
    camel::core::OperatorTable::instance().declare(
        "onnx",
        {{"model", true}, {"run", false}, {"save", false}, {"supported_operators", true}});
    // `onnx::model` translates a function value and answers it as a model value: the translation
    // reads the graph it is handed, and it writes nothing outside the program. `foldable = false`
    // because the call must run where the program writes it, though running it has no effect:
    // translating a function is where the lowering table is consulted, so an operator the table
    // does not know is refused *there*, with the position of that call (design principles 3.9).
    // A pass that evaluated it ahead of time would take that diagnostic away and hand the program
    // a value computed from a function it never ran -- and, for a function that cannot be
    // translated at all, would let the refusal become an error value that quietly leaves the
    // graph (a fold of `tag_is_error` over such a value turns the branch into its error arm, and
    // an effect in the other arm, `save` writing the file, goes with it).
    camel::core::OperatorTable::instance().set(
        "onnx:model",
        {.pure = true, .readsGraphs = true, .foldable = false});
    // `onnx::save` writes the model's bytes to a file: the effect `export_model` had, without the
    // translation that made the bytes. `readsGraphs = false` because what it reads is the bytes
    // the model value already owns, not a graph: the translation happened in `onnx::model`, and
    // this entry only writes the result down.
    camel::core::OperatorTable::instance().set("onnx:save", {.pure = false, .readsGraphs = false});
    camel::core::OperatorTable::instance().declareResources(
        "onnx:save",
        camel::core::sem::externalAmbient("fs", camel::core::sem::AccessMode::ReadModifyWrite));
    // `onnx::run` computes through the ONNX runtime the model targets: it loads that library and
    // creates a session for the model's bytes, then runs the session on the arguments. Nothing in
    // the program is changed, but the runtime is a file outside it -- the library it opens, and
    // what the runtime keeps beside it -- so the resource is the file system, ambient and
    // read-modify-written, the access `onnx:save` states above: the vocabulary is the one the other
    // modules name their ambient resources with (`fs`, as `stdlib/fs.cml` declares it), and a name
    // of its own here would be a resource no `uses` clause could be written to cover.
    // The model value it is handed is not a resource: it owns its bytes. Left undeclared, every
    // operand of the call read conservatively, so a program that ran a model reached a resource no
    // clause could name (`model_mlp_run.cml`: `no clause can name what node 28 of graph 'main'
    // (onnx:run) reaches`), and the analysis could prove nothing about the call's own effect.
    camel::core::OperatorTable::instance().declareResources(
        "onnx:run",
        camel::core::sem::externalAmbient("fs", camel::core::sem::AccessMode::ReadModifyWrite));
    // The type `Model<F>` the module's values have (see model.h).
    camel::core::type::registerNativeType("onnx", "Model", camel::onnx::ModelType::get());
    // export_model translates the graph of the function value it receives: it is handed the
    // program's own graph, also on a back end that lowered loops in a private copy
    // (OperatorTraits::readsGraphs; op-semantics 11.4).
    camel::core::OperatorTable::instance().set(
        "onnx:export_model",
        {.pure = false, .readsGraphs = true});
    // What it touches: the model file it writes. `exportKernel` translates the function value it
    // is handed and then writes the result with `writeModelFile`, so the resource is the file
    // system, named the way `modules/fs` names it (`fs`, read-modify-written), and the effect is
    // outside the program, as the traits above say. The graph it translates is a value it is
    // handed, not a resource. Left undeclared, every operand read conservatively, so a body that
    // called it reached a resource no clause could name and could prove nothing about its own
    // effect.
    camel::core::OperatorTable::instance().declareResources(
        "onnx:export_model",
        camel::core::sem::externalAmbient(
            "fs", camel::core::sem::AccessMode::ReadModifyWrite));
    // Where an export would stop: an operator the ONNX backend has no lowering for.
    camel::runtime::NodeRoleRegistry::instance().add(
        {"export-capability", "export capability (no ONNX lowering)", "#cfe2f3"},
        [](const camel::runtime::NodeRoleSite &site,
           camel::graph::NodeRef ref) -> std::optional<std::string> {
            const camel::graph::GraphView &graph = site.view;
            // An operator that names one: the four kinds the view folds into `NodeKind::Oper` keep
            // their own payload today, so they answer `kNoOper` and the old reading (a stored OPER)
            // is this condition.
            if (graph.kindOf(ref) != camel::graph::NodeKind::Oper) {
                return std::nullopt;
            }
            const camel::core::OperId oper = graph.operatorOf(ref);
            if (oper == camel::core::kNoOper) {
                return std::nullopt;
            }
            const std::string uri(camel::core::OperatorTable::instance().uri(oper));
            if (camel::onnx::LoweringRegistry::instance().find(uri, camel::onnx::kDefaultOpset)) {
                return std::nullopt;
            }
            return std::format("'{}' has no ONNX lowering at opset {}", uri, camel::onnx::kDefaultOpset);
        });
    loaded_ = true;
    return true;
}

extern "C" {
Module *camel_module_create_onnx(Context *ctx) { return new OnnxModule(ctx->shared_from_this()); }
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(onnx, "onnx", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<OnnxExecutor>(ctx);
});
