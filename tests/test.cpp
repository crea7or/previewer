#include "tests/test.h"

#include "core/graphics.h"
#include "formats/format.h"
#include "highlight/outline.h"

#include <algorithm>
#include <cstring>
#include <span>

namespace previewer::tests {
namespace {

// A block of VS_VERSIONINFO.
[[nodiscard]] std::string version_block(std::wstring_view name, std::string value, int type, const std::string& children = {})
{
    const auto align = [](std::string& bytes) { bytes.resize((bytes.size() + 3) / 4 * 4); };
    const auto length = static_cast<std::uint32_t>(type == 1 ? value.size() / 2 : value.size());
    std::string block = little(0, 2) + little(length, 2) + little(static_cast<std::uint32_t>(type), 2) +
                        std::string{reinterpret_cast<const char*>(name.data()), name.size() * 2} + "\0\0"s;
    align(block);
    block += value;
    align(block);
    block += children;
    block.replace(0, 2, little(static_cast<std::uint32_t>(block.size()), 2));
    align(block);
    return block;
}

}  // namespace

[[nodiscard]] std::vector<std::byte> bytes_of(std::string_view text)
{
    std::vector<std::byte> bytes(text.size());
    std::ranges::transform(text, bytes.begin(), [](char ch) { return static_cast<std::byte>(ch); });
    return bytes;
}

[[nodiscard]] std::vector<Token> lex(Language language, std::wstring_view text)
{
    std::vector<Token> all;
    LexState state;
    for (std::size_t begin = 0; begin <= text.size();) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        std::vector<Token> tokens;
        state = lex_line(language, text, LineRange{begin, end}, state, tokens);
        std::size_t position = begin;
        for (const Token& token : tokens) {
            CHECK(token.length > 0);
            CHECK(token.start >= position);
            position = token.start + token.length;
            CHECK(position <= end);
        }
        all.insert(all.end(), tokens.begin(), tokens.end());
        begin = end + 1;
    }
    return all;
}

[[nodiscard]] bool has(Language language, std::wstring_view text, std::wstring_view part, TokenKind kind)
{
    const auto start = text.find(part);
    return std::ranges::any_of(lex(language, text), [&](const Token& token) {
        return token.start == start && token.length == part.size() && token.kind == kind;
    });
}

[[nodiscard]] std::wstring outline_of(Language language, std::wstring_view text)
{
    std::wstring result;
    for (const Symbol& symbol : find_symbols(language, text)) {
        CHECK(symbol.position < text.size());
        result += (result.empty() ? L"" : L", ") + std::to_wstring(symbol.level) + L' ' + symbol.title;
    }
    return result;
}

[[nodiscard]] std::string little(std::uint32_t value, int bytes)
{
    std::string text;
    for (int i = 0; i < bytes; ++i) {
        text += static_cast<char>(value >> (8 * i));
    }
    return text;
}

[[nodiscard]] std::string wide(std::wstring_view text)
{
    return std::string{reinterpret_cast<const char*>(text.data()), text.size() * 2} + "\0\0"s;
}

[[nodiscard]] std::string program_bytes(bool is_64_bit, bool reproducible)
{
    std::string file(0x400 + 0x800, '\0');
    const auto put = [&file](std::size_t place, const std::string& bytes) { file.replace(place, bytes.size(), bytes); };
    const auto put_section = [&](std::size_t place, const std::string& bytes) { put(0x400 + place, bytes); };
    const std::uint32_t optional_size = is_64_bit ? 240 : 224;
    put(0, "MZ");
    put(0x3C, little(0x80));
    put(0x80, "PE\0\0"s + little(is_64_bit ? 0x8664 : 0x14C, 2) + little(1, 2) + little(1'000'000'000) + little(0) + little(0) +
                  little(optional_size, 2) + little(2, 2));
    constexpr std::size_t optional = 0x98;
    put(optional, little(is_64_bit ? 0x20B : 0x10B, 2) + "\x0E\x05"s);
    put(optional + 48, little(6, 2) + little(1, 2));
    put(optional + 60, little(0x400));
    put(optional + 68, little(3, 2) + little(0x4160, 2));
    const std::size_t directories = optional + (is_64_bit ? 112 : 96);
    put(directories - 4, little(16));
    put(directories, little(0x1180) + little(0x80));               // exports
    put(directories + 8, little(0x1000) + little(40));             // imports
    put(directories + 2 * 8, little(0x1200) + little(0x100));      // resources
    put(directories + 6 * 8, little(reproducible ? 0x12C0 : 0) + little(28));
    put(optional + optional_size, ".all\0\0\0\0"s + little(0x900) + little(0x1000) + little(0x800) + little(0x400) +
                                      std::string(12, '\0') + little(0x60000020));

    const auto address = [is_64_bit](std::uint32_t value, bool by_number = false) {
        return is_64_bit ? little(value) + little(by_number ? 0x80000000 : 0) : little(by_number ? value | 0x80000000 : value);
    };
    put_section(0, little(0x1100) + little(0) + little(0) + little(0x1140) + little(0x1100));
    put_section(0x100, address(0x1160) + address(12, true));
    put_section(0x140, "KERNEL32.dll");
    put_section(0x160, "\0\0ExitProcess"s);

    put_section(0x190, little(5) + little(3) + little(1) + little(0x11C0) + little(0x11D0) + little(0x11D4));
    put_section(0x1C0, little(0x1300) + little(0) + little(0x11E0));  // the second number is not used
    put_section(0x1D0, little(0x11D8));
    put_section(0x1D8, "run");
    put_section(0x1E0, "OTHER.go");

    const auto folder = [](std::uint32_t entries) { return std::string(14, '\0') + little(entries, 2); };
    put_section(0x200, folder(2) + little(3) + little(0x80000040) + little(16) + little(0x80000060));
    put_section(0x240, folder(7));
    put_section(0x260, folder(1) + little(1) + little(0x80000080));
    put_section(0x280, folder(1) + little(1033) + little(0xA0));
    put_section(0x2C0, std::string(12, '\0') + little(16));

    const std::string fixed = little(0xFEEF04BD) + little(0x10000) + little(0x10002) + little(0x30004) + std::string(36, '\0');
    const std::string texts = version_block(L"FileDescription", wide(L"Test \x202E program"), 1) +
                              version_block(L"CompanyName", wide(L"Someone"), 1);
    const std::string version = version_block(L"VS_VERSION_INFO", fixed, 0,
                                              version_block(L"StringFileInfo", {}, 1, version_block(L"040904b0", {}, 1, texts)));
    put_section(0x2A0, little(0x1300) + little(static_cast<std::uint32_t>(version.size())));
    put_section(0x300, version);
    return file;
}

[[nodiscard]] Preview preview_of(std::wstring_view name, std::string_view text)
{
    MemorySource file{std::as_bytes(std::span{text})};
    return open_file(find_file_type(name).value_or(FileType{.format = &source_format}), file).make_preview(Graphics::shared());
}

}  // namespace previewer::tests
