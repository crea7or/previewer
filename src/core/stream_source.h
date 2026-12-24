#pragma once
// The file that Explorer gives to a handler. Each read is a call to another process.

#include "core/byte_source.h"
#include "core/win.h"

#include <functional>
#include <string>
#include <vector>

namespace previewer {

class StreamSource final : public ByteSource {
public:
    // Reading throws E_ABORT once `is_closed` returns true: nobody waits for the rest any more.
    explicit StreamSource(IStream& stream, std::function<bool()> is_closed = {});

    [[nodiscard]] std::optional<std::uint64_t> size() const noexcept override { return size_; }
    [[nodiscard]] std::size_t read(std::uint64_t offset, std::span<std::byte> target) override;

private:
    [[nodiscard]] std::size_t read_next(std::span<std::byte> target);

    ComPtr<IStream> stream_;
    std::function<bool()> is_closed_;
    std::optional<std::uint64_t> size_;  // nothing if the stream can only be read once
    std::uint64_t position_ = 0;
    std::vector<std::byte> copy_;  // of such a stream, as far as somebody has asked
};

// File name reported by the stream; empty if it has none.
[[nodiscard]] std::wstring stream_name(IStream& stream);

}  // namespace previewer
