#!/usr/bin/env node
/**
 * `std::cpp::module_file` writes a module a C++ host calls: its functions and, for each
 * non-generic `export func`, an outward wrapper in the standard C++ types a host has
 * (`program::host::name`), one exception for an unhandled `T!` and for a fault
 * (`program::host::FaultError`).
 *
 * The reading is end to end, on the installed `camel` and its headers and archives:
 *
 *   * `camel module_exports.cml std::cpp::module_file std::nop` prints the module's C++ (the
 *     module has no `main`, so `std::cpp` would run it as a program, as the other `std::cpp`
 *     cases note);
 *   * the generated source is compiled together with a host `main` written beside it in the
 *     scratch directory, which calls the wrappers: scalars, strings, arrays, an optional, a
 *     tuple, a struct, a successful and a failed `T!`, a fault, a callback of the host, which
 *     the module fills with its global instance of the resource-generic export, and a function
 *     value the module hands the host; the last two with arrays, optionals, tuples and structs
 *     as their results, each host callback counting its calls so that one call is one call; and
 *     a decorated export, whose graph is the zero-arg factory the decorator answered with, so
 *     the wrapper calls the factory and then the answer -- once with no callback, once with a
 *     callback of the host as an argument of the decorated function;
 *   * the host prints exactly `PASS module exports`, and every check inside it holds.
 *
 * Usage: node module_exports.mjs [--camel <path>] (`--camel` is passed by the plan; without it the
 * tree's `out/latest/bin/camel` is used).
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import url from 'node:url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

function usage(message) {
    process.stderr.write(`module_exports.mjs: ${message}\n`)
    process.exit(2)
}

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const { camel } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
if (!camel) {
    console.log('FAIL the camel executable was not given')
    process.exit(1)
}

const home = path.resolve(path.dirname(camel), '..')
const env = { ...process.env, CAMEL_HOME: home }

function fail(message) {
    console.log(`FAIL ${message}`)
    process.exit(1)
}

function compiler() {
    if (process.env.CXX && process.env.CXX.trim()) {
        return process.env.CXX.trim()
    }
    return process.platform === 'win32' ? 'clang++' : 'c++'
}

/** The archive the generated module's CAMEL_LINK manifest names: camel-kernel. */
function kernelArchive() {
    const libs = path.join(home, 'libs')
    const name = process.platform === 'win32' ? 'camel-kernel-static.lib' : 'libcamel-kernel.a'
    return path.join(libs, name)
}

/** Whether `file` is in the host's include path or under the installation's `include`. */
function headerIsInstalled(name) {
    return fs.existsSync(path.join(home, 'include', name))
}

const tmp = fs.mkdtempSync(path.join(process.env.CAMEL_TEST_TMPDIR || os.tmpdir(), 'camel-module-'))
const source = path.join(tmp, 'module_exports.cml')
const host = path.join(tmp, 'main.cpp')
const generated = path.join(tmp, 'module_exports.cpp')
const executable = path.join(tmp, `host${process.platform === 'win32' ? '.exe' : ''}`)

function run(command, args, options = {}) {
    const result = spawnSync(command, args, {
        cwd: tmp,
        encoding: 'utf8',
        env,
        maxBuffer: 64 * 1024 * 1024,
        ...options,
    })
    if (result.error && result.error.code === 'ENOENT' && options.shell !== true) {
        // `CXX` or the platform's default may be a command line with arguments or a shell
        // builtin: try it once through the shell.
        return spawnSync(command, args, {
            cwd: tmp,
            encoding: 'utf8',
            env,
            maxBuffer: 64 * 1024 * 1024,
            shell: true,
        })
    }
    return result
}

