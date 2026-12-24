// Tests of decoding, streams, search, commands and pages.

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
#include <memory>
#include <string>
#include <vector>

namespace previewer::tests {
namespace {

void test_decoding()
{
    CHECK(decode_text(bytes_of("a\r\nb\rc\n")) == L"a\nb\nc\n");
    CHECK(decode_text(bytes_of("\xEF\xBB\xBF\xD0\x9F")) == L"\x041F");
    CHECK(decode_text(bytes_of("\xFF\xFEh\0i\0"s)) == L"hi");
    CHECK(decode_text(bytes_of("\xFE\xFF\0h\0i"s)) == L"hi");
    CHECK(decode_text(bytes_of("h\0e\0l\0l\0o\0"s)) == L"hello");
    CHECK(decode_text(bytes_of("ok\xD0")) == L"ok");  // cut in the middle of a character
    CHECK(!decode_text(bytes_of("\x7F""ELF\0\0\0\1\2\0\0\0\0"s)));
    CHECK(decode_text({}) == L"");
}

// Fails or gives little at a time, as streams of other programs may do.
class DifficultStream final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IStream> {
public:
    DifficultStream(std::string content, bool can_seek) : content_{std::move(content)}, can_seek_{can_seek} {}

    IFACEMETHODIMP Read(void* target, ULONG size, ULONG* received) noexcept override
    {
        const auto part = std::string_view{content_}.substr(std::min(position_, content_.size()), std::min<std::size_t>(size, 1000));
        std::ranges::copy(part, static_cast<char*>(target));
        position_ += part.size();
        *received = static_cast<ULONG>(part.size());
        return S_OK;
    }
    IFACEMETHODIMP Seek(LARGE_INTEGER offset, DWORD, ULARGE_INTEGER*) noexcept override
    {
        position_ = can_seek_ ? static_cast<std::size_t>(offset.QuadPart) : position_;
        return can_seek_ ? S_OK : E_NOTIMPL;
    }
    IFACEMETHODIMP Stat(STATSTG* stat, DWORD) noexcept override
    {
        *stat = STATSTG{};
        stat->cbSize.QuadPart = 5;  // wrong
        return S_OK;
    }
    IFACEMETHODIMP Write(const void*, ULONG, ULONG*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP SetSize(ULARGE_INTEGER) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Commit(DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Revert() noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Clone(IStream**) noexcept override { return E_NOTIMPL; }

private:
    std::string content_;
    std::size_t position_ = 0;
    bool can_seek_;
};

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
    }
}

void test_search()
{
    using Matches = std::vector<std::uint32_t>;
    CHECK(find_all(L"abcABCabd", L"abc") == (Matches{0, 3}));
    CHECK(find_all(L"aaaa", L"AA") == (Matches{0, 2}));
    CHECK(find_all(L"x \x041F\x0420", L"\x043F\x0440") == (Matches{2}));
    CHECK(find_all(L"abc", L"").empty());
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
    page.reveal(surface, {5000, 5003}, 0.0F);
    const double y = page.y();
    CHECK(y < 10'000.0 && y + 50.0 >= 10'020.0);
    page.reveal(surface, {5000, 5003}, 0.0F);
    CHECK(page.y() == y);  // already there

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
