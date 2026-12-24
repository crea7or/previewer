#include "core/text_decode.h"

#include "core/error.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace previewer {
namespace {

using Bytes = std::span<const std::byte>;

enum class Encoding : std::uint8_t { narrow, utf16_le, utf16_be, binary };

template <std::size_t Size>
[[nodiscard]] bool starts_with(Bytes bytes, const std::array<unsigned char, Size>& prefix) noexcept
{
    return bytes.size() >= Size && std::memcmp(bytes.data(), prefix.data(), Size) == 0;
}

// Text without a BOM: zero bytes on one side only mean UTF-16, elsewhere binary.
[[nodiscard]] Encoding guess_encoding(Bytes bytes) noexcept
{
    const auto sample = bytes.first(std::min<std::size_t>(bytes.size(), 8192));
    std::array<std::size_t, 2> zeros{};
    for (std::size_t i = 0; i < sample.size(); ++i) {
        if (sample[i] == std::byte{0}) {
            ++zeros[i % 2];
        }
    }
    if (zeros[0] == 0 && zeros[1] == 0) {
        return Encoding::narrow;
    }
    const std::size_t half = sample.size() / 2;
    if (zeros[0] == 0 && zeros[1] * 2 > half) {
        return Encoding::utf16_le;
    }
    if (zeros[1] == 0 && zeros[0] * 2 > half) {
        return Encoding::utf16_be;
    }
    return Encoding::binary;
}

// Drops a UTF-8 sequence cut in half.
[[nodiscard]] Bytes trim_partial_utf8(Bytes bytes) noexcept
{
    const std::size_t longest = std::min<std::size_t>(bytes.size(), 3);
    for (std::size_t back = 1; back <= longest; ++back) {
        const auto value = std::to_integer<unsigned>(bytes[bytes.size() - back]);
        if ((value & 0xC0U) == 0x80U) {
            continue;  // continuation byte
        }
        const std::size_t needed = value >= 0xF0U ? 4 : value >= 0xE0U ? 3 : value >= 0xC0U ? 2 : 1;
        return needed > back ? bytes.first(bytes.size() - back) : bytes;
    }
    return bytes;
}

[[nodiscard]] std::optional<std::wstring> convert(Bytes bytes, UINT code_page, DWORD flags)
{
    if (bytes.empty()) {
        return std::wstring{};
    }
    // Neither UTF-8 nor ANSI yields more UTF-16 units than input bytes.
    std::wstring text(bytes.size(), L'\0');
    const auto* source = reinterpret_cast<const char*>(bytes.data());
    const int size = static_cast<int>(bytes.size());
    const int written = ::MultiByteToWideChar(code_page, flags, source, size, text.data(), size);
    if (written <= 0) {
        return std::nullopt;
    }
    text.resize(static_cast<std::size_t>(written));
    return text;
}

[[nodiscard]] std::wstring convert_utf16(Bytes bytes, bool big_endian)
{
    std::wstring text(bytes.size() / sizeof(wchar_t), L'\0');
    if (!text.empty()) {
        std::memcpy(text.data(), bytes.data(), text.size() * sizeof(wchar_t));
    }
    if (big_endian) {
        std::ranges::transform(text, text.begin(), [](wchar_t ch) {
            return static_cast<wchar_t>(_byteswap_ushort(static_cast<unsigned short>(ch)));
        });
    }
    return text;
}

[[nodiscard]] std::optional<std::wstring> convert_narrow(Bytes bytes, bool truncated)
{
    const Bytes whole = trim_partial_utf8(bytes);
    if (auto text = convert(whole, CP_UTF8, MB_ERR_INVALID_CHARS)) {
        if (whole.size() == bytes.size() || truncated) {
            return text;
        }
        // A complete file that ends in half a character. Other UTF-8 in it, as in a log that was cut, tells
        // that this is damage and not an ANSI character.
        if (std::ranges::any_of(whole, [](std::byte value) { return value >= std::byte{0x80}; })) {
            *text += L'\xFFFD';
            return text;
        }
    }
    return convert(bytes, CP_ACP, 0);
}

void normalize_line_ends(std::wstring& text)
{
    const auto first = text.find(L'\r');
    if (first == std::wstring::npos) {
        return;
    }
    std::size_t out = first;
    for (std::size_t in = first; in < text.size(); ++in) {
        if (text[in] == L'\r') {
            text[out++] = L'\n';
            if (in + 1 < text.size() && text[in + 1] == L'\n') {
                ++in;
            }
        } else {
            text[out++] = text[in];
        }
    }
    text.resize(out);
}

[[nodiscard]] std::optional<std::wstring> decode_raw(Bytes bytes, bool truncated)
{
    if (starts_with(bytes, std::array<unsigned char, 3>{0xEF, 0xBB, 0xBF})) {
        return convert(bytes.subspan(3), CP_UTF8, 0);
    }
    if (starts_with(bytes, std::array<unsigned char, 2>{0xFF, 0xFE})) {
        return convert_utf16(bytes.subspan(2), false);
    }
    if (starts_with(bytes, std::array<unsigned char, 2>{0xFE, 0xFF})) {
        return convert_utf16(bytes.subspan(2), true);
    }
    switch (guess_encoding(bytes)) {
    case Encoding::utf16_le:
        return convert_utf16(bytes, false);
    case Encoding::utf16_be:
        return convert_utf16(bytes, true);
    case Encoding::binary:
        return std::nullopt;
    case Encoding::narrow:
        break;
    }
    return convert_narrow(bytes, truncated);
}

}  // namespace

std::optional<std::wstring> decode_text(std::span<const std::byte> bytes, bool truncated)
{
    auto text = decode_raw(bytes, truncated);
    if (text) {
        normalize_line_ends(*text);
    }
    return text;
}

std::string to_utf8(std::wstring_view text)
{
    if (text.empty()) {
        return {};
    }
    const int size = static_cast<int>(text.size());
    const int needed = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        throw_last_error();
    }
    std::string result(static_cast<std::size_t>(needed), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), needed, nullptr, nullptr);
    return result;
}

}  // namespace previewer
