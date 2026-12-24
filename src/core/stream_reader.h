#pragma once

#include "core/byte_source.h"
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

class StreamSource final : public ByteSource {
public:
    explicit StreamSource(IStream& stream);

    [[nodiscard]] std::uint64_t size() const noexcept override { return size_; }
    [[nodiscard]] std::size_t read(std::uint64_t offset, std::span<std::byte> target) override;

private:
    ComPtr<IStream> stream_;
    std::uint64_t size_ = 0;
};

// File name reported by the stream; empty if it has none.
[[nodiscard]] std::wstring stream_name(IStream& stream);

}  // namespace previewer
