#include "core/stream_reader.h"

#include "core/error.h"

#include <algorithm>
#include <memory>

namespace previewer {
namespace {

struct CoTaskMemDeleter {
    void operator()(void* memory) const noexcept { ::CoTaskMemFree(memory); }
};

}  // namespace

StreamContent read_stream(IStream& stream, std::size_t limit)
{
    constexpr std::size_t chunk_size = 256 * 1024;

    // Best effort: a stream that cannot seek is read from where it is.
    static_cast<void>(stream.Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr));

    StreamContent content;
    STATSTG stat{};
    if (SUCCEEDED(stream.Stat(&stat, STATFLAG_NONAME))) {
        content.bytes.reserve(static_cast<std::size_t>(std::min<ULONGLONG>(stat.cbSize.QuadPart, limit) + 1));
    }

    // Reading one byte past the limit shows whether anything was left out.
    while (content.bytes.size() <= limit) {
        const std::size_t used = content.bytes.size();
        const std::size_t wanted = std::min(chunk_size, limit + 1 - used);
        content.bytes.resize(used + wanted);
        ULONG received = 0;
        check(stream.Read(content.bytes.data() + used, static_cast<ULONG>(wanted), &received));
        content.bytes.resize(used + received);
        if (received == 0) {
            break;
        }
    }
    if (content.bytes.size() > limit) {
        content.bytes.resize(limit);
        content.truncated = true;
    }
    return content;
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
