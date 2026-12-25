// Source code, plain text, and binary files of unknown kind.

#include "formats/open_content.h"
#include "views/json_format.h"
#include "views/views.h"

#include <algorithm>
#include <string>

namespace previewer {
namespace {

// ".ts" is also MPEG transport stream video: 188-byte packets, each starting with 0x47. That is the letter G,
// so it takes a zero byte too, which the first packets always have and text does not.
[[nodiscard]] bool is_transport_stream(std::span<const std::byte> bytes) noexcept
{
    constexpr std::size_t packet = 188;
    constexpr std::byte sync{0x47};
    return bytes.size() > 2 * packet && bytes[0] == sync && bytes[packet] == sync && bytes[2 * packet] == sync &&
           std::ranges::any_of(bytes.first(2 * packet), [](std::byte value) { return value == std::byte{0}; });
}

// For files whose name says nothing.
[[nodiscard]] Language language_of_script(std::span<const std::byte> bytes)
{
    constexpr std::size_t longest = 200;
    std::wstring line;
    for (const std::byte value : bytes.first(std::min(bytes.size(), longest))) {
        if (value == std::byte{'\n'}) {
            break;
        }
        line.push_back(static_cast<wchar_t>(value));
    }
    return language_from_first_line(line);
}

MakePreview open(const FileType& type, ByteSource& file)
{
    FileContent content = read_start(file, type.format->max_bytes);
    if (type.language == Language::typescript && is_transport_stream(content.bytes)) {
        return [](const std::shared_ptr<Graphics>& graphics) {
            return Preview{.view = make_message_view(
                               L"This is a video file (MPEG transport stream), not TypeScript.", graphics)};
        };
    }
    const Language language = type.name.empty() ? language_of_script(content.bytes) : type.language;
    return open_text(language, std::move(content),
                     [language](const std::wstring& text, bool truncated,
                                                const std::shared_ptr<Graphics>& graphics) {
                         auto formatted = language == Language::json && !truncated ? format_json(text) : std::nullopt;
                         return formatted ? make_text_view(std::move(*formatted), language, false, graphics) : nullptr;
                     });
}

}  // namespace

const Format source_format{.file_names = source_file_names(), .max_bytes = 16 * mebibyte, .open = open};

}  // namespace previewer
