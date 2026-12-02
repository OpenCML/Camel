// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Backend-independent resident reads and immutable native host snapshots.

#include "tiles/device.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace camel::tiles {
namespace {
class HostStorage final : public DeviceStorage {
    std::vector<std::byte> data_;

  public:
    explicit HostStorage(std::vector<std::byte> data) : data_(std::move(data)) {}
    uint64_t address() const { return reinterpret_cast<uint64_t>(this); }
    std::vector<std::byte> read(uint64_t address, size_t bytes) const override {
        if (address != this->address() || bytes != data_.size())
            throw std::runtime_error("resident host storage metadata mismatch");
        return data_;
    }
};
} // namespace
std::shared_ptr<DeviceValue>
retainHostValue(const Shape &shape, DType dtype, std::span<const std::byte> data) {
    return retainHostBytes(shape, dtype, {data.begin(), data.end()});
}
std::shared_ptr<DeviceValue>
retainHostBytes(Shape shape, DType dtype, std::vector<std::byte> data) {
    if (bytes(Node{.shape = shape, .dtype = dtype}) != data.size() ||
        (dtype == DType::F64 && !shape.empty()))
        throw std::runtime_error("resident host storage shape mismatch");
    auto storage   = std::make_shared<HostStorage>(std::move(data));
    auto value     = std::make_shared<DeviceValue>();
    value->shape   = std::move(shape);
    value->dtype   = dtype;
    value->address = storage->address();
    value->owner   = std::move(storage);
    return value;
}
std::vector<std::byte> downloadValue(const DeviceValue &value) {
    if (value.completion)
        value.completion->wait();
    const size_t count = bytes(Node{.shape = value.shape, .dtype = value.dtype});
    if (!value.owner || (count && !value.address))
        throw std::runtime_error("invalid resident tensor");
    return count ? value.owner->read(value.address, count) : std::vector<std::byte>{};
}
} // namespace camel::tiles