// The host's own `main`: the outward signatures it checks where a host looks at them, and one
// call through each wrapper. It includes the module generated beside it in the scratch directory
// (the test case holds the source text, so the fixture is not a translation unit of the tree).
const HOST_CPP = `// The C++ host of test/cases/tools/camel_cpp/module_exports.mjs. It is compiled together with
// the module module_exports.cml writes as module_exports.cpp, beside this file in the scratch
// directory, by std::cpp::module_file, and calls the module's outward wrappers in program::host:
// their parameters and results are the standard C++ types a host has, and a failed T! and a fault
// of the Camel code arrive as program::host::FaultError.

#include "module_exports.cpp"

#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

using namespace program::host;

namespace {

int failures = 0;

void check(bool ok, const char *what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\\n", what);
    }
}

bool located(const FaultError &error, const char *file) {
    return error.location.find(file) != std::string::npos;
}

} // namespace

// The outward signatures are the standard types, checked where the host looks at them.
static_assert(std::is_same_v<decltype(add(int64_t{1}, int64_t{2})), int64_t>);
static_assert(std::is_same_v<decltype(greet(std::string{})), std::string>);
static_assert(std::is_same_v<decltype(total(std::vector<int64_t>{})), int64_t>);
static_assert(
    std::is_same_v<
        decltype(apply_twice(std::function<int64_t(int64_t)>{}, int64_t{})),
        int64_t>);
static_assert(std::is_same_v<decltype(half(int64_t{1})), std::optional<int64_t>>);
static_assert(
    std::is_same_v<
        decltype(pair_of(int64_t{1}, std::string{})),
        std::tuple<int64_t, std::string>>);
static_assert(std::is_same_v<decltype(make_point(int64_t{1}, int64_t{2})), Point>);
static_assert(std::is_same_v<decltype(safe_div(int64_t{1}, int64_t{1})), int64_t>);
static_assert(std::is_same_v<decltype(bump(int64_t{1})), int64_t>);
static_assert(
    std::is_same_v<
        decltype(apply(std::function<int64_t(int64_t)>{}, int64_t{})),
        int64_t>);

int main() {
    check(add(2, 3) == 5, "add(2, 3) is 5");
    check(greet("camel") == "hello, camel", "greet returns a std::string");
    check(total({1, 2, 3, 4}) == 10, "total of an array");
    check(half(8) == std::optional<int64_t>(4), "an optional with a value");
    check(!half(7).has_value(), "an optional that is null");
    check(
        pair_of(7, "seven") == std::tuple<int64_t, std::string>(7, "seven"),
        "a tuple of standard types");
    check(safe_div(6, 3) == 2, "a successful T!");

    const Point point = make_point(3, 4);
    check(point.x == 3 && point.y == 4, "the fields of the outward struct");
    check(sum_point(point) == 7, "a struct passed to the module");

    // The host's own callback: the export is resource-generic (its parameter has an open
    // resource) and its wrapper calls the module's global instance.
    check(
        apply_twice([](int64_t x) { return x * 2; }, 5) == 20,
        "a callback of the host called twice");

    // A decorated export: its graph is the zero-arg factory the decorator answered with, and the
    // wrapper calls the factory for the answer and the answer with the caller's arguments (twice:
    // (3 + 1) + 1 = 5, not 4).
    check(bump(3) == 5, "a decorated export goes through its decorator");

    // A decorated export whose function takes a callback of the host: the wrapper calls the
    // decorator's answer with the callback (twice: 2 * (2 * 3) = 12, not 6).
    check(
        apply([](int64_t x) { return x * 2; }, 3) == 12,
        "a decorated export calls the callback of the host through its decorator");

    // A composite result of the host's callback: the wrapper reads the callback's one call once
    // and converts that one value, however many fields the result has.
    int ticks = 0;
    check(
        callback_array(
                [&ticks](int64_t x) {
                    ++ticks;
                    return std::vector<int64_t>{x, x + 1};
                },
                7) == 15 &&
            ticks == 1,
        "an array from the host callback: one call, one value");
    ticks = 0;
    check(
        callback_nullable(
                [&ticks](int64_t x) {
                    ++ticks;
                    return std::optional<int64_t>(x * 2);
                },
                7) == 15 &&
            ticks == 1,
        "an optional from the host callback: one call, one value");
    ticks = 0;
    check(
        callback_tuple(
                [&ticks](int64_t x) {
                    ++ticks;
                    return std::tuple<int64_t, int64_t>{x, x + 1};
                },
                7) == 15 &&
            ticks == 1,
        "a tuple from the host callback: one call, one value");
    ticks = 0;
    check(
        callback_point(
                [&ticks](int64_t x) {
                    ++ticks;
                    return Point{x, x + 3};
                },
                7) == 17 &&
            ticks == 1,
        "a struct from the host callback: one call, one value");

    // A function value the module hands the host: the wrapper of the returned value reads the
    // Camel closure's one call once and converts that one value, however many fields the result
    // has.
    ticks = 0;
    const auto arrays = closure_array(
        [&ticks](int64_t x) {
            ++ticks;
            return x + 1;
        },
        2);
    check(
        arrays(5) == std::vector<int64_t>({6, 2}) && ticks == 1,
        "an array from a returned function: one call, one value");
    ticks = 0;
    const auto nullables = closure_nullable(
        [&ticks](int64_t x) {
            ++ticks;
            return x + 1;
        },
        2);
    check(
        nullables(5) == std::optional<int64_t>(6) && ticks == 1,
        "an optional from a returned function: one call, one value");
    ticks = 0;
    const auto tuples = closure_tuple(
        [&ticks](int64_t x) {
            ++ticks;
            return x + 1;
        },
        2);
    check(
        tuples(5) == std::tuple<int64_t, int64_t>(6, 2) && ticks == 1,
        "a tuple from a returned function: one call, one value");
    ticks = 0;
    const auto points = closure_point(
        [&ticks](int64_t x) {
            ++ticks;
            return x + 1;
        },
        2);
    check(
        points(5) == Point{6, 2} && ticks == 1,
        "a struct from a returned function: one call, one value");

    // A failed T!: the payload is the result and the error is the exception.
    try {
        (void)safe_div(6, 0);
        check(false, "a failed T! threw");
    } catch (const FaultError &error) {
        check(error.name == "DivByZero", "the kind name of a failed T!");
        check(error.message == "the divisor is zero", "the message of a failed T!");
        check(located(error, "module_exports.cml:"), "the location of a failed T!");
        check(
            std::string(error.what()).find("DivByZero") != std::string::npos,
            "what() of a failed T!");
    }

    // A fault of the Camel code: the same exception.
    try {
        (void)pick({1, 2}, 5);
        check(false, "an out-of-range index threw");
    } catch (const FaultError &error) {
        check(!error.name.empty(), "the kind name of a fault");
        check(!error.message.empty(), "the message of a fault");
        check(located(error, "module_exports.cml:"), "the location of a fault");
        check(
            std::string(error.what()).find(error.name) != std::string::npos,
            "what() of a fault");
    }

    if (failures != 0) {
        return 1;
    }
    std::printf("PASS module exports\\n");
    return 0;
}
`

