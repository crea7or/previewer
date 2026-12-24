#pragma once
// The file that Explorer gives to a handler. Each read is a call to another process.

#include "core/byte_source.h"
#include "core/win.h"

#include <string>
#include <vector>

namespace previewer {

class StreamSource final : public ByteSource {
public:
    explicit StreamSource(IStream& stream);

    [[nodiscard]] std::uint64_t size() const noexcept override { return size_; }
    [[nodiscard]] std::size_t read(std::uint64_t offset, std::span<std::byte> target) override;

private:
    [[nodiscard]] std::size_t read_next(std::span<std::byte> target);

    ComPtr<IStream> stream_;
    std::uint64_t size_ = 0;
    std::uint64_t position_ = 0;
    std::vector<std::byte> copy_;  // of a stream that can only be read once, from where it is
    bool can_seek_ = true;
};

// File name reported by the stream; empty if it has none.
[[nodiscard]] std::wstring stream_name(IStream& stream);

}  // namespace previewer
