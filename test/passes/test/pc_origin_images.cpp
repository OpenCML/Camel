// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The witness of a graph's instruction origins as the code images that hold them come and go.
 *
 * `test::pc_origin_images` owns a debug map of its own and drives it the way the fast VM does: it
 * opens an image, publishes the rows of a graph's bytecode range in it, releases a range when the
 * version that was given it is freed, releases an image when its bytecode is replaced, and asks
 * what a pc answers. The readings are the four things the map owes:
 *
 *   - A graph's rows belong to the image they were published in. The first image is released,
 *     its rows are gone whole, and the second image lays the graph at the same range with a
 *     version that has no row for some of its instructions: those pcs answer "none" -- not the
 *     origin the released image left there. A publish or release that names a released image
 *     changes nothing: an image id is handed out once.
 *   - The image is settled before the row. When two open images hold the same pc of a graph, the
 *     newest one owns it; a pc it has no row for answers "none" even while the older image has a
 *     row at that pc. Giving a range back makes the older image the holder of a pc it still holds.
 *   - A version whose compile gave no instruction an origin still registers its range, so the rows
 *     a version that stood at the range before left cannot answer through it, and the rows the
 *     range holds are the version's own.
 *   - A long run of compiles and frees holds the rows of the code that is still live and no more:
 *     the count of rows does not climb with the number of compiles.
 *
 * The last reading is the fast VM's own path: the pass invokes the case's `main` graph through
 * `invoke`, the version's entries are retired so each lease releases its range and rows, a pc
 * that answered an origin answers "none", the next `invoke` compiles the graph into the freed
 * range and the rows come back with the count unchanged.
 */

#include "camel/passes/test/pc_origin_images.h"

#include "camel/core/context/context.h"
#include "camel/core/graph_id.h"
#include "camel/core/source/manager.h"
#include "camel/execute/pass/registration.h"
#include "camel/runtime/env_table.h"
#include "camel/runtime/program.h"
#include "camel/runtime/reachable.h"

#include "fvm/fastvm.h"
#include "fvm/version_state.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <memory>
#include <ostream>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace {

constexpr const char *kTag = "[PC_ORIGIN] ";

void say(std::ostream &os, std::string_view line) { os << kTag << line << "\n"; }

/// Three origins of the test's own: there are no sources behind them, they only have to differ.
constexpr camel::source::origin_id_t kAlpha = 910001;
constexpr camel::source::origin_id_t kBeta  = 910002;
constexpr camel::source::origin_id_t kGamma = 910003;
constexpr camel::source::origin_id_t kBeta2 = 910012;

/// A graph id for the test's own readings: the map is only asked about graphs the test names.
constexpr camel::runtime::GraphId graphOf(std::uint32_t value) {
    return static_cast<camel::runtime::GraphId>(value);
}

constexpr camel::runtime::GraphId kGraph      = graphOf(7);
constexpr camel::runtime::GraphId kOtherGraph = graphOf(9);

/// The origin a pc answers, as the lines print it: the number the map holds, and 0 for "none".
unsigned long long
originAt(const camel::source::DebugMap &map, camel::runtime::GraphId graph, std::size_t pc) {
    const camel::source::origin_id_t origin = map.pcOrigin(graph, pc);
    return origin == camel::source::kInvalidOriginId ? 0ULL
                                                     : static_cast<unsigned long long>(origin);
}

/// Publishes the rows the caller lists as the rows of `graph`'s range `[start, start + length)` in
/// `image`; an empty list publishes a range with no rows.
void publish(
    camel::source::DebugMap &map, camel::source::code_image_id_t image,
    camel::runtime::GraphId graph, std::size_t start, std::size_t length,
    std::initializer_list<std::pair<std::size_t, camel::source::origin_id_t>> rows) {
    std::unordered_map<std::size_t, camel::source::origin_id_t> origins;
    for (const auto &[pc, origin] : rows) {
        origins.emplace(pc, origin);
    }
    map.setPcOrigins(image, graph, start, length, std::move(origins));
}

} // namespace

