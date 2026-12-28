// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace camel::source {

using source_file_id_t = uint32_t;
using span_id_t        = uint32_t;
using origin_id_t      = uint64_t;

/// One compiled code image (a bytecode image whose pcs are numbered from its own start). The back
/// end that owns the image opens an id for it and releases it when the image goes; an id is handed
/// out once and never given to another image.
using code_image_id_t = uint32_t;

constexpr source_file_id_t kInvalidSourceFileId = 0;
constexpr span_id_t kInvalidSpanId              = 0;
constexpr origin_id_t kInvalidOriginId          = 0;
constexpr code_image_id_t kInvalidCodeImageId   = 0;

} // namespace camel::source
