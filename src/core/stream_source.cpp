#include "core/stream_source.h"

#include "core/error.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace previewer {
namespace {

// More than any format reads, and one byte to see that there is more.
constexpr std::size_t max_copy = (std::size_t{256} << 20U) + 1;
constexpr std::size_t piece = 256 * 1024;

struct CoTaskMemDeleter {
    void operator()(void* memory) const noexcept { ::CoTaskMemFree(memory); }
};

}  // namespace

StreamSource::StreamSource(IStream& stream, std::function<bool()> is_closed)
    : stream_{&stream}, is_closed_{std::move(is_closed)}
{
    STATSTG stat{};
    if (SUCCEEDED(stream.Stat(&stat, STATFLAG_NONAME)) &&
        SUCCEEDED(stream.Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr))) {
        size_ = stat.cbSize.QuadPart;
    }
}

std::size_t StreamSource::read(std::uint64_t offset, std::span<std::byte> target)
{
    if (!size_) {
        const std::size_t end = static_cast<std::size_t>(
            std::min<std::uint64_t>(max_copy, std::min<std::uint64_t>(offset, max_copy) + target.size()));
        while (copy_.size() < end) {
            const std::size_t used = copy_.size();
            const std::size_t wanted = std::min(piece, end - used);
            copy_.resize(used + wanted);
            const std::size_t received = read_next(std::span{copy_}.subspan(used));
            copy_.resize(used + received);
            if (received < wanted) {
                break;
            }
        }
        return MemorySource{copy_}.read(offset, target);
    }
    if (offset != position_) {
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        check(stream_->Seek(position, STREAM_SEEK_SET, nullptr));
    }
    const std::size_t received = read_next(target);
    position_ = offset + received;
    return received;
}

std::size_t StreamSource::read_next(std::span<std::byte> target)
{
    std::size_t done = 0;
    while (done < target.size()) {
        if (is_closed_ && is_closed_()) {
            throw HResultError{E_ABORT};
        }
        ULONG received = 0;
        check(stream_->Read(target.data() + done, static_cast<ULONG>(target.size() - done), &received));
        if (received == 0) {
            break;
        }
        done += received;
    }
    return done;
}

std::wstring stream_name(IStream& stream)
{
    STATSTG stat{};
    if (FAILED(stream.Stat(&stat, STATFLAG_DEFAULT)) || stat.pwcsName == nullptr) {
        return {};
    }
    const std::unique_ptr<wchar_t, CoTaskMemDeleter> name{stat.pwcsName};
    return std::wstring{name.get()};
}

}  // namespace previewer
