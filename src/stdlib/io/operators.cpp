// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The terminal, which is what `io` is for until `Stream` exists: what it has
 * waiting to be read, the keys themselves, and raw mode. The standard streams and
 * `print`/`println`/`eprintln` are the prelude's operators, not this module's.
 */

#include "operators.h"
#include "camel/core/context/context_fwd.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator.h"
#include "camel/core/rtdata/bytes.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/utils/console.h"
#include "camel/utils/utf8.h"

#include <format>
#include <iostream>
#include <string>
#include <unordered_map>

#ifdef _WIN32
#include <conio.h>
#include <windows.h>
#else
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace mm = camel::core::mm;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::rtdata;
using namespace camel::core::type;

#ifdef _WIN32
namespace Terminal {
static DWORD originalMode  = 0;
static HANDLE hStdin       = GetStdHandle(STD_INPUT_HANDLE);
static bool rawModeEnabled = false;
bool setRawMode(bool enable) {
    if (enable && !rawModeEnabled) {
        if (!GetConsoleMode(hStdin, &originalMode))
            return false;
        DWORD rawMode = originalMode;
        rawMode &= ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT);
        rawMode |= ENABLE_PROCESSED_INPUT;
        if (!SetConsoleMode(hStdin, rawMode))
            return false;
        rawModeEnabled = true;
    } else if (!enable && rawModeEnabled) {
        SetConsoleMode(hStdin, originalMode);
        rawModeEnabled = false;
    }
    return true;
}
bool isTerminal() {
    DWORD mode;
    return GetConsoleMode(hStdin, &mode) != 0;
}
// What standard input has waiting to be read, and it is two questions, not one: `_kbhit` asks the
// console for a key and answers nothing at all when standard input is not a console -- it reads 0
// on a pipe, which is what every program a plan runs and every `spawnSync(..., { input })` child
// gets, and it reads 0 on a redirected file too. Asking it alone made a piped program see no input
// on this platform, where the POSIX side's `select` answers for a terminal, a pipe and a file alike
// (design principles 14.5: the same program says the same thing on every platform). So the console
// keeps `_kbhit`, a pipe is peeked without consuming a byte, and a file is read while its pointer
// is short of its end. Nothing waiting is "no input", whether the end of the pipe has come or the
// writer has not written yet.
//
// The three answers of standard input that is none of these, measured on Windows with a pipe, a
// file, the `NUL` device and a closed handle: `NUL` fails the peek (`ERROR_INVALID_FUNCTION`) and
// answers the size question with an empty file, so it reads as nothing waiting and its `ReadFile`
// returns 0 bytes; a closed handle fails both questions (`ERROR_INVALID_HANDLE`) and reads as
// nothing waiting too; and a console is asked `_kbhit` before anything else -- a key put into the
// console's input buffer answers `true` there and comes off `_getch`, so the console path is not
// the fallback of a pipe question, it is the first question on a console.
bool hasInput() {
    if (isTerminal()) {
        return _kbhit() != 0;
    }
    DWORD available = 0;
    if (PeekNamedPipe(hStdin, nullptr, 0, nullptr, &available, nullptr)) {
        return available > 0;
    }
    LARGE_INTEGER size{};
    LARGE_INTEGER position{};
    if (GetFileSizeEx(hStdin, &size) &&
        SetFilePointerEx(hStdin, LARGE_INTEGER{}, &position, FILE_CURRENT)) {
        return position.QuadPart < size.QuadPart;
    }
    return false;
}
/// One byte of standard input: a key on a console, `ReadFile` on anything else. False is the end.
bool readByte(char &out) {
    if (isTerminal()) {
        out = static_cast<char>(_getch());
        return true;
    }
    DWORD read = 0;
    if (!ReadFile(hStdin, &out, 1, &read, nullptr) || read != 1) {
        return false;
    }
    return true;
}
// `maxChars` counts characters (code points), and a character is read whole.
std::string readInput(int maxChars = -1) {
    std::string result;
    int chars = 0;
    while (hasInput() && (maxChars < 0 || chars < maxChars)) {
        char ch = 0;
        if (!readByte(ch))
            break;
        result += ch;
        size_t more = camel::utf8::sequenceLength(static_cast<unsigned char>(ch)) - 1;
        while (more-- > 0 && hasInput()) {
            char next = 0;
            if (!readByte(next))
                break;
            result += next;
        }
        ++chars;
    }
    return result;
}
void clearInputBuffer() {
    char ch = 0;
    while (hasInput() && readByte(ch)) {
    }
}
} // namespace Terminal
#else
namespace Terminal {
static struct termios originalTermios;
static bool rawModeEnabled = false;
bool setRawMode(bool enable) {
    if (enable && !rawModeEnabled) {
        if (!isatty(STDIN_FILENO))
            return false;
        if (tcgetattr(STDIN_FILENO, &originalTermios) == -1)
            return false;
        struct termios raw = originalTermios;
        raw.c_lflag &= ~(ECHO | ICANON);
        raw.c_cc[VMIN]  = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == -1)
            return false;
        rawModeEnabled = true;
    } else if (!enable && rawModeEnabled) {
        tcsetattr(STDIN_FILENO, TCSANOW, &originalTermios);
        rawModeEnabled = false;
    }
    return true;
}
bool isTerminal() { return isatty(STDIN_FILENO) != 0; }
bool hasInput() {
    fd_set fds;
    struct timeval tv = {0, 0};
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    return select(STDIN_FILENO + 1, &fds, nullptr, nullptr, &tv) > 0;
}
std::string readInput(int maxChars = -1) {
    std::string result;
    char ch;
    int chars = 0;
    while (hasInput() && (maxChars < 0 || chars < maxChars)) {
        if (read(STDIN_FILENO, &ch, 1) <= 0)
            break;
        result += ch;
        size_t more = camel::utf8::sequenceLength(static_cast<unsigned char>(ch)) - 1;
        while (more-- > 0 && read(STDIN_FILENO, &ch, 1) > 0)
            result += ch;
        ++chars;
    }
    return result;
}
void clearInputBuffer() {
    char ch;
    while (hasInput())
        read(STDIN_FILENO, &ch, 1);
}
} // namespace Terminal
#endif