const Function *
PcOriginImagesTestPass::apply(const camel::runtime::Program *program, std::ostream &os) {
    if (reported_) {
        return passResultFunction(program);
    }
    reported_ = true;

    // One graph compiled twice: the first image is released and the second image lays the graph at
    // the same range with a version that has no row for the first and third instructions. The
    // released image's rows are gone whole, a publish or release naming it writes and drops
    // nothing, and the no-row pcs of the new range answer "none".
    {
        camel::source::DebugMap map;
        const camel::source::code_image_id_t firstImage = map.openCodeImage();
        publish(map, firstImage, kGraph, 100, 8, {{100, kAlpha}, {101, kBeta}, {102, kGamma}});
        const std::size_t firstRows = map.pcOriginRowCount();
        say(os,
            std::format(
                "twice image_a_100={} image_a_101={} image_a_102={} image_a_103={} "
                "image_a_rows={}",
                originAt(map, kGraph, 100),
                originAt(map, kGraph, 101),
                originAt(map, kGraph, 102),
                originAt(map, kGraph, 103),
                firstRows));
        const camel::source::code_image_id_t secondImage = map.openCodeImage();
        const bool distinctImages                        = secondImage != firstImage;
        map.releaseCodeImage(firstImage);
        const std::size_t releasedRows = map.pcOriginRowCount();
        // A late publish into the released image, and a late release of its range: an id is never
        // handed to another image, so neither reaches the image that holds the id now.
        publish(map, firstImage, kGraph, 100, 8, {{100, kAlpha}});
        const std::size_t stalePublishRows = map.pcOriginRowCount();
        map.releasePcOrigins(firstImage, kGraph, 100);
        const std::size_t staleReleaseRows = map.pcOriginRowCount();
        say(os,
            std::format(
                "twice released_rows={} stale_publish_rows={} stale_release_rows={} distinct={}",
                releasedRows,
                stalePublishRows,
                staleReleaseRows,
                distinctImages ? 1 : 0));
        if (!distinctImages) {
            say(os, "MISSING: two code images were known by one id.");
            return passResultFunction(program);
        }
        publish(map, secondImage, kGraph, 100, 8, {{101, kBeta}});
        say(os,
            std::format(
                "twice new_100={} new_101={} new_102={} new_103={} new_150={} rows={}",
                originAt(map, kGraph, 100),
                originAt(map, kGraph, 101),
                originAt(map, kGraph, 102),
                originAt(map, kGraph, 103),
                originAt(map, kGraph, 150),
                map.pcOriginRowCount()));
    }

    // Two open images hold the same graph at the same range; the newer one has no row at the first
    // pc. The newest image owns the pc, so its rows alone answer: "none", not the older image's
    // row. Giving the newer image's range back leaves the older image the holder of the pc.
    {
        camel::source::DebugMap map;
        const camel::source::code_image_id_t olderImage = map.openCodeImage();
        publish(map, olderImage, kGraph, 200, 6, {{200, kAlpha}, {201, kBeta}});
        const camel::source::code_image_id_t newerImage = map.openCodeImage();
        publish(map, newerImage, kGraph, 200, 6, {{201, kGamma}});
        say(os,
            std::format(
                "newest image_200={} image_201={} image_203={} rows={}",
                originAt(map, kGraph, 200),
                originAt(map, kGraph, 201),
                originAt(map, kGraph, 203),
                map.pcOriginRowCount()));
        map.releasePcOrigins(newerImage, kGraph, 200);
        const unsigned long long rangeReleased200 = originAt(map, kGraph, 200);
        const std::size_t rangeReleasedRows       = map.pcOriginRowCount();
        map.releaseCodeImage(olderImage);
        say(os,
            std::format(
                "newest range_released_200={} range_released_rows={} image_released_200={} "
                "image_released_rows={}",
                rangeReleased200,
                rangeReleasedRows,
                originAt(map, kGraph, 200),
                map.pcOriginRowCount()));
    }

    // One image, one graph: a version's range is given back and a later version is laid at the
    // same range. The version with no origin in it registers the range all the same, so pcs the
    // earlier version wrote answer "none", and the version after it answers its own rows only.
    {
        camel::source::DebugMap map;
        const camel::source::code_image_id_t image = map.openCodeImage();
        publish(map, image, kGraph, 300, 6, {{300, kAlpha}, {301, kBeta}, {302, kGamma}});
        const unsigned long long first300 = originAt(map, kGraph, 300);
        const std::size_t firstRows       = map.pcOriginRowCount();
        map.releasePcOrigins(image, kGraph, 300);
        const unsigned long long released300 = originAt(map, kGraph, 300);
        const std::size_t releasedRows       = map.pcOriginRowCount();
        say(os,
            std::format(
                "range first_300={} first_rows={} released_300={} released_rows={}",
                first300,
                firstRows,
                released300,
                releasedRows));
        publish(map, image, kGraph, 300, 6, {});
        say(os,
            std::format(
                "range empty_publish_300={} empty_publish_302={} empty_rows={}",
                originAt(map, kGraph, 300),
                originAt(map, kGraph, 302),
                map.pcOriginRowCount()));
        publish(map, image, kGraph, 300, 6, {{301, kBeta2}});
        say(os,
            std::format(
                "range reused_300={} reused_301={} reused_302={} reused_305={} reused_rows={}",
                originAt(map, kGraph, 300),
                originAt(map, kGraph, 301),
                originAt(map, kGraph, 302),
                originAt(map, kGraph, 305),
                map.pcOriginRowCount()));
    }

    // One image holding two graphs: a range is given back on its own and the other graph's rows
    // stay; releasing the image drops every row it still holds.
    {
        camel::source::DebugMap map;
        const camel::source::code_image_id_t image = map.openCodeImage();
        publish(map, image, kGraph, 400, 4, {{400, kAlpha}, {401, kBeta}});
        publish(map, image, kOtherGraph, 404, 4, {{404, kGamma}});
        say(os,
            std::format(
                "image first_401={} first_404={} first_rows={}",
                originAt(map, kGraph, 401),
                originAt(map, kOtherGraph, 404),
                map.pcOriginRowCount()));
        map.releasePcOrigins(image, kGraph, 400);
        const unsigned long long rangeGone400 = originAt(map, kGraph, 400);
        const unsigned long long rangeGone404 = originAt(map, kOtherGraph, 404);
        const std::size_t rangeGoneRows       = map.pcOriginRowCount();
        map.releaseCodeImage(image);
        say(os,
            std::format(
                "image range_gone_400={} range_gone_404={} range_gone_rows={} released_404={} "
                "released_rows={}",
                rangeGone400,
                rangeGone404,
                rangeGoneRows,
                originAt(map, kOtherGraph, 404),
                map.pcOriginRowCount()));
    }

    // A long run: every round opens a new image (the pass's image is replaced by its next compile),
    // publishes two rows for a range, asks one, gives the range back and lets the next image
    // replace the last. The rows held after every publish are the two of the live version, and no
    // rows are left once the last range is given back.
    {
        constexpr int kRounds = 64;
        camel::source::DebugMap map;
        camel::source::code_image_id_t image = camel::source::kInvalidCodeImageId;
        std::size_t maxRows                  = 0;
        unsigned long long queried           = 0;
        for (int round = 0; round < kRounds; ++round) {
            map.releaseCodeImage(image);
            image                   = map.openCodeImage();
            const std::size_t start = 500 + static_cast<std::size_t>(round % 8) * 8;
            publish(map, image, kGraph, start, 8, {{start, kAlpha}, {start + 1, kBeta}});
            const std::size_t rowsAfterPublish = map.pcOriginRowCount();
            if (rowsAfterPublish > maxRows) {
                maxRows = rowsAfterPublish;
            }
            queried = originAt(map, kGraph, start);
            map.releasePcOrigins(image, kGraph, start);
        }
        say(os,
            std::format(
                "long_run iterations={} max_rows={} end_rows={} queried_origin={}",
                kRounds,
                maxRows,
                map.pcOriginRowCount(),
                queried));
    }

    // The fast VM's own path: invoke compiles the case's `main` graph into the pass's image and
    // publishes its rows. Retiring the version's entries drops each lease, whose hook gives the
    // range back and drops its rows: a pc that answered an origin answers none. The next invoke
    // compiles the graph into the range the release freed, the rows come back, and the count of
    // rows does not grow. Destroying the pass releases its image and leaves no rows behind.
    {
        const auto source = context_ ? context_->sourceContext() : nullptr;
        // The reading is the graph named `main`: the program's root is the entry graph that calls
        // it, and the call the entry graph makes is not the compile this reading is about.
        camel::runtime::GCGraph *graph = nullptr;
        if (program != nullptr && program->root() != nullptr) {
            for (camel::runtime::GCGraph *reached :
                 camel::runtime::collectReachableGraphs(*program, program->root())) {
                if (std::string_view(reached->name()) == "main") {
                    graph = reached;
                }
            }
        }
        if (!source || graph == nullptr) {
            say(os,
                "MISSING: the pass has no source context or no main graph for the fast VM "
                "reading.");
        } else {
            camel::source::DebugMap &map = source->debugMap();
            const std::size_t rowsBefore = map.pcOriginRowCount();
            auto vm                      = std::make_shared<FastVMSchedPass>(context_);
            (void)vm->invoke(context_, program, graph, {}, {}, {});
            camel::runtime::FastVmVersionState &state = camel::runtime::fastVmStateOf(*graph);
            camel::runtime::FastVmCodeEntry *first = state.findEntry(program, program->envTables());
            std::size_t firstStart                 = 0;
            std::size_t firstLength                = 0;
            if (first != nullptr && first->entryPc > 0 && first->graphLength > 0) {
                firstStart  = static_cast<std::size_t>(first->entryPc - 1);
                firstLength = static_cast<std::size_t>(first->graphLength - 1);
            }
            const std::size_t firstRows            = map.pcOriginRowCount();
            std::size_t probePc                    = firstStart;
            camel::source::origin_id_t firstOrigin = camel::source::kInvalidOriginId;
            for (std::size_t pc = firstStart; pc < firstStart + firstLength; ++pc) {
                const camel::source::origin_id_t origin = map.pcOrigin(graph->id(), pc);
                if (origin != camel::source::kInvalidOriginId) {
                    probePc     = pc;
                    firstOrigin = origin;
                    break;
                }
            }
            // The version is the graph and every graph the compile reached from it: retiring each
            // graph's entries drops its lease, and the hooks give their ranges back.
            for (camel::runtime::GCGraph *reached :
                 camel::runtime::collectReachableGraphs(*program, graph)) {
                camel::runtime::fastVmStateOf(*reached).retireEntriesExcept(
                    nullptr,
                    nullptr,
                    [](camel::runtime::FastVmCodeEntry &) {});
            }
            const std::size_t releasedRows                  = map.pcOriginRowCount();
            const camel::source::origin_id_t releasedOrigin = map.pcOrigin(graph->id(), probePc);
            (void)vm->invoke(context_, program, graph, {}, {}, {});
            camel::runtime::FastVmCodeEntry *second =
                state.findEntry(program, program->envTables());
            const std::size_t secondStart = second != nullptr && second->entryPc > 0
                                                ? static_cast<std::size_t>(second->entryPc - 1)
                                                : 0;
            const std::size_t reusedRows  = map.pcOriginRowCount();
            const camel::source::origin_id_t reusedOrigin = map.pcOrigin(graph->id(), probePc);
            vm.reset();
            const camel::source::origin_id_t endOrigin = map.pcOrigin(graph->id(), probePc);
            const bool firstHadRows =
                firstRows > rowsBefore && firstOrigin != camel::source::kInvalidOriginId;
            const bool releasedNone       = releasedRows == rowsBefore;
            const bool releasedOriginGone = releasedOrigin == camel::source::kInvalidOriginId;
            const bool reusedSameStart =
                first != nullptr && second != nullptr && secondStart == firstStart;
            const bool reusedOriginBack = reusedOrigin == firstOrigin;
            const bool reusedRowsSame   = reusedRows == firstRows;
            const bool endRowsGone      = map.pcOriginRowCount() == rowsBefore &&
                                          endOrigin == camel::source::kInvalidOriginId;
            say(os,
                std::format(
                    "fvm first_rows_positive={} released_rows_zero={} released_origin_zero={} "
                    "reused_same_start={} reused_origin_restored={} reused_rows_same={} "
                    "end_rows_zero={}",
                    firstHadRows ? 1 : 0,
                    releasedNone ? 1 : 0,
                    releasedOriginGone ? 1 : 0,
                    reusedSameStart ? 1 : 0,
                    reusedOriginBack ? 1 : 0,
                    reusedRowsSame ? 1 : 0,
                    endRowsGone ? 1 : 0));
            if (!firstHadRows || !releasedNone || !releasedOriginGone || !reusedSameStart ||
                !reusedOriginBack || !reusedRowsSame || !endRowsGone) {
                say(os,
                    std::format(
                        "MISSING: fvm rows before={} first={} released={} reused={} end={} "
                        "first_start={} second_start={} first_origin={} released_origin={} "
                        "reused_origin={} end_origin={}",
                        rowsBefore,
                        firstRows,
                        releasedRows,
                        reusedRows,
                        map.pcOriginRowCount(),
                        firstStart,
                        secondStart,
                        firstOrigin,
                        releasedOrigin,
                        reusedOrigin,
                        endOrigin));
            }
        }
    }

    say(os, "ok");
    return passResultFunction(program);
}

namespace {

using camel::execute::makePass;
using camel::execute::PassKernel;

} // namespace
CAMEL_PASS_KERNEL(
    pcOriginImagesKernel, kPcOriginImagesTestPass,
    camel::execute::makePass<PcOriginImagesTestPass>());
