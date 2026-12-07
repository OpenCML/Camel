// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/utils/utf8.h"

#include <cstdlib>
#include <optional>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

/*
 * The process environment, at the one place where it is read and written.
 *
 * Names and values are UTF-8, like every Camel string (design principles 11.1). On Windows the
 * environment is UTF-16: reading it through the narrow C runtime decodes it in the process code
 * page, so a value or a `PATH` entry that page cannot express (a user name in Chinese, an emoji
 * in a directory name) came back as bytes that are not UTF-8 at all. The wide interface returns
 * the text exactly; `getEnv` converts it once, here.
 */

/// The value of a variable, or nullopt when it is not set. A variable set to the empty text gives
/// the empty text: the two are different answers.
inline std::optional<std::string> getEnvIfSet(const std::string &key) {
#ifdef _WIN32
    const std::wstring name = camel::utf8::toWide(key);
    std::wstring value(64, L'\0');
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        const DWORD written =
            GetEnvironmentVariableW(name.c_str(), value.data(), static_cast<DWORD>(value.size()));
        if (written == 0) {
            if (GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
                return std::nullopt;
            }
            return std::string();
        }
        if (written < value.size()) {
            value.resize(written);
            return camel::utf8::fromWide(value);
        }
        // The value grew between the two calls; `written` is the size needed with the terminator.
        value.resize(written);
    }
#else
    const char *val = std::getenv(key.c_str());
    return val ? std::optional<std::string>(val) : std::nullopt;
#endif
}

inline std::string getEnv(const std::string &key, const std::string &defaultVal = "") {
    return getEnvIfSet(key).value_or(defaultVal);
}

/// The Python environment this process is in, when one is named. A virtual environment and a conda
/// environment are each named by a variable, and the order one is chosen in is the fallback order
/// the packaging document gives for them: the `virtualenv`'s, then conda's. The variable names are
/// written here once, so the places that ask which environment is active and the places that read
/// that environment's packages cannot answer with two different environments.
struct ActivePythonEnvironment {
    std::string path;
    /// True when the environment came from conda, which keeps its interpreter in another directory
    /// than a `virtualenv` does.
    bool conda = false;
};

inline std::optional<ActivePythonEnvironment> activePythonEnvironment() {
    if (const std::optional<std::string> venv = getEnvIfSet("VIRTUAL_ENV");
        venv && !venv->empty()) {
        return ActivePythonEnvironment{*venv, false};
    }
    if (const std::optional<std::string> conda = getEnvIfSet("CONDA_PREFIX");
        conda && !conda->empty()) {
        return ActivePythonEnvironment{*conda, true};
    }
    return std::nullopt;
}

inline void setEnv(const std::string &key, const std::string &value) {
#ifdef _WIN32
    const std::wstring name = camel::utf8::toWide(key);
    const std::wstring text = camel::utf8::toWide(value);
    SetEnvironmentVariableW(name.c_str(), text.c_str());
    // The process environment block is what a child process inherits (set just above); the C
    // runtime keeps its own copy, which is what Python reads (`_wgetenv` for PYTHONHOME and
    // PYTHONPATH). Both are updated so that the two agree.
    _wputenv_s(name.c_str(), text.c_str());
#else
    setenv(key.c_str(), value.c_str(), 1);
#endif
}

inline void unsetEnv(const std::string &key) {
#ifdef _WIN32
    const std::wstring name = camel::utf8::toWide(key);
    SetEnvironmentVariableW(name.c_str(), nullptr);
    _wputenv_s(name.c_str(), L"");
#else
    unsetenv(key.c_str());
#endif
}

class ScopedEnvVar {
  public:
    ScopedEnvVar(const std::string &key, std::optional<std::string> value)
        : key_(key), existed_(!getEnv(key).empty()), oldValue_(getEnv(key)) {
        if (value.has_value()) {
            setEnv(key_, value.value());
        } else {
            unsetEnv(key_);
        }
    }

    ~ScopedEnvVar() {
        if (existed_) {
            setEnv(key_, oldValue_);
        } else {
            unsetEnv(key_);
        }
    }

    ScopedEnvVar(const ScopedEnvVar &)            = delete;
    ScopedEnvVar &operator=(const ScopedEnvVar &) = delete;

  private:
    std::string key_;
    bool existed_;
    std::string oldValue_;
};
