#pragma once

#include "core/win.h"

#include <cstddef>
#include <string>
#include <vector>

namespace previewer {

struct StreamContent {
    std::vector<std::byte> bytes;
    bool truncated = false;  // the stream holds more than the limit
};

// Reads at most `limit` bytes from the start of the stream.
[[nodiscard]] StreamContent read_stream(IStream& stream, std::size_t limit);

// File name reported by the stream; empty if it has none.
[[nodiscard]] std::wstring stream_name(IStream& stream);

}  // namespace previewer
