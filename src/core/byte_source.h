#pragma once
// A file that is read in pieces, for formats that keep what we need far apart.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace previewer {

class ByteSource {
public:
    ByteSource() = default;
    virtual ~ByteSource() = default;
    ByteSource(const ByteSource&) = delete;
    ByteSource& operator=(const ByteSource&) = delete;
    ByteSource(ByteSource&&) = delete;
    ByteSource& operator=(ByteSource&&) = delete;

    [[nodiscard]] virtual std::uint64_t size() const noexcept = 0;

    // Returns how many bytes there were; fewer than asked for only at the end of the file.
    [[nodiscard]] virtual std::size_t read(std::uint64_t offset, std::span<std::byte> target) = 0;
};

class MemorySource final : public ByteSource {
public:
    explicit MemorySource(std::span<const std::byte> bytes) noexcept : bytes_{bytes} {}

    [[nodiscard]] std::uint64_t size() const noexcept override { return bytes_.size(); }

    [[nodiscard]] std::size_t read(std::uint64_t offset, std::span<std::byte> target) override
    {
        if (offset >= bytes_.size()) {
            return 0;
        }
        const auto rest = bytes_.subspan(static_cast<std::size_t>(offset));
        const auto part = rest.first(std::min(rest.size(), target.size()));
        std::ranges::copy(part, target.begin());
        return part.size();
    }

private:
    std::span<const std::byte> bytes_;
};

}  // namespace previewer
