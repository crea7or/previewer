#include "core/byte_source.h"

namespace previewer {

FileContent read_start(ByteSource& file, std::size_t limit)
{
    constexpr std::size_t piece = 256 * 1024;

    FileContent content;
    content.bytes.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(file.size().value_or(0), limit)) + 1);

    // Reading one byte past the limit shows whether anything is left out. The size is not trusted.
    while (content.bytes.size() <= limit) {
        const std::size_t used = content.bytes.size();
        const std::size_t wanted = std::min(piece, limit + 1 - used);
        content.bytes.resize(used + wanted);
        const std::size_t received = file.read(used, std::span{content.bytes}.subspan(used));
        content.bytes.resize(used + received);
        if (received < wanted) {
            break;
        }
    }
    if (content.bytes.size() > limit) {
        content.bytes.resize(limit);
        content.truncated = true;
    }
    return content;
}

}  // namespace previewer
