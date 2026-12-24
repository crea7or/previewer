// Shows the bytes of a file as text: 16 to a line, as numbers and as characters.

#include "views/views.h"

#include <algorithm>
#include <string_view>

namespace previewer {
namespace {

// Enough to see what a file is. Each byte becomes four characters.
constexpr std::size_t max_bytes = std::size_t{1} << 20U;

}  // namespace

// lex_hex_dump() knows this format.
std::wstring make_hex_dump(std::span<const std::byte> bytes)
{
    constexpr std::wstring_view digits = L"0123456789ABCDEF";
    std::wstring text;
    text.reserve((bytes.size() / hex_line_bytes + 1) * (hex_line_bytes * 4 + 3));
    for (std::size_t start = 0; start < bytes.size(); start += hex_line_bytes) {
        const auto line = bytes.subspan(start, std::min(hex_line_bytes, bytes.size() - start));
        if (start > 0) {
            text += L'\n';
        }
        for (std::size_t i = 0; i < hex_line_bytes; ++i) {
            if (i == hex_line_bytes / 2) {
                text += L' ';
            }
            if (i < line.size()) {
                const auto value = std::to_integer<unsigned>(line[i]);
                text += digits[value >> 4U];
                text += digits[value & 15U];
                text += L' ';
            } else {
                text += L"   ";
            }
        }
        text += L' ';
        for (const std::byte byte : line) {
            const auto ch = std::to_integer<wchar_t>(byte);
            text += ch >= L' ' && ch < 127 ? ch : L'.';
        }
    }
    return text;
}

std::unique_ptr<DocumentView> make_hex_view(std::span<const std::byte> bytes, bool truncated,
                                            std::shared_ptr<Graphics> graphics)
{
    const bool cut = truncated || bytes.size() > max_bytes;
    return make_text_view(make_hex_dump(bytes.first(std::min(bytes.size(), max_bytes))), Language::hex_dump, cut,
                          std::move(graphics));
}

}  // namespace previewer
