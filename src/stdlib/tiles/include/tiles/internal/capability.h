// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Capability misses are dispatch decisions; compiler/runtime faults are not.

#pragma once
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace camel::tiles {
class BackendUnavailable : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};
class UnsupportedComputation : public std::runtime_error {
  public:
    /// What the compiler refused. `Operator` is a lowering the back end does not have at any
    /// shape; `Shape` is a use whose types, shapes or element types it cannot take even though
    /// the operator itself has a lowering. A refusal that reaches the user says which one.
    enum class Reason { Operator, Shape, RuntimeShape };
    /// `oper` is the operator the compiler stopped at, when it knows one.
    explicit UnsupportedComputation(
        const std::string &what, std::string oper = {}, Reason reason = Reason::Operator)
        : std::runtime_error(what), oper_(std::move(oper)), reason_(reason) {}
    const std::string &oper() const noexcept { return oper_; }
    Reason reason() const noexcept { return reason_; }

  private:
    std::string oper_;
    Reason reason_;
};
/// A device the run named with `--devices` that is not there. It is not a capability miss: the
/// run named the device, so it is RuntimeDiag::DeviceUnavailable naming it (with the ordinal the
/// report shows) and never a fallback to the host or to another device.
class DeviceUnavailable : public std::runtime_error {
  public:
    DeviceUnavailable(int ordinal, std::string why)
        : std::runtime_error(std::move(why)), ordinal_(ordinal) {}
    int ordinal() const noexcept { return ordinal_; }

  private:
    int ordinal_;
};
/// The CUDA ordinal the run selected; nullopt when the run asked for the host only
/// (`--devices cpu`). Without `--devices` it is device 0, which is preferred when there is one
/// and ignored (the host runs the program) when there is not.
std::optional<int> configuredCudaOrdinal();

/// Whether the run asked for the host only (`--devices cpu`). That selection needs no device and
/// always passes (`camel/execute/devices.h`), so an operator that needs one is answered by naming
/// the selection itself; and because it asks for no device, that answer is the same in every build
/// of the module. A build without the Toolkit headers has nothing to add to a run that asked for
/// no device: what it can serve is only the answer a run that wanted a device gets.
bool selectedHostOnly();

/// The sentence that answer carries: one text, so both builds of the module and the report's own
/// diagnostic name the selection the same way.
const char *hostOnlySelectionReason();

/// Whether this run will run a graph on a device: an ordinal is configured (or the run left the
/// choice to device 0) and the back end can be built. `--devices cpu` answers false by
/// configuration and a machine with no usable device answers false by capability, and both are the
/// same answer to a caller asking "is there a device program here to be missing?". It is the
/// question a refusal about the device half asks before it blames the device.
bool deviceInUse();

/// What CUDA devices this process can see, asked before any graph runs. `count` is the number of
/// visible devices; `missing` is the subset of `named` that `cuDeviceGet` does not answer;
/// `reason` explains a count of zero (no device, no driver, or a build without CUDA support).
/// This is a device-count question, not the one probe that builds the back end: it opens no
/// context and compiles nothing.
struct CudaDeviceAvailability {
    int count = 0;
    std::vector<int> missing;
    std::string reason;
};
CudaDeviceAvailability cudaDeviceAvailability(const std::vector<int> &named);

/// Versions describe the libraries this installation actually opened. The probe does not
/// retain a primary context or compile a kernel.
struct CudaRuntimeInfo {
    const char *status;
    std::optional<int> driverVersion;
    std::optional<std::string> nvrtcVersion;
    std::optional<int> deviceCount;
    std::string reason;
};
CudaRuntimeInfo cudaRuntimeInfo();

/// Told when the process takes its one probe of the CUDA back end, before the driver is asked.
/// The device sources are also built into the module's own check executables, which link neither
/// libcamel nor its headers, so the probe cannot write a line through the core's logger itself;
/// the module registers a callback where it is loaded (module.cpp). Null when the device code is
/// used without the module, which records nothing.
inline void (*deviceProbeStarted)() = nullptr;
} // namespace camel::tiles
