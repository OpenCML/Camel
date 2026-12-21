// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

#ifndef NDEBUG

#include "../analysis/perfetto_integration.h"
#include "../analysis/statistics.h"
#include "../core/trace.h"
#include "../tracers/call_tracer.h"
#include <memory>

#endif

namespace profiler {

class AdvancedTracer {
  public:
    // Configuration options
    struct Config {
        bool enableFunctionTracing     = true;
        bool enableMemoryTracing       = true;
        bool enableIoTracing           = true;
        bool enableExceptionTracing    = true;
        bool enableStatistics          = true;
        bool enablePerfettoIntegration = true;

        int maxCallDepth       = 100;
        uint64_t minDurationUs = 0;
        double samplingRate    = 1.0;
        size_t maxSamples      = 1000;

        std::string outputFile     = "profile_reports/camel_trace.json";
        std::string perfettoOutput = "profile_reports/camel_trace.perfetto-trace";

        std::unordered_set<std::string> includeFunctions;
        std::unordered_set<std::string> excludeFunctions;

        bool realTimeAnalysis      = false;
        bool generateCallGraph     = true;
        bool generateSummaryReport = true;
        // Full mode (--profile-mode full): open the Perfetto UI when the report is written.
        bool openPerfettoUI = false;
    };

#ifndef NDEBUG

    static AdvancedTracer &getInstance();

    // Configuration initialization
    void initialize(const Config &config);
    void initializeWithDefaults();

    // Tracing control
    void startTracing();
    void stopTracing();
    void pauseTracing();
    void resumeTracing();
    bool isTracing() const;

    // Advanced tracing functions
    void
    traceFunctionCall(const std::string &func_name, const std::string &file = "", int line = 0);
    void traceFunctionReturn(const std::string &func_name);

    void traceMemoryAllocation(void *ptr, size_t size, const std::string &type = "");
    void traceMemoryDeallocation(void *ptr);

    void traceFileOperation(
        const std::string &operation, const std::string &filename, size_t bytes = 0,
        uint64_t duration_us = 0);
    void traceNetworkOperation(
        const std::string &operation, const std::string &endpoint, size_t bytes = 0,
        uint64_t duration_us = 0);

    void traceException(const std::string &exception_type, const std::string &message);
    void traceExceptionHandled(const std::string &exception_type);

    // Performance metrics
    void recordMetric(const std::string &name, double value);
    void incrementCounter(const std::string &name, int64_t increment = 1);

    // Report generation
    void generateTraceFile();
    void generateStatisticsReport();
    void generateCallGraph();
    void openPerfettoUI();

    // Real-time analysis
    void enableRealTimeAnalysis(bool enable);
    void setSamplingRate(double rate);
    void setOutputFile(const std::string &filename);

    // Filters
    void addFunctionFilter(const std::string &func_name, bool include = true);
    void removeFunctionFilter(const std::string &func_name);
    void clearFunctionFilters();

    // Status query
    const Config &getConfig() const;
    uint64_t getTraceDuration() const;
    size_t getTraceEventCount() const;
    size_t getMemoryUsage() const;

  private:
    AdvancedTracer()  = default;
    ~AdvancedTracer() = default;

    bool shouldTraceFunction(const std::string &func_name) const;
    void recordTraceEvent(
        const std::string &name, const std::string &category, const std::string &phase,
        uint64_t timestamp, uint64_t duration = 0);

    Config config_;
    bool tracingEnabled_ = false;
    bool tracingPaused_  = false;

    uint64_t traceStartTime_ = 0;
    uint64_t traceEndTime_   = 0;
    size_t traceEventCount_  = 0;

    std::unique_ptr<PerfettoIntegration> perfettoIntegration_;
#else
    static AdvancedTracer &getInstance() {
        static AdvancedTracer instance;
        return instance;
    }

    // The advanced profiler is compiled out of a Release build. These no-ops keep the calls the
    // profiler operators and the CLI make type-checked in both builds.
    void initialize(const Config &) {}
    void startTracing() {}
    bool isTracing() const { return false; }
    void traceFunctionCall(const std::string &, const std::string & = "", int = 0) {}
    void traceFunctionReturn(const std::string &) {}

  private:
    AdvancedTracer()  = default;
    ~AdvancedTracer() = default;
#endif
};

void start_advanced_tracing(const AdvancedTracer::Config &config = AdvancedTracer::Config());
void stop_advanced_tracing();
void generate_advanced_report(const std::string &output_file = "");

#ifdef NDEBUG
inline void start_advanced_tracing(const AdvancedTracer::Config &) {}
inline void stop_advanced_tracing() {}
inline void generate_advanced_report(const std::string &) {}
#endif

} // namespace profiler

#ifndef NDEBUG
// Advanced tracing macros
#define ADVANCED_TRACE_START(config) profiler::start_advanced_tracing(config)
#define ADVANCED_TRACE_STOP() profiler::stop_advanced_tracing()
#define ADVANCED_TRACE_REPORT(output_file) profiler::generate_advanced_report(output_file)

#define ADVANCED_TRACE_FUNCTION()                                                                  \
    if (profiler::AdvancedTracer::getInstance().isTracing()) {                                     \
        profiler::AdvancedTracer::getInstance().traceFunctionCall(                                 \
            __FUNCTION__,                                                                          \
            __FILE__,                                                                              \
            __LINE__);                                                                             \
    }                                                                                              \
    auto __profiler_advanced_trace_guard = profiler::ScopeGuard([&]() {                            \
        if (profiler::AdvancedTracer::getInstance().isTracing()) {                                 \
            profiler::AdvancedTracer::getInstance().traceFunctionReturn(__FUNCTION__);             \
        }                                                                                          \
    })

#define ADVANCED_TRACE_MEMORY_ALLOC(ptr, size, type)                                               \
    if (profiler::AdvancedTracer::getInstance().isTracing()) {                                     \
        profiler::AdvancedTracer::getInstance().traceMemoryAllocation(ptr, size, type);            \
    }

#define ADVANCED_TRACE_MEMORY_FREE(ptr)                                                            \
    if (profiler::AdvancedTracer::getInstance().isTracing()) {                                     \
        profiler::AdvancedTracer::getInstance().traceMemoryDeallocation(ptr);                      \
    }

#define ADVANCED_TRACE_FILE_OP(operation, filename, bytes, duration_us)                            \
    if (profiler::AdvancedTracer::getInstance().isTracing()) {                                     \
        profiler::AdvancedTracer::getInstance()                                                    \
            .traceFileOperation(operation, filename, bytes, duration_us);                          \
    }

#define ADVANCED_TRACE_EXCEPTION(type, message)                                                    \
    if (profiler::AdvancedTracer::getInstance().isTracing()) {                                     \
        profiler::AdvancedTracer::getInstance().traceException(type, message);                     \
    }
#else
#define ADVANCED_TRACE_START(config)
#define ADVANCED_TRACE_STOP()
#define ADVANCED_TRACE_REPORT(output_file)
#define ADVANCED_TRACE_FUNCTION()
#define ADVANCED_TRACE_MEMORY_ALLOC(ptr, size, type)
#define ADVANCED_TRACE_MEMORY_FREE(ptr)
#define ADVANCED_TRACE_FILE_OP(operation, filename, bytes, duration_us)
#define ADVANCED_TRACE_EXCEPTION(type, message)
#endif
