// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/error/diagnostics.h"
#include "camel/core/source/ids.h"

#include <optional>
#include <string>
#include <unordered_map>

namespace camel::compile::typecheck {

/// What the checker has already reported for a capture, so the graph builder's capture rule
/// can attach the builder's own location and keep one diagnostic per capture. The checker
/// reports a capture at the parameter declaration or closure write point; the builder reaches
/// the same capture from the captured value or the write, which is a different place when the
/// captured value is a parameter. Entries name the diagnostic container and its stored index;
/// a builder that finds an entry adds its point as a related location and reports nothing.
class CaptureCoverage {
  public:
    struct Entry {
        camel::core::error::diagnostics_ptr_t sink;
        std::size_t index                     = 0;
        camel::source::origin_id_t mainOrigin = camel::source::kInvalidOriginId;
        std::string name;
        std::string type;
        bool relatedAdded = false;
    };

    void registerStream(
        camel::source::origin_id_t mainOrigin, const std::string &name, const std::string &type,
        const camel::core::error::diagnostics_ptr_t &sink, std::size_t index) {
        const Key key = streamKey(mainOrigin, type);
        entries_[key] = Entry{sink, index, mainOrigin, name, type, false};
    }

    void registerWrite(
        camel::source::origin_id_t at, const std::string &name,
        const camel::core::error::diagnostics_ptr_t &sink, std::size_t index) {
        const Key key = writeKey(at);
        entries_[key] = Entry{sink, index, at, name, std::string{}, false};
    }

    const Entry *findStream(camel::source::origin_id_t mainOrigin, const std::string &type) const {
        const auto found = entries_.find(streamKey(mainOrigin, type));
        return found == entries_.end() ? nullptr : &found->second;
    }

    const Entry *findWrite(camel::source::origin_id_t at) const {
        const auto found = entries_.find(writeKey(at));
        return found == entries_.end() ? nullptr : &found->second;
    }

    /// Finds a stream capture by name and type when the builder cannot state the checker's
    /// declaration origin. Returns a value only when exactly one registered capture matches.
    const Entry *findStreamByName(const std::string &name, const std::string &type) const {
        const Entry *found = nullptr;
        for (const auto &[key, entry] : entries_) {
            if (!key.starts_with("S:") || entry.name != name || entry.type != type) {
                continue;
            }
            if (found != nullptr) {
                return nullptr;
            }
            found = &entry;
        }
        return found;
    }

  private:
    using Key = std::string;

    static Key streamKey(camel::source::origin_id_t origin, const std::string &type) {
        return "S:" + std::to_string(origin) + ":" + type;
    }
    static Key writeKey(camel::source::origin_id_t at) { return "W:" + std::to_string(at); }

    std::unordered_map<Key, Entry> entries_;
};

} // namespace camel::compile::typecheck