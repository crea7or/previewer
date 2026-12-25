// Looks for Markdown whose reading time grows much faster than its size: a small file could then block the preview.
// Usage: markdown_speed [CHARACTERS]. Each pattern is read in this size and in four times the size.

#include "views/markdown_document.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace {

[[nodiscard]] std::wstring repeat(std::wstring_view piece, std::size_t size)
{
    std::wstring text;
    text.reserve(size + piece.size());
    while (text.size() < size) {
        text += piece;
    }
    return text;
}

using Make = std::wstring (*)(std::size_t);

struct Pattern {
    const char* name;
    std::wstring_view piece;  // repeated, if there is no function
    Make make = nullptr;
};

std::wstring nested_lists(std::size_t size)
{
    std::wstring text;
    for (std::size_t depth = 0; text.size() < size; ++depth) {
        text += std::wstring(depth * 2, L' ') + L"- a\n";
    }
    return text;
}

std::wstring longer_backticks(std::size_t size)
{
    std::wstring text;
    for (std::size_t length = 1; text.size() < size; ++length) {
        text += L'e' + std::wstring(length, L'`');
    }
    return text;
}

std::wstring wide_table(std::size_t size)
{
    const std::size_t part = size / 6;
    return repeat(L"|x", part) + L'\n' + repeat(L"|-", part) + L'\n' + repeat(L"|\n", part);
}

std::wstring many_references(std::size_t size)
{
    std::wstring text;
    for (int i = 0; text.size() < size; ++i) {
        text += L'[' + std::to_wstring(i) + L"]: u\n";
    }
    return text + repeat(L"[0] ", size / 4);
}

std::wstring one_long_link(std::size_t size)
{
    return L"http://a.b/" + repeat(L"a&b;)", size);
}

constexpr auto patterns = std::to_array<Pattern>({
    {"text", L"plain words and *some* text\n"},
    {"quotes in one line", L"> "},
    {"alerts", L"> [!NOTE]\n> a\n\n"},
    {"list markers", L"- "},
    {"nested lists", {}, nested_lists},
    {"open brackets", L"[a"},
    {"closed brackets", L"a]"},
    {"unfinished links", L"[a](b"},
    {"unfinished images", L"![[]()"},
    {"embedded images", L"![a](data:image/png;base64,AAAA) "},
    {"mixed emphasis", L"*a_ "},
    {"strikethrough", L"~a "},
    {"longer backticks", {}, longer_backticks},
    {"many web addresses", L"http://a.b/(((("},
    {"one web address", {}, one_long_link},
    {"mail addresses", L"a@b"},
    {"wide table", {}, wide_table},
    {"references", {}, many_references},
    {"tags", L"<a b='"},
    {"comments", L"a <!-- a"},
    {"entities", L"&a"},
    {"escapes", L"\\"},
    {"headings", L"a\n=\n"},
    {"code blocks", L"```c\nint a;\n```\n"},
    {"diagrams", L"```mermaid\ngraph TD\nA-->B\n```\n"},
});

[[nodiscard]] double milliseconds_for(const Pattern& pattern, std::size_t size)
{
    const std::wstring text = pattern.make != nullptr ? pattern.make(size) : repeat(pattern.piece, size);
    const auto start = std::chrono::steady_clock::now();
    static_cast<void>(previewer::parse_markdown(text));
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

}  // namespace

int main(int count, char** arguments)
{
    const long wanted = count > 1 ? std::strtol(arguments[1], nullptr, 10) : 50'000;
    if (wanted < 100 || wanted > 10'000'000) {
        std::puts("markdown_speed [CHARACTERS], from 100 to 10000000");
        return 2;
    }
    const auto size = static_cast<std::size_t>(wanted);
    int slow = 0;
    for (const Pattern& pattern : patterns) {
        const double once = milliseconds_for(pattern, size);
        const double four_times = milliseconds_for(pattern, size * 4);
        const bool is_slow = four_times > 30.0 && four_times > once * 7.0;
        slow += is_slow ? 1 : 0;
        std::printf("%-20s %8.1f ms %8.1f ms%s\n", pattern.name, once, four_times, is_slow ? "  grows too fast" : "");
    }
    return slow == 0 ? 0 : 1;
}
