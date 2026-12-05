// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <string>
#include <vector>

namespace opencmlrc {

/**
 * Resolve the pass list a run starts with, from `.opencmlrc`.
 *
 * The file is found from the entry file's directory upward (the nearest one; `cwd` is used only
 * when there is no entry file), and it holds exactly two settings: `passes.default`, the pipeline a
 * command line that writes no pass runs, and `passes.run`, the scheduling pass `std::run` stands
 * for. A command line that writes a pass is the pipeline as written -- there is no prefix or suffix
 * to prepend, and no fallback list: a graph that is not empty when the list is done goes to
 * `std::run`.
 *
 * A file that is wrong (unreadable, not JSON, an unknown key, a value of the wrong type) is
 * reported on standard error with its path, line and column, and this function returns false: the
 * caller refuses the run before anything executes.
 *
 * On success `outPassList` is the effective list and `*outRunTarget` is `passes.run` -- left empty
 * when the file names none, which keeps the kernel's default. On failure neither is written.
 */
bool resolvePassListWithRc(
    const std::string &entryDir, const std::string &cwd,
    const std::vector<std::string> &cliPassList, std::vector<std::string> &outPassList,
    std::string *outRunTarget = nullptr);

} // namespace opencmlrc