std::unordered_map<std::string, operator_t> getIOOpsMap() {
    return {
        {"set_terminal_raw_mode", __io_set_terminal_raw_mode__},
        {"has_input", __io_has_input__},
        {"get_chars", __io_get_chars__},
        {"clear_input_buffer", __io_clear_input_buffer__},
        {"input", __io_input__},
    };
}

slot_t __io_set_terminal_raw_mode__(ArgsView &with, ArgsView &norm, Context &ctx) {
    static const TupleType *resultType = TupleType::fallible(Type::Void());
    Bool enable = norm.get<Bool>(0);
    if (!Terminal::setRawMode(enable)) {
        // Only turning raw mode on can fail: off is always a success.
        return makeErrorAt(
            std::source_location::current(),
            Terminal::isTerminal() ? "IOError" : "NotATerminal",
            Terminal::isTerminal() ? "the terminal refused raw mode"
                                   : "standard input is not a terminal",
            "<io::set_terminal_raw_mode>");
    }
    return makeOkAt(std::source_location::current(), NullSlot, resultType);
}

// Writes the prompt, flushes standard output, then reads one line of standard input, without its
// line end. The console is one resource with three channels (design principles 3.3): a read of
// standard input comes after what was written to standard output is out, so the person at the
// terminal has already seen the prompt.
slot_t __io_input__(ArgsView &with, ArgsView &norm, Context &) {
    camel::utils::writeStdout(norm.get<String *>(0)->view(), true);
    std::string line;
    std::getline(std::cin, line);
    return toSlot(
        camel::core::rtdata::checkedString(line, camel::rt::detail::valueAllocator(), "input"));
}

slot_t __io_has_input__(ArgsView &with, ArgsView &norm, Context &) {
    camel::utils::flushStdout();
    return toSlot(Terminal::hasInput());
}

slot_t __io_get_chars__(ArgsView &with, ArgsView &norm, Context &) {
    Int64 maxChars = norm.get<Int64>(0);
    if (maxChars < 0) {
        throwRuntimeFault(
            RuntimeDiag::InvalidArgument,
            "io.get_chars",
            std::format("the number of characters is {}; it must not be negative", maxChars));
    }
    return toSlot(checkedString(
        Terminal::readInput(static_cast<int>(maxChars)),
        camel::rt::detail::valueAllocator(),
        "io.get_chars"));
}

slot_t __io_clear_input_buffer__(ArgsView &with, ArgsView &norm, Context &) {
    Terminal::clearInputBuffer();
    return NullSlot;
}