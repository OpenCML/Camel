// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The text of values, printing and `format` for the heap values of the programs std::cpp writes.
 * The scalar rules and the scalar formatter are the kernel's (camel/rt/format.h); this header
 * keeps the standard library's value and container text until those values move into the kernel.
 */

#pragma once

#include "camel/rt/core.h"
#include "camel/rt/format.h"
#include "camel/standalone/array.h"
#include "camel/standalone/bytes.h"
#include "camel/standalone/fn.h"
#include "camel/standalone/opt.h"
#include "camel/standalone/str.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace camel::standalone {

using namespace camel::rt;

using camel::rt::appendText;

inline void appendText(std::string &out, const Str &v) { out += v.view(); }
inline void appendText(std::string &out, const Unit &) { out += "null"; }
/// One dimension of a value that has a shape: the elements from `offset`, then, for a deeper
/// dimension, one bracket group per extent. The rows are what the interpreter prints for a value of
/// several dimensions (`[[1.0, 2.0], [3.0, 4.0]]`), and the flat block underneath is the same run.
template <typename T>
void appendShapedText(std::string &out, const Array<T> &xs, std::size_t offset, std::size_t from) {
    const std::size_t extent = xs.extent(from);
    out += '[';
    if (from + 1 >= xs.rank()) {
        for (std::size_t i = 0; i < extent; ++i) {
            if (i > 0) {
                out += ", ";
            }
            appendText(out, xs[offset + i]);
        }
    } else {
        std::size_t inner = 1;
        for (std::size_t i = from + 1; i < xs.rank(); ++i) {
            inner *= xs.extent(i);
        }
        for (std::size_t i = 0; i < extent; ++i) {
            if (i > 0) {
                out += ", ";
            }
            appendShapedText(out, xs, offset + i * inner, from + 1);
        }
    }
    out += ']';
}

/// `Bytes[00 01 ff]`: a `Bytes` has a representation of its own and prints as the interpreter's
/// `Bytes` does (`camel::core::rtdata::BytesObject::print`), the bytes' own hex in order, `Bytes[`
/// and `]` around them. A `u8[]` is a numeric array, not a `Bytes`, and prints by the array rule
/// below: `[0, 1, 255]`.
inline void appendText(std::string &out, const Bytes &xs) {
    constexpr char hex[] = "0123456789abcdef";
    out += "Bytes[";
    for (std::size_t i = 0; i < xs.size(); ++i) {
        if (i > 0) {
            out += ' ';
        }
        const uint8_t byte = xs[i];
        out += hex[byte >> 4];
        out += hex[byte & 15];
    }
    out += ']';
}

/// `[a, b, c]`, and `[[1.0, 2.0], [3.0, 4.0]]` for a value that states a shape of several
/// dimensions. A value whose shape is the zero-dimensional one is the element itself, so it prints
/// as that element: `1.5`, not `[1.5]` (design principles 7.4, the interpreter's text).
///
/// A value of no rank *is* the element (design principles 7.4): the brackets are the shape's, and a
/// position of type `f32[..]` holds such a value, so `println` of it writes the element and not an
/// array of one. A value that carries a shape of one dimension is written as the whole literal --
/// the bracket is the difference between an element and an array of one, and a reader who cannot
/// see it cannot tell the two apart. The rank is the whole test: a value is grown into one
/// dimension by `push` (array.h) and made of no rank by `Array::element`, so nothing here counts
/// elements.
template <typename T> void appendText(std::string &out, const Array<T> &xs) {
    if (xs.isElement()) {
        appendText(out, xs[0]);
        return;
    }
    if (xs.rank() >= 2) {
        appendShapedText(out, xs, 0, 0);
        return;
    }
    out += '[';
    for (std::size_t i = 0; i < xs.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        appendText(out, xs[i]);
    }
    out += ']';
}

/// The payload, or `null`.
template <typename T> void appendText(std::string &out, const Opt<T> &v) {
    if (v.hasValue()) {
        appendText(out, v.value());
    } else {
        out += "null";
    }
}

/// The payload, or `error Kind: message` (camel/core/rtdata/tagged.cpp, printTaggedSlots).
template <typename T> void appendText(std::string &out, const Fallible<T> &v) {
    if (v.failed()) {
        out += "error ";
        out += v.error().kind.view();
        out += ": ";
        out += v.error().message.view();
    } else {
        appendText(out, v.value());
    }
}

