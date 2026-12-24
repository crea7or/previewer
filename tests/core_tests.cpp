// Tests of decoding, streams, search, commands and pages.

#include "tests/difficult_stream.h"
#include "tests/test.h"
#include "core/commands.h"
#include "core/error.h"
#include "core/page.h"
#include "core/stream_source.h"
#include "core/text_decode.h"
#include "core/text_search.h"

#include <wrl/implements.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace previewer::tests {
namespace {

void test_decoding()
{
    const auto decode = [](std::string_view text) { return decode_text(bytes_of(text), false); };
    CHECK(decode("a\r\nb\rc\n") == L"a\nb\nc\n");
    CHECK(decode("\xEF\xBB\xBF\xD0\x9F") == L"\x041F");
    CHECK(decode("\xFF\xFEh\0i\0"s) == L"hi");
    CHECK(decode("\xFE\xFF\0h\0i"s) == L"hi");
    CHECK(decode("h\0e\0l\0l\0o\0"s) == L"hello");
    CHECK(!decode("\x7F""ELF\0\0\0\1\2\0\0\0\0"s));
    CHECK(decode("") == L"");
    CHECK(decode("\xEF\xBB\xBF") == L"");

    // Half a character at the end: cut by our limit, ANSI, or a damaged file.
    CHECK(decode_text(bytes_of("ok\xD0"), true) == L"ok");
    CHECK(decode_text(bytes_of("\xD0\x9F\xE2\x82"), true) == L"\x041F");
    const auto ansi = decode("Caf\xE9");
    CHECK(ansi && ansi->size() == 4 && ansi->starts_with(L"Caf"));
    CHECK(decode("\xE9").value_or(L"").size() == 1);
    CHECK(decode("\xD0\x9F\xD0") == L"\x041F\xFFFD");
    CHECK(decode("\xD0\x9F\xE2\x82") == L"\x041F\xFFFD");
    CHECK(decode("\xD0\x9F\xE2\x82\xAC") == L"\x041F\x20AC");
}

void test_streams()
{
    std::string content(600'000, 'x');
    content += "end";
    for (const bool can_seek : {true, false}) {
        const auto stream = Microsoft::WRL::Make<DifficultStream>(content, can_seek);
        StreamSource file{*stream.Get()};
        const FileContent whole = read_start(file, 1'000'000);
        CHECK(whole.bytes == bytes_of(content) && !whole.truncated);
        const FileContent start = read_start(file, 300'000);
        CHECK(start.bytes.size() == 300'000 && start.truncated);
        CHECK(!read_start(file, content.size()).truncated);
        std::array<std::byte, 8> end{};
        CHECK(file.read(600'000, end) == 3 && end[0] == std::byte{'e'});
        CHECK(file.read(700'000, end) == 0);
        CHECK(file.read(0, end) == 8 && end[7] == std::byte{'x'});
        CHECK(file.size() == (can_seek ? std::optional<std::uint64_t>{5} : std::nullopt));
    }
    // Only what somebody asks for is read from the stream, and nothing once the preview is closed.
    const auto stream = Microsoft::WRL::Make<DifficultStream>(content, false);
    bool closed = false;
    StreamSource file{*stream.Get(), [&closed] { return closed; }};
    CHECK(stream->bytes_read() == 0);
    std::array<std::byte, 8> part{};
    CHECK(file.read(0, part) == 8 && stream->bytes_read() == 8);
    CHECK(file.read(2000, part) == 8 && stream->bytes_read() == 2008);
    CHECK(read_start(file, 5000).truncated && stream->bytes_read() == 5001);
    stream->on_call(10, [&closed] { closed = true; });
    CHECK(guarded([&file] { static_cast<void>(read_start(file, 1'000'000)); }) == E_ABORT);
    CHECK(stream->bytes_read() == 5001 + 10 * 1000);
}

void test_search()
{
    using Matches = std::vector<std::uint32_t>;
    CHECK(find_all(L"abcABCabd", L"abc") == (Matches{0, 3}));
    CHECK(find_all(L"aaaa", L"AA") == (Matches{0, 2}));
    CHECK(find_all(L"x \x041F\x0420", L"\x043F\x0440") == (Matches{2}));
    CHECK(find_all(L"abc", L"").empty());

    // The same as looking at every place, also where parts of the query repeat.
    std::mt19937 random{1};
    const auto word = [&random](std::size_t length) {
        std::wstring text;
        while (text.size() < length) {
            text += L"aAb"[random() % 3];
        }
        return text;
    };
    for (int round = 0; round < 5000; ++round) {
        const std::wstring text = word(random() % 40);
        const std::wstring query = word(1 + random() % 6);
        Matches expected;
        for (std::size_t i = 0; i + query.size() <= text.size();) {
            const bool found = ::_wcsnicmp(text.c_str() + i, query.c_str(), query.size()) == 0;
            if (found) {
                expected.push_back(static_cast<std::uint32_t>(i));
            }
            i += found ? query.size() : 1;
        }
        CHECK(find_all(text, query) == expected);
    }

    // Every place nearly matches: this took a hundred times as long as the text is.
    const std::wstring text(8'000'000, L'a');
    const auto start = std::chrono::steady_clock::now();
    CHECK(find_all(text, std::wstring(199, L'a') + L'b').empty());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds{1500});
    CHECK(find_all(L"ab", L"abc").empty());

    TextSearch search;
    CHECK(search.status({}).empty());
    search.find(L"one two One", L"one");
    CHECK(search.from(0) == (TextRange{0, 3}) && search.from(1) == (TextRange{8, 11}));
    CHECK(search.from(9) == (TextRange{0, 3}));  // starts again
    CHECK(search.before(8) == (TextRange{0, 3}) && search.before(0) == (TextRange{8, 11}));
    CHECK(search.status({8, 11}) == L"2 of 2" && search.status({8, 10}) == L"2 found");
    search.find(L"text", L"none");
    CHECK(search.status({}) == L"No results");
}

void test_commands()
{
    CHECK(command_for({.key = L'C', .control = true}) == Command::copy);
    CHECK(command_for({.key = L'C'}) == Command::none);
    CHECK(command_for({.key = L'S'}) == Command::source);
    CHECK(command_for({.key = L'S', .control = true}) == Command::none);
    CHECK(command_for({.key = VK_F3}) == Command::next_match);
    CHECK(command_for({.key = VK_F3, .shift = true}) == Command::previous_match);
    CHECK(command_for({.key = VK_HOME, .control = true}) == command_for({.key = VK_HOME}));
}

// 1000 lines of 10 characters, each 10 x 20 DIPs.
class GridView final : public DocumentView {
public:
    GridView()
    {
        for (int line = 0; line < 1000; ++line) {
            text_ += L"two words\n";
        }
    }
    void attach_device(ID2D1RenderTarget&, const BrushSet&, const Theme&) override {}
    void detach_device() noexcept override {}
    double layout(float, float, double y) override { return y; }
    [[nodiscard]] DocumentSize size() const noexcept override { return {100.0, 20'000.0}; }
    void prepare(const Viewport&) override {}
    void paint(ID2D1RenderTarget&, const Viewport&, const Highlights&) const override {}
    [[nodiscard]] std::wstring_view text() override { return text_; }
    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        return static_cast<std::size_t>(y / 20.0) * 10 + static_cast<std::size_t>(x / 10.0);
    }
    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        return {static_cast<double>(position % 10) * 10.0, static_cast<double>(position / 10) * 20.0, 10.0F, 20.0F};
    }

private:
    std::wstring text_;
};

void test_page()
{
    const Surface surface{.size = {200, 100}, .dpi_scale = 2.0F};  // 100 x 50 DIPs
    Page page{std::make_unique<GridView>(), 1.0F};
    page.lay_out(surface);
    page.scroll_to(surface, -5.0, 1.0e9);
    CHECK(page.x() == 0.0 && page.y() == 19'950.0);
    page.scroll_to(surface, 50.0, 100.3);
    CHECK(page.x() == 0.0 && page.y() == 100.5);  // whole pixels

    page.scroll_to(surface, 0.0, 100.0);
    CHECK(page.position_under(surface, {20, 0}) == 51);
    CHECK(page.set_zoom(surface, 2.0F, {20, 40}));
    CHECK(page.position_under(surface, {20, 40}) == 61);  // still the same place
    CHECK(page.set_zoom(surface, 100.0F, {}) && page.zoom() == Page::max_zoom);
    CHECK(!page.set_zoom(surface, 200.0F, {}));
    page.set_zoom(surface, 1.0F, {});

    page.select(29, 14);
    CHECK(page.selection() == (TextRange{14, 29}) && page.caret() == 14);
    CHECK(page.selected_text() == L"words\r\ntwo words");
    CHECK(page.word_at(16) == (TextRange{14, 19}) && page.word_at(0) == (TextRange{0, 3}));

    page.scroll_to(surface, 0.0, 0.0);
    page.reveal(surface, {5000, 5003});
    const double y = page.y();
    CHECK(y < 10'000.0 && y + 50.0 >= 10'020.0);
    page.reveal(surface, {5000, 5003});
    CHECK(page.y() == y);  // already there

    // Something covers the top 42 DIPs, as the search box does. Every line can still get below it.
    for (const float zoom : {1.0F, 0.5F}) {
        page.set_zoom(surface, zoom, {});
        page.set_covered(42.0F);
        const double covered = 42.0 / static_cast<double>(zoom);
        const Surface larger{.size = {200, 200}, .dpi_scale = 2.0F};
        for (const std::size_t line : {0, 1, 2, 500, 998, 999, 0}) {
            page.reveal(larger, {line * 10, line * 10 + 3});
            const double top = static_cast<double>(line) * 20.0 - page.y();
            CHECK(top >= covered - 0.5 && top + 20.0 <= 100.0 / static_cast<double>(zoom) + 0.5);
        }
        page.set_covered(0.0F);
        page.scroll_to(larger, page.x(), page.y());
        CHECK(page.y() == 0.0);
    }

    const Page empty;
    CHECK(!empty.has_text() && empty.selected_text().empty() && !empty.link_under(surface, {}));
}

}  // namespace

void run_core_tests()
{
    test_decoding();
    test_streams();
    test_search();
    test_commands();
    test_page();
}

}  // namespace previewer::tests
