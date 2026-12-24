#include "core/stream_source.h"

#include "core/error.h"

#include <algorithm>
#include <memory>

namespace previewer {
namespace {

constexpr std::size_t max_copy = std::size_t{256} << 20U;

struct CoTaskMemDeleter {
    void operator()(void* memory) const noexcept { ::CoTaskMemFree(memory); }
};

}  // namespace

StreamSource::StreamSource(IStream& stream) : stream_{&stream}
{
    STATSTG stat{};
    can_seek_ = SUCCEEDED(stream.Stat(&stat, STATFLAG_NONAME)) &&
                SUCCEEDED(stream.Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr));
    if (can_seek_) {
        size_ = stat.cbSize.QuadPart;
        return;
    }
    constexpr std::size_t piece = 256 * 1024;
    while (copy_.size() < max_copy) {
        const std::size_t used = copy_.size();
        copy_.resize(used + piece);
        const std::size_t received = read_next(std::span{copy_}.subspan(used));
        copy_.resize(used + received);
        if (received < piece) {
            break;
        }
    }
    size_ = copy_.size();
}

std::size_t StreamSource::read(std::uint64_t offset, std::span<std::byte> target)
{
    if (!can_seek_) {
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