/// The error structure as a struct: `{ kind: K, message: M, location: L }`.
inline void appendText(std::string &out, const Error &e) {
    out += "{ kind: ";
    out += e.kind.view();
    out += ", message: ";
    out += e.message.view();
    out += ", location: ";
    out += e.location.view();
    out += " }";
}

/// A function value as the runtime writes it: its signature, which the emitter bakes into
/// `Fn::text` -- the same text the interpreter writes for the value (`printScalar`,
/// `rtdata/print.cpp`). The identity text `Function(graph=..., tupleSlots=...)` names the node in
/// the graph view, and what a generated program prints is the value, not the node.
template <typename S> void appendText(std::string &out, const Fn<S> &f) { out += f.text(); }

/// `string(x)` (std:op/itos, std:op/ltos, std:op/ftos, std:op/dtos, std:op/atos): the text of `x`.
template <typename T> Str toText(const T &value) {
    std::string out;
    appendText(out, value);
    return Str(out);
}
// ---- println and print (std:io/println, std:io/print) ----

namespace detail {

template <typename... Args> std::string joined(const Args &...args) {
    std::string out;
    bool first = true;
    (
        [&] {
            if (!first) {
                out += ' ';
            }
            first = false;
            appendText(out, args);
        }(),
        ...);
    return out;
}

} // namespace detail

/// `println(a, b, ...)`: the texts separated by blanks, then a line break. Gives nothing back:
/// the declaration is `=> void` (prelude.cml), because the write is the program's output and not a
/// value (design principles 3.1).
template <typename First, typename... Rest> void println(const First &first, const Rest &...rest) {
    write(detail::joined(first, rest...) + "\n");
}
inline void println() { write("\n"); }

/// `print(a, b, ...)`: as println without the line break.
template <typename First, typename... Rest> void print(const First &first, const Rest &...rest) {
    write(detail::joined(first, rest...));
}
inline void print() {}

// The language's signature, not this header's own: `print` and `println` are `=> void`
// (prelude.cml), so what they give back is `void` here too. The four assertions are the pin -- a
// helper that started handing its first argument on again would stop the C++ compiler instead of
// quietly becoming a second signature nobody read.
static_assert(std::is_void_v<decltype(print(1))>);
static_assert(std::is_void_v<decltype(print())>);
static_assert(std::is_void_v<decltype(println(1))>);
static_assert(std::is_void_v<decltype(println())>);

} // namespace camel::standalone

namespace camel::rt::detail {

using namespace camel::standalone;

/// Whether one specification acts on each element of a `T` on its own, as the interpreter
/// decides it (`isNumericElementType` in src/kernel/builtin/operators/str.cpp): the numbers. An
/// array of arrays is not one of them -- its element is an array, and the specification lays out
/// the whole text, exactly as `string[]` does.
template <typename T> struct SpecPerElement : std::false_type {};
template <> struct SpecPerElement<int32_t> : std::true_type {};
template <> struct SpecPerElement<int64_t> : std::true_type {};
template <> struct SpecPerElement<float> : std::true_type {};
template <> struct SpecPerElement<double> : std::true_type {};
template <HalfValue Half> struct SpecPerElement<Half> : std::true_type {};

/// The text of a numeric array with `spec` applied to each element -- `'{:.4f}'->format<xs>` is
/// `[0.7692, 0.7808]`: the specification acts on every element on its own, while the brackets
/// and the `, ` between elements are the array's own form (design principles 8.7).
///
/// A value of no rank has no bracket to write (5.4): it *is* the element, so the specification acts
/// on that element and the text is the element's -- `'{:>6}'->format<z.v>` of a `f32[..]` field is
/// `   1.5`, which is the interpreter's reading. A value of one dimension keeps its brackets even
/// when it holds one element: `[[   1.5]]` is an array of one, and the spec path is where the two
/// readings would otherwise be told apart by nothing.
template <typename T>
void appendArrayUnder(std::string &out, const Array<T> &xs, std::string_view spec) {
    if (xs.isElement()) {
        out += formatOne(formatArg(xs[0]), spec, true);
        return;
    }
    out += '[';
    for (std::size_t i = 0; i < xs.size(); ++i) {
        if (i > 0) {
            out += ", ";
        }
        out += formatOne(formatArg(xs[i]), spec, true);
    }
    out += ']';
}

/// `formatArg` for an array: the value's own text, and -- when its element is a number -- the
/// text the specification writes element by element.
template <typename T> FormatArg formatArg(const Array<T> &xs) {
    FormatArg arg{FormatArg::Kind::Array, 0, 0, 0, {}};
    appendText(arg.text, xs);
    if constexpr (SpecPerElement<T>::value) {
        arg.underSpec = [xs](std::string_view spec) {
            std::string out;
            appendArrayUnder(out, xs, spec);
            return out;
        };
    }
    return arg;
}

/// `formatArg` for a `Bytes`: its own text (`Bytes[...]`), never the per-element path of a
/// numeric array.
inline FormatArg formatArg(const Bytes &bytes) {
    FormatArg arg{FormatArg::Kind::Array, 0, 0, 0, {}};
    appendText(arg.text, bytes);
    return arg;
}

} // namespace camel::rt::detail