try {
    fs.copyFileSync(path.join(HERE, 'module_exports.cml'), source)
    fs.writeFileSync(host, HOST_CPP)

    const translate = spawnSync(camel, ['module_exports.cml', 'std::cpp::module_file', 'std::nop'], {
        cwd: tmp,
        encoding: 'utf8',
        env,
        maxBuffer: 64 * 1024 * 1024,
    })
    if (translate.status !== 0) {
        fail(
            `camel module_file exited ${translate.status}\n` +
                `      stdout: ${JSON.stringify((translate.stdout || '').slice(-1000))}\n` +
                `      stderr: ${JSON.stringify((translate.stderr || '').slice(0, 3000))}`,
        )
    }
    const moduleCpp = translate.stdout || ''
    if (!moduleCpp.includes('namespace program') || !moduleCpp.includes('namespace host')) {
        fail(
            'the generated module names no `program::host` wrappers\n' +
                `      stdout: ${JSON.stringify(moduleCpp.slice(-2000))}\n` +
                `      stderr: ${JSON.stringify((translate.stderr || '').slice(-2000))}`,
        )
    }
    fs.writeFileSync(generated, moduleCpp)

    if (!fs.existsSync(kernelArchive())) {
        fail(`the kernel archive is not installed: ${kernelArchive()}`)
    }
    if (!headerIsInstalled('camel/rt.h')) {
        fail(`the runtime headers are not installed under ${path.join(home, 'include')}`)
    }
    const args = ['-std=c++20', '-O2', '-ffp-contract=off', `-I${path.join(home, 'include')}`]
    args.push('main.cpp', '-o', executable)
    if (process.platform !== 'win32') {
        const shipped = path.join(home, 'libs', 'libstdc++.so.6')
        if (fs.existsSync(shipped)) {
            args.push(shipped, `-Wl,-rpath,${path.join(home, 'libs')}`)
        }
    }
    args.push(kernelArchive())
    if (process.platform !== 'win32') {
        args.push('-ldl', '-lpthread')
    }
    const build = run(compiler(), args)
    if (build.error || build.status !== 0) {
        // The first diagnostics say what is wrong: keep them, so the runner's output limit does
        // not cut the head of the compiler's report off.
        const report = (build.stderr || String(build.error || '')).split('\n').slice(0, 24);
        fail(
            `the C++ compiler ${compiler()} exited ${build.status}` +
                `\n      ${report.join('\n      ')}`,
        )
    }

    const ran = spawnSync(executable, [], { cwd: tmp, encoding: 'utf8', env })
    if (ran.status !== 0) {
        fail(
            `the host exited ${ran.status}\n` +
                `      stdout: ${JSON.stringify(ran.stdout)}\n` +
                `      stderr: ${JSON.stringify(ran.stderr)}`,
        )
    }
    const output = (ran.stdout || '').replace(/\r\n/g, '\n')
    if (output !== 'PASS module exports\n') {
        fail(`the host printed ${JSON.stringify(output)}, not exactly PASS module exports once`)
    }
    console.log('PASS module exports')
} finally {
    fs.rmSync(tmp, { recursive: true, force: true })
}