namespace camel::standalone {

namespace detail {

template <typename... Args>
std::string formatted(const Str &pattern, const Site &site, const Args &...args) {
    try {
        return camel::rt::detail::vformat(
            pattern.view(),
            std::vector<camel::rt::detail::FormatArg>{camel::rt::detail::formatArg(args)...});
    } catch (const camel::rt::detail::FormatError &e) {
        fault(site, {pattern.str(), e.what});
    }
}

} // namespace detail

/// `pattern->format<a, b, ...>` (std:str/format).
template <typename... Args> Str format(const Str &pattern, const Site &site, const Args &...args) {
    return Str(detail::formatted(pattern, site, args...));
}

/// `println<pattern>(a, b, ...)`: the formatted text and a line break. Gives nothing back, as
/// `println` does.
template <typename First, typename... Rest>
void printlnFormatted(
    const Str &pattern, const Site &site, const First &first, const Rest &...rest) {
    write(detail::formatted(pattern, site, first, rest...) + "\n");
}
inline void printlnFormatted(const Str &pattern, const Site &site) {
    write(detail::formatted(pattern, site) + "\n");
}

/// `print<pattern>(a, b, ...)`: the formatted text, without a line break.
template <typename First, typename... Rest>
void printFormatted(const Str &pattern, const Site &site, const First &first, const Rest &...rest) {
    write(detail::formatted(pattern, site, first, rest...));
}
inline void printFormatted(const Str &pattern, const Site &site) {
    write(detail::formatted(pattern, site));
}

static_assert(std::is_void_v<decltype(printlnFormatted(
                  std::declval<const Str &>(), std::declval<const Site &>(), 1))>);
static_assert(std::is_void_v<decltype(printFormatted(
                  std::declval<const Str &>(), std::declval<const Site &>(), 1))>);

// ---- debug::print (debug:print) ----

/// `debug::print(x)`: the observation of a value on its way through a pipeline. It writes what
/// `print` writes -- the arguments' own text -- to the standard error after the place the call was
/// written, and gives its first argument back, so the observation can stand in a chain
/// (`x->debug::print->f`) and in a pure function without changing the function's type (design
/// principles 3.1). The place is the last ordinary argument: the compiler fills it with the
/// position of the call (debug.cml, CallSpec::callSiteAtArity), the write goes to the standard
/// error and not the console, and both are what src/kernel/builtin/operators/io.cpp does for the
/// operator.
template <typename First, typename... Rest>
First debugPrint(const Str &place, const First &first, const Rest &...rest) {
    std::string line = "[" + place.str() + "] ";
    line += detail::joined(first, rest...);
    line += '\n';
    writeErr(line);
    return first;
}

/// `debug::print<pattern>(a, b, ...)`: the formatted text, then the same. A value the pattern
/// cannot render writes one explanatory debug line and still returns the original value; no fault
/// enters the program (design principles 3.1; docs/design/evaluation/resources.cn.md 3).
template <typename First, typename... Rest>
First debugPrintFormatted(
    const Str &place, const Str &pattern, const First &first, const Rest &...rest) {
    const std::string where = "[" + place.str() + "] ";
    std::string text;
    bool rendered = true;
    try {
        text = camel::rt::detail::vformat(
            pattern.view(),
            std::vector<camel::rt::detail::FormatArg>{
                camel::rt::detail::formatArg(first),
                camel::rt::detail::formatArg(rest)...});
    } catch (const camel::rt::detail::FormatError &e) {
        text     = "<cannot format: " + std::string(e.what) + ">";
        rendered = false;
    }
    // A successful observation always names its place, even an empty one (`[] value`), as
    // `debugPrint` and the kernel do. A value the pattern cannot render has no place to name when
    // the place is empty: the explanatory line is then written without a prefix.
    const std::string prefix = rendered || !place.str().empty() ? where : std::string();
    writeErr(prefix + text + "\n");
    return first;
}

} // namespace camel::standalone
