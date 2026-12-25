// Tests of the preview window, with real messages on a desktop of its own.

#include "tests/difficult_stream.h"
#include "tests/test.h"
#include "highlight/language.h"
#include "core/error.h"
#include "core/preview_window.h"
#include "formats/format.h"
#include "formats/open_content.h"
#include "shell/preview_handler.h"
#include "views/markdown_document.h"
#include "views/views.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace previewer::tests {
namespace {

// All other keys count as released, whatever the user is typing meanwhile.
void hold_key(int key, bool down)
{
    std::array<BYTE, 256> keys{};
    keys[static_cast<std::size_t>(key)] = down ? 0x80 : 0;
    ::SetKeyboardState(keys.data());
}

bool press(PreviewWindow& window, UINT key, int modifier = 0)
{
    if (modifier != 0) {
        hold_key(modifier, true);
    }
    const bool handled = window.handle_key(key);
    if (modifier != 0) {
        hold_key(modifier, false);
    }
    return handled;
}

[[nodiscard]] std::wstring clipboard_text()
{
    std::wstring text;
    if (::OpenClipboard(nullptr) != FALSE) {
        if (const HANDLE data = ::GetClipboardData(CF_UNICODETEXT); data != nullptr) {
            text = static_cast<const wchar_t*>(::GlobalLock(data));
            ::GlobalUnlock(data);
        }
        ::CloseClipboard();
    }
    return text;
}

[[nodiscard]] HWND search_edit(const PreviewWindow& window) noexcept
{
    const HWND bar = ::FindWindowExW(window.handle(), nullptr, L"PreviewerSearchBar", nullptr);
    return bar != nullptr ? ::FindWindowExW(bar, nullptr, L"EDIT", nullptr) : nullptr;
}

void test_selection(PreviewWindow& window)
{
    const auto mouse = [&window](UINT message, int x, int y, WPARAM keys = MK_LBUTTON) {
        ::SendMessageW(window.handle(), message, keys, MAKELPARAM(x, y));
    };
    const std::string source = "alpha beta\r\n\tgamma\r\n\r\n" + std::string(2500, 'x') + "\r\nend";
    const std::wstring wide{source.begin(), source.end()};
    window.show(preview_of(L"a.cpp", source));
    CHECK(window.selected_text().empty());
    CHECK(!press(window, 'C', VK_CONTROL));
    CHECK(press(window, 'A', VK_CONTROL));
    CHECK(window.selected_text() == wide);  // no line numbers, no breaks inside the long line
    CHECK(press(window, 'C', VK_CONTROL));
    CHECK(clipboard_text() == wide);
    CHECK(press(window, VK_ESCAPE));
    CHECK(window.selected_text().empty());
    CHECK(!press(window, VK_ESCAPE));

    mouse(WM_LBUTTONDBLCLK, 60, 15);
    mouse(WM_LBUTTONUP, 60, 15);
    CHECK(window.selected_text() == L"alpha");
    mouse(WM_LBUTTONDOWN, 1, 15);
    mouse(WM_MOUSEMOVE, 590, 32);
    CHECK(window.selected_text() == L"alpha beta\r\n\tgamma");
    mouse(WM_LBUTTONUP, 590, 32);
    mouse(WM_MOUSEMOVE, 1, 15);
    CHECK(window.selected_text() == L"alpha beta\r\n\tgamma");
    mouse(WM_LBUTTONDOWN, 590, 15, MK_LBUTTON | MK_SHIFT);
    mouse(WM_LBUTTONUP, 590, 15, MK_SHIFT);
    CHECK(window.selected_text() == L"alpha beta");
    mouse(WM_LBUTTONDOWN, 60, 15);
    mouse(WM_LBUTTONUP, 60, 15);
    CHECK(window.selected_text().empty());
    CHECK(!press(window, 'C', VK_CONTROL));
    CHECK(clipboard_text() == wide);

    const auto as_source = [](const std::wstring&, bool, const std::shared_ptr<Graphics>&) { return nullptr; };
    window.show(open_text(Language::cpp, FileContent{bytes_of("cut"), true}, as_source)(Graphics::shared()));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"cut");

    window.show(preview_of(L"a.md", "# T *i*\n\n- a\n- b\n\n|x|y|\n|-|-|\n|1|2|\n\n---\n\n```c\nint a;\nb\n```\n"));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"T i\r\na\r\nb\r\nx\ty\r\n1\t2\r\nint a;\r\nb");
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    mouse(WM_LBUTTONDOWN, 1, 1);
    mouse(WM_MOUSEMOVE, 590, 390);
    CHECK(window.selected_text() == L"T i\r\na\r\nb\r\nx\ty\r\n1\t2\r\nint a;\r\nb");
    mouse(WM_LBUTTONUP, 590, 390);
}

void test_search_box(PreviewWindow& window)
{
    window.show(preview_of(L"a.cpp", "one two\nTwo\nthree TWO x"));
    ::SendMessageW(window.handle(), WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(85, 15));
    ::SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(85, 15));
    CHECK(window.selected_text() == L"two");
    CHECK(press(window, 'F', VK_CONTROL));
    const HWND edit = search_edit(window);
    CHECK(edit != nullptr);
    std::array<wchar_t, 16> query{};
    ::GetWindowTextW(edit, query.data(), static_cast<int>(query.size()));
    CHECK(std::wstring{query.data()} == L"two");
    CHECK(::GetFocus() == edit);
    CHECK(window.selected_text() == L"two");
    ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(window.selected_text() == L"Two");
    ::SendMessageW(edit, WM_KEYDOWN, VK_F3, 0);
    CHECK(window.selected_text() == L"TWO");
    ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(window.selected_text() == L"two");  // starts again
    press(window, VK_F3, VK_SHIFT);
    CHECK(window.selected_text() == L"TWO");

    ::SetWindowTextW(edit, L"nothing");
    CHECK(window.selected_text().empty());
    ::SetWindowTextW(edit, L"THREE");
    CHECK(window.selected_text() == L"three");
    CHECK(press(window, VK_ESCAPE));
    CHECK(search_edit(window) == nullptr);
    CHECK(::GetFocus() == window.handle());
    CHECK(window.selected_text() == L"three");
    CHECK(press(window, VK_F3));  // searches for the last text again
    CHECK(search_edit(window) != nullptr);
    CHECK(window.selected_text() == L"three");
    press(window, VK_ESCAPE);
}

void repaint(const PreviewWindow& window)
{
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
}

void test_table_view(PreviewWindow& window)
{
    std::string csv = "name,\"long name, quoted\",number\n";
    for (int i = 1; i <= 2000; ++i) {
        csv += "row " + std::to_string(i) + ",x," + std::to_string(i) + "\n";
    }
    window.show(preview_of(L"a.csv", csv));
    repaint(window);
    const auto click = [&window](int x, int y) {
        ::SendMessageW(window.handle(), WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(x, y));
        ::SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(x, y));
        return window.selected_text();
    };
    CHECK(click(70, 10) == L"name");
    CHECK(click(60, 35) == L"row");
    press(window, VK_NEXT);
    press(window, VK_NEXT);
    repaint(window);
    CHECK(click(70, 10) == L"name");  // stays in place
    CHECK(press(window, 'F', VK_CONTROL));
    ::SetWindowTextW(search_edit(window), L"row 1999");
    repaint(window);
    CHECK(window.selected_text() == L"row 1999");
    CHECK(::GetScrollPos(window.handle(), SB_VERT) > 10'000);
    press(window, VK_ESCAPE);
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"name\tlong name, quoted\tnumber\r\nrow 1\tx\t1\r\n"));
    CHECK(press(window, 'S'));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"name,\"long name"));
}

void test_outline_panel(PreviewWindow& window)
{
    const auto list = [&window] {
        const HWND panel = ::FindWindowExW(window.handle(), nullptr, L"PreviewerOutline", nullptr);
        return panel != nullptr ? ::FindWindowExW(panel, nullptr, L"LISTBOX", nullptr) : nullptr;
    };
    const auto choose = [&list](WPARAM index) {
        ::SendMessageW(list(), LB_SETCURSEL, index, 0);
        ::SendMessageW(::GetParent(list()), WM_COMMAND, MAKEWPARAM(0, LBN_SELCHANGE), 0);
    };
    std::string markdown = "## One\n";
    for (int i = 0; i < 200; ++i) {
        markdown += "\ntext\n";
    }
    markdown += "\n### Two\n" + markdown;
    window.show(preview_of(L"a.md", markdown));
    CHECK(press(window, 'O'));
    CHECK(list() != nullptr);
    CHECK(::GetFocus() == list());
    CHECK(::SendMessageW(list(), LB_GETCOUNT, 0, 0) == 3);
    CHECK(::SendMessageW(list(), LB_GETITEMDATA, 1, 0) == 1);
    choose(1);
    const int two = ::GetScrollPos(window.handle(), SB_VERT);
    CHECK(two > 1000);
    CHECK(press(window, 'S'));  // the source has the same headings
    CHECK(::SendMessageW(list(), LB_GETCOUNT, 0, 0) == 3);
    choose(2);
    CHECK(::GetScrollPos(window.handle(), SB_VERT) > 1000);
    CHECK(press(window, VK_ESCAPE));
    CHECK(list() == nullptr);
    CHECK(::GetFocus() == window.handle());
    window.show(preview_of(L"a.cpp", "int a;"));
    CHECK(press(window, 'O'));
    choose(0);  // "(nothing found)"
    window.show(preview_of(L"a.txt", "text"));
    CHECK(list() == nullptr);
    CHECK(!press(window, 'O'));
}

void test_source_view(PreviewWindow& window)
{
    const auto scroll_position = [&window] { return ::GetScrollPos(window.handle(), SB_VERT); };
    std::string markdown = "# Title\n";
    for (int i = 0; i < 300; ++i) {
        markdown += "\nline *" + std::to_string(i) + "*\n";
    }
    window.show(preview_of(L"a.md", markdown));
    press(window, VK_NEXT);
    press(window, VK_NEXT);
    const int formatted = scroll_position();
    CHECK(formatted > 0);
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == 0);
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"# Title\r\n"));
    press(window, VK_NEXT);
    const int source = scroll_position();
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == formatted);
    CHECK(window.selected_text().empty());
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == source);

    window.show(preview_of(L"a.svg", "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'><rect/></svg>"));
    CHECK(!press(window, 'F', VK_CONTROL));
    CHECK(!press(window, 'A', VK_CONTROL));
    CHECK(press(window, 'S'));
    CHECK(press(window, 'F', VK_CONTROL));
    CHECK(press(window, 'S'));  // no text to search in: closes the search box
    CHECK(search_edit(window) == nullptr);
    window.show(preview_of(L"a.json", "[{\"a\":\"" + std::string(100, 'x') + "\"}]"));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"[\r\n  {\r\n    \"a\": \"xx"));
    CHECK(press(window, 'S'));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"[{\"a\":\"xx"));
    window.show(preview_of(L"a.bin", "MZ\0\1\2\3\4\5\6"s));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"4D 5A 00 01 02 03 04 05  06 "));
    CHECK(!press(window, 'S'));
    window.show(preview_of(L"a.psd", "not an image"));
    // Shows the bytes as soon as the worker has given up.
    const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (!press(window, 'A', VK_CONTROL) && std::chrono::steady_clock::now() < stop) {
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::DispatchMessageW(&message);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(window.selected_text().starts_with(L"6E 6F 74"));
    for (const auto* name : {L"a.qoi", L"a.bin", L"a.svg", L"a.csv", L"a.c"}) {
        const auto empty = preview_of(name, "");  // a message, not a dump without bytes
        CHECK(empty.view && empty.view->text().empty());
        CHECK(!empty.make_source);
    }
    window.show(preview_of(L"a.c", "int a;"));
    CHECK(!press(window, 'S'));
}

// Opens the menu and presses the letter of a command. A timer closes a menu that stays open.
void choose_in_menu(PreviewWindow& window, wchar_t letter)
{
    const auto timer = ::SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR, DWORD) { ::EndMenu(); });
    ::PostMessageW(window.handle(), WM_CHAR, static_cast<WPARAM>(letter), 0);
    ::SendMessageW(window.handle(), WM_CONTEXTMENU, 0, MAKELPARAM(-1, -1));
    ::KillTimer(nullptr, timer);
    ::EndMenu();
}

// Draws in the background and fails after a while.
class FailingView final : public DocumentView {
public:
    void attach_device(ID2D1RenderTarget&, const BrushSet&, const Theme&) override {}
    void detach_device() noexcept override {}
    double layout(float, float, double y) override { return y; }
    [[nodiscard]] DocumentSize size() const noexcept override { return {}; }
    void prepare(const Viewport&) override {}
    void paint(ID2D1RenderTarget&, const Viewport&, const Highlights&) const override {}
    [[nodiscard]] bool is_busy() const noexcept override { return true; }
    Progress poll() override { return ++polls_ < 5 ? Progress::none : Progress::failed; }

private:
    int polls_ = 0;
};

// A view that fails gives way to the source.
void test_late_fonts(HWND parent)
{
    const auto graphics = std::make_shared<Graphics>();
    const auto wait = [](std::chrono::milliseconds time) {
        MSG message{};
        for (const auto stop = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < stop;) {
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
                ::DispatchMessageW(&message);
            }
            ::Sleep(1);
        }
    };
    int loads = 0;
    const auto load = [&loads] {
        ++loads;
        return preview_of(L"a.txt", "late text");
    };
    const auto open = [&] {
        auto window = std::make_unique<PreviewWindow>(parent, RECT{0, 0, 600, 400}, graphics,
                                                      RGB(255, 255, 255));
        window->show_later(load);
        return window;
    };
    const auto is_loaded = [](const PreviewWindow& window) {
        return ::SendMessageW(window.handle(), PreviewWindow::is_loaded, 0, 0) != 0;
    };
    const auto still_open = open();
    auto window = open();
    CHECK(!press(*window, VK_DOWN) && !press(*window, 'F', VK_CONTROL) && !press(*window, 'S'));
    window->set_host_background(RGB(0, 0, 0));
    window->set_bounds(RECT{0, 0, 300, 200});
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 0 && !is_loaded(*window));
    window.reset();  // closed before anything was shown
    graphics->load_fonts();
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 1 && is_loaded(*still_open));
    window = open();
    window->show(preview_of(L"b.txt", "other"));  // replaces what was waiting
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 1);
    press(*window, 'A', VK_CONTROL);
    CHECK(window->selected_text() == L"other");
}

void test_settings(HWND parent)
{
    constexpr wchar_t key[] = L"Software\\PreviewerTest-Settings";
    const auto open = [&] {
        return std::make_unique<PreviewWindow>(parent, RECT{0, 0, 600, 400}, Graphics::shared(),
                                               RGB(255, 255, 255), Settings{key});
    };
    CHECK(Settings{}.zoom() == 1.0F && !Settings{}.dark_canvas());
    auto window = open();
    window->show(preview_of(L"a.md", "# A"));
    CHECK(window->zoom() == 1.0F);
    press(*window, VK_ADD, VK_CONTROL);
    window = open();
    window->show(preview_of(L"b.txt", "text"));
    CHECK(window->zoom() > 1.09F && window->zoom() < 1.11F);
    // Pictures start as large as the window and do not change the zoom of text.
    window->show(preview_of(L"a.svg", "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>"));
    CHECK(window->zoom() == 1.0F);
    press(*window, VK_ADD, VK_CONTROL);
    CHECK(press(*window, 'B'));
    CHECK(Settings{key}.dark_canvas());
    CHECK(press(*window, 'S'));
    CHECK(window->zoom() > 1.09F && window->zoom() < 1.11F);
    CHECK(!press(*window, 'B'));
    press(*window, '0', VK_CONTROL);
    CHECK(Settings{key}.zoom() == 1.0F);
    Settings{key}.set_zoom(5000.0F);
    window->show(preview_of(L"b.txt", "text"));
    CHECK(window->zoom() == 8.0F);
    window.reset();
    CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, key) == ERROR_SUCCESS);
}

// Long enough for the timer that makes the watchers.
void deliver_messages()
{
    const auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start < std::chrono::milliseconds{100}) {
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::DispatchMessageW(&message);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
}

void test_theme_choice(HWND parent)
{
    if (system_uses_high_contrast()) {
        return;  // it comes before every choice
    }
    constexpr COLORREF white = RGB(255, 255, 255);
    constexpr COLORREF black = RGB(0, 0, 0);
    // Explorer asks for white in dark mode too.
    CHECK(make_theme(white, ThemeChoice::windows).dark == make_theme(std::nullopt, ThemeChoice::windows).dark);
    CHECK(make_theme(black, ThemeChoice::windows).dark == make_theme(std::nullopt, ThemeChoice::windows).dark);
    CHECK(make_theme(white, ThemeChoice::dark).dark && !make_theme(black, ThemeChoice::light).dark);
    CHECK(to_colorref(make_theme(white, ThemeChoice::dark)[ThemeColor::background]) != white);
    CHECK(to_colorref(make_theme(RGB(9, 9, 9), ThemeChoice::dark)[ThemeColor::background]) == RGB(9, 9, 9));

    constexpr wchar_t key[] = L"Software\\PreviewerTest-Theme";
    const auto open = [&](Settings settings) {
        auto window = std::make_unique<PreviewWindow>(parent, RECT{0, 0, 600, 400}, Graphics::shared(), white,
                                                      std::move(settings));
        window->show(preview_of(L"a.md", "# A"));
        return window;
    };
    CHECK(!Settings{}.theme() && Settings{key}.theme() == ThemeChoice::windows);
    const auto first = open(Settings{key});
    const auto second = open(Settings{key});
    const auto forgetful = open(Settings{});
    deliver_messages();
    const bool windows_dark = make_theme(std::nullopt, ThemeChoice::windows).dark;
    CHECK(first->is_dark() == windows_dark && !forgetful->is_dark());
    CHECK(press(*first, 'T'));
    CHECK(first->is_dark() != windows_dark);
    CHECK(Settings{key}.theme() == (windows_dark ? ThemeChoice::light : ThemeChoice::dark));
    deliver_messages();
    CHECK(second->is_dark() != windows_dark);  // an open preview follows
    CHECK(open(Settings{key})->is_dark() != windows_dark);
    CHECK(press(*forgetful, 'T'));
    deliver_messages();
    CHECK(forgetful->is_dark());

    // What Windows sends after a change of its settings.
    Settings{key}.set_theme(ThemeChoice::windows);
    HWND watcher = nullptr;
    while ((watcher = ::FindWindowExW(nullptr, watcher, L"PreviewerThemeWatcher", nullptr)) != nullptr) {
        if (::GetWindowThreadProcessId(watcher, nullptr) == ::GetCurrentThreadId()) {
            ::SendMessageW(watcher, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"));
        }
    }
    deliver_messages();
    CHECK(first->is_dark() == windows_dark && second->is_dark() == windows_dark);
    Settings{key}.set_theme(static_cast<ThemeChoice>(77));
    CHECK(Settings{key}.theme() == ThemeChoice::windows);
    CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, key) == ERROR_SUCCESS);
}

void test_failing_view(PreviewWindow& window)
{
    window.show(Preview{.view = std::make_unique<FailingView>(), .make_source = [] {
                            return make_text_view(L"source", Language::html, false, Graphics::shared());
                        }});
    const auto select_all = [&window] {
        hold_key(VK_CONTROL, true);
        window.handle_key(L'A');
        hold_key(VK_CONTROL, false);
        return window.selected_text();
    };
    CHECK(select_all().empty());
    const auto start = std::chrono::steady_clock::now();
    while (select_all().empty() && std::chrono::steady_clock::now() - start < std::chrono::seconds{5}) {
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::DispatchMessageW(&message);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(select_all() == L"source");
    window.handle_key(L'S');  // there is nothing to go back to
    CHECK(select_all() == L"source");
}

// Fails to paint a number of times.
class BadPainter final : public DocumentView {
public:
    BadPainter(int failures, bool in_paint, int& paints) : failures_{failures}, in_paint_{in_paint}, paints_{&paints} {}

    void attach_device(ID2D1RenderTarget&, const BrushSet&, const Theme&) override {}
    void detach_device() noexcept override {}
    double layout(float, float, double y) override { return y; }
    [[nodiscard]] DocumentSize size() const noexcept override { return {}; }
    void prepare(const Viewport&) override
    {
        ++*paints_;
        fail_if(!in_paint_);
    }
    void paint(ID2D1RenderTarget&, const Viewport&, const Highlights&) const override { fail_if(in_paint_); }

private:
    void fail_if(bool here) const
    {
        if (here && *paints_ <= failures_) {
            throw HResultError{E_OUTOFMEMORY};
        }
    }

    int failures_;
    bool in_paint_;
    int* paints_;
};

// One failure is tried again, then the source takes over, and then a message.
void test_paint_errors(PreviewWindow& window)
{
    const auto paint = [&window] {
        for (int i = 0; i < 10; ++i) {
            ::SendMessageW(window.handle(), WM_PAINT, 0, 0);  // no window is visible on the desktop of the tests
        }
    };
    for (const bool in_paint : {false, true}) {
        const auto open = [&](int failures, bool has_source) {
            int paints = 0;
            Preview preview{.view = std::make_unique<BadPainter>(failures, in_paint, paints)};
            if (has_source) {
                preview.make_source = [] { return make_text_view(L"source", Language::html, false, Graphics::shared()); };
            }
            window.show(std::move(preview));
            paint();
            press(window, 'A', VK_CONTROL);
            const std::wstring text = window.selected_text();
            const auto content = static_cast<Content>(::SendMessageW(window.handle(), PreviewWindow::is_loaded, 0, 0));
            CHECK((content == Content::message) == (failures > 1 && !has_source));
            CHECK((content == Content::source) == (failures > 1 && has_source));
            window.show(preview_of(L"a.txt", "next"));
            paint();
            press(window, 'A', VK_CONTROL);
            CHECK(window.selected_text() == L"next");
            return std::pair{paints, text};
        };
        CHECK(open(1, true) == std::pair(10, std::wstring{}));
        CHECK(open(100, true) == std::pair(2, std::wstring{L"source"}));
        CHECK(open(100, false) == std::pair(2, std::wstring{}));
    }
}

void test_context_menu(PreviewWindow& window)
{
    window.show(preview_of(L"a.md", "# Title"));
    choose_in_menu(window, L'C');  // nothing is selected, so the command is disabled
    choose_in_menu(window, L'A');
    CHECK(window.selected_text() == L"Title");
    choose_in_menu(window, L'C');
    CHECK(clipboard_text() == L"Title");
    choose_in_menu(window, L'F');
    CHECK(search_edit(window) != nullptr);
    choose_in_menu(window, L'S');
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"# Title");

    MSG key{.hwnd = window.handle(), .message = WM_KEYDOWN, .wParam = VK_APPS};
    CHECK(window.translate(key));
    MSG posted{};
    CHECK(::PeekMessageW(&posted, window.handle(), WM_CONTEXTMENU, WM_CONTEXTMENU, PM_REMOVE) == FALSE);
    key.message = WM_KEYUP;
    CHECK(window.translate(key));
    CHECK(::PeekMessageW(&posted, window.handle(), WM_CONTEXTMENU, WM_CONTEXTMENU, PM_REMOVE) != FALSE);
}

// Some hosts dispatch a key although translate() has handled it, as prevhost.exe does, others do not.
void test_keys_from_hosts(PreviewWindow& window)
{
    for (const bool always_dispatches : {false, true}) {
        const auto type = [&](HWND target, WPARAM key) {
            ::PostMessageW(target, WM_KEYDOWN, key, 1);
            ::PostMessageW(target, WM_KEYUP, key, static_cast<LPARAM>(0xC0000001));
            MSG message{};
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
                const bool is_key = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
                const bool is_done = is_key && window.translate(message);
                if (!is_done || always_dispatches) {
                    ::TranslateMessage(&message);
                    ::DispatchMessageW(&message);
                }
            }
        };
        const auto query = [&] {
            std::array<wchar_t, 16> text{};
            ::GetWindowTextW(search_edit(window), text.data(), static_cast<int>(text.size()));
            return std::wstring{text.data()};
        };
        window.show(preview_of(L"a.md", "# abba"));
        type(window.handle(), 'S');  // twice would show the document again
        type(window.handle(), VK_F3);
        REQUIRE(search_edit(window) != nullptr);
        for (const wchar_t key : {L'A', L'B', L'B', L'A'}) {
            type(search_edit(window), key);
        }
        CHECK(equals_ignore_case(query(), L"abba"));
        type(search_edit(window), VK_BACK);
        CHECK(equals_ignore_case(query(), L"abb"));
        type(search_edit(window), VK_ESCAPE);
        CHECK(search_edit(window) == nullptr);
        press(window, 'A', VK_CONTROL);
        CHECK(window.selected_text() == L"# abba");
    }
}

void report_search_speed(PreviewWindow& window)
{
    std::string source;
    while (source.size() < 10'000'000) {
        source += "static const std::vector<int> values = compute(42, \"text\"); // note\n";
    }
    window.show(preview_of(L"a.cpp", source + "unique_name"));
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    press(window, 'F', VK_CONTROL);
    for (const wchar_t* query : {L"s", L"unique_name"}) {
        const auto start = std::chrono::steady_clock::now();
        ::SetWindowTextW(search_edit(window), query);
        ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
        std::printf("Search for \"%ls\" in 10 MB: %.0f ms\n", query, time.count());
        CHECK(window.selected_text() == query);
    }
}

// At a high zoom a page can be shorter than what two pages usually have in common.
void test_pages_at_high_zoom(HWND parent)
{
    std::string lines;
    for (int i = 0; i < 100; ++i) {
        lines += std::string(200, 'x') + "\n";
    }
    const auto graphics = Graphics::shared();
    for (const int side : {190, 320, 328, 700}) {  // 24, 40, 41 and 88 units, without the scroll bars
        PreviewWindow window{parent, RECT{0, 0, side, side}, graphics, RGB(255, 255, 255), Settings{}};
        window.show(preview_of(L"a.txt", lines));
        ::SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, 30 * WHEEL_DELTA), 0);
        const auto position = [&window](int bar) {
            SCROLLINFO info{};
            info.cbSize = sizeof(info);
            info.fMask = SIF_POS;
            ::GetScrollInfo(window.handle(), bar, &info);
            return info.nPos;
        };
        press(window, VK_NEXT);
        const int first = position(SB_VERT);
        CHECK(first > side / 3 && first < side);
        press(window, VK_NEXT);
        CHECK(position(SB_VERT) > first);
        press(window, VK_PRIOR);
        CHECK(std::abs(position(SB_VERT) - first) <= 1);
        for (const auto& [message, bar] : {std::pair{WM_VSCROLL, SB_VERT}, std::pair{WM_HSCROLL, SB_HORZ}}) {
            const int before = position(bar);
            ::SendMessageW(window.handle(), message, SB_PAGEDOWN, 0);
            const int after = position(bar);
            CHECK(after > before && after < before + side);
            ::SendMessageW(window.handle(), message, SB_PAGEUP, 0);
            CHECK(std::abs(position(bar) - before) <= 1);
        }
    }
}

// The worker reads the pictures inside a document. The view goes on without them until they are ready.
void test_embedded_images()
{
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAUAAAAFCAYAAACNbyblAAAAHElEQVQI12P4//8/w38GIAXDIBKE0DHxgljNBAAO9TXL0Y4OHwAAAABJRU5ErkJggg==";
    const auto open = [](const std::string& text) {
        auto view = preview_of(L"a.md", text).view;
        view->layout(600.0F, 400.0F, 0.0);
        const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds{10};
        while (view->is_busy() && std::chrono::steady_clock::now() < stop) {
            if (view->poll() == DocumentView::Progress::resized) {
                view->layout(600.0F, 400.0F, 0.0);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{2});
        }
        CHECK(!view->is_busy());
        return view;
    };
    const auto end_of = [](DocumentView& view) {
        while (view.continue_layout(std::chrono::steady_clock::now() + std::chrono::seconds{1})) {
        }
        static_cast<void>(view.settle(0.0));
        return view.locate(view.text().size()).y;
    };

    const std::string image = "![Dot](data:image/png;base64," + png + ")\n\n";
    const auto shown = open(image + "end");
    const auto failed = open("![Dot](data:image/png;base64,AAAA)\n\nend");
    CHECK(end_of(*failed) > end_of(*shown) + 5.0);  // a line of text is higher than the five pixels
    CHECK(!open("![](data:image/png;base64,AAAA)")->is_busy());

    // The caption stays part of the text, whether the picture is in its place or not.
    for (const std::string& source : {image, std::string{"![Dot](data:image/png;base64,AAAA)\n\n"}}) {
        auto opened = preview_of(L"a.md", "first\n\n" + source + "end").view;
        const std::wstring before{opened->text()};
        CHECK(before == L"first\nDot\nend");
        opened = open("first\n\n" + source + "end");
        CHECK(opened->text() == before);
        const std::size_t caption = before.find(L"Dot");
        const DocumentRect place = opened->locate(caption);
        CHECK(place.y > opened->locate(0).y + 10.0 && place.y < opened->locate(before.size()).y);
        const double middle = place.y + static_cast<double>(place.height) / 2.0;
        CHECK(opened->position_at(0.0, middle) == caption);
        CHECK(opened->position_at(500.0, middle) == caption + 3);
    }

    // Defer every image, even when the worker finishes before the first layout.
    constexpr int image_count = 40;
    std::string many;
    for (int i = 0; i < image_count; ++i) {
        many += image;
    }
    many += "end\n";
    auto view = make_document_view(parse_markdown(std::wstring(many.begin(), many.end())), Graphics::shared(),
                                   std::chrono::milliseconds{0});
    view->layout(600.0F, 400.0F, 0.0);
    double y = end_of(*view);
    CHECK(view->is_busy());
    int resized = 0;
    const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (view->is_busy() && std::chrono::steady_clock::now() < stop) {
        if (view->poll() == DocumentView::Progress::resized) {
            ++resized;
            const double before = y;
            y = view->settle(y);
            CHECK(y < before);  // the five-pixel picture replaced its taller caption
            CHECK(std::abs(y - end_of(*view)) < 0.01);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{2});
    }
    CHECK(!view->is_busy());
    CHECK(resized == image_count);
    CHECK(std::abs(end_of(*view) - end_of(*open(many))) < 0.01);
}

// Only what is in view may be laid out at once, wherever that is in a long document.
void test_long_markdown(HWND parent)
{
    std::string text = "# Start\n\n";
    for (int i = 0; i < 40'000; ++i) {
        text += "A row with **strong** text " + std::string(static_cast<std::size_t>(i % 7) * 40, 'x') + ".\n\n";
        text += i % 10'000 == 5'000 ? "## Section " + std::to_string(i) + "\n\n" : "";
    }
    text += "## Last section\n\n[up](#section-15000) The end.";
    PreviewWindow window{parent, RECT{0, 0, 600, 400}, Graphics::shared(), RGB(255, 255, 255), Settings{}};
    window.show(preview_of(L"a.md", text));

    const auto position = [&window] { return ::GetScrollPos(window.handle(), SB_VERT); };
    const auto last_position = [&window] {
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_RANGE | SIF_PAGE;
        ::GetScrollInfo(window.handle(), SB_VERT, &info);
        return info.nMax + 1 - static_cast<int>(info.nPage);
    };
    // The text of the first line in view.
    const auto top_line = [&window] {
        const LPARAM corner = MAKELPARAM(300, 12);
        ::SendMessageW(window.handle(), WM_LBUTTONDOWN, 0, corner);
        ::SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(300, 60));
        return window.selected_text();
    };
    auto slowest = std::chrono::steady_clock::duration{};
    const auto timed = [&slowest](auto action) {
        const auto start = std::chrono::steady_clock::now();
        action();
        slowest = std::max(slowest, std::chrono::steady_clock::now() - start);
    };
    const auto go_on = [&](int slices) {
        for (int i = 0; i < slices; ++i) {
            timed([&window] { ::SendMessageW(window.handle(), WM_TIMER, 1, 0); });
        }
    };

    timed([&window] { press(window, VK_END); });
    CHECK(position() > 500'000 && std::abs(position() - last_position()) <= 1);
    for (const int width : {500, 620, 450, 600}) {
        timed([&] { window.set_bounds(RECT{0, 0, width, 400}); });
        CHECK(std::abs(position() - last_position()) <= 1);
        go_on(3);
        CHECK(std::abs(position() - last_position()) <= 1);  // the estimates above have changed
    }
    // A match in the middle stays where it is while the rest is laid out.
    press(window, 'F', VK_CONTROL);
    timed([&window] { ::SetWindowTextW(search_edit(window), L"Section 25000"); });
    CHECK(window.selected_text() == L"Section 25000");
    ::SendMessageW(search_edit(window), WM_KEYDOWN, VK_ESCAPE, 0);
    MSG message{};
    while (::PeekMessageW(&message, window.handle(), WM_APP, WM_APP + 100, PM_REMOVE) != FALSE) {
        ::DispatchMessageW(&message);
    }
    const std::wstring before = top_line();
    CHECK(!before.empty());
    go_on(400);
    CHECK(top_line() == before);
    CHECK(slowest < std::chrono::milliseconds{250});
    std::printf("Slowest step in 80000 lines of Markdown: %.0f ms\n",
                std::chrono::duration<double, std::milli>(slowest).count());
}

// "End" stays at the end while pictures arrive, until the user moves.
void test_end_while_loading(HWND parent)
{
    const std::string png = "iVBORw0KGgoAAAANSUhEUgAAAAUAAAAFCAYAAACNbyblAAAAHElEQVQI12P4//8/w38GIAXDIBKE0DHxgljNBAAO9TXL0Y4OHwAAAABJRU5ErkJggg==";
    std::string text;
    for (int i = 0; i < 30; ++i) {
        text += "Line\n\n![Dot](data:image/png;base64," + png + ")\n\n";
    }
    for (const bool moves : {false, true}) {
        PreviewWindow window{parent, RECT{0, 0, 600, 400}, Graphics::shared(), RGB(255, 255, 255), Settings{}};
        window.show(preview_of(L"a.md", text + "end"));
        press(window, VK_END);
        if (moves) {
            press(window, VK_PRIOR);
        }
        const auto stop = std::chrono::steady_clock::now() + std::chrono::milliseconds{1500};
        while (std::chrono::steady_clock::now() < stop) {
            MSG message{};
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
                ::DispatchMessageW(&message);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        const int before = ::GetScrollPos(window.handle(), SB_VERT);
        press(window, VK_END);
        const int after = ::GetScrollPos(window.handle(), SB_VERT);
        CHECK(moves ? before < after - 100 : before == after);
    }
}

// Explorer can close a preview from within any call to the stream of the file.
void test_closing_while_opening(HWND parent)
{
    constexpr RECT bounds{0, 0, 600, 400};
    const auto open = [&](int closing_call) {
        const auto handler = Microsoft::WRL::Make<PreviewHandler>(handler_classes.front());
        const auto stream = Microsoft::WRL::Make<DifficultStream>("int a;", true);
        stream->on_call(closing_call, [&handler] { handler->Unload(); });
        CHECK(handler->Initialize(stream.Get(), STGM_READ) == S_OK);
        CHECK(handler->SetWindow(parent, &bounds) == S_OK);
        CHECK(handler->DoPreview() == S_OK);
        HWND window = nullptr;
        const bool has_window = handler->GetWindow(&window) == S_OK;
        CHECK(handler->Unload() == S_OK);
        return has_window;
    };
    CHECK(open(0));
    for (int call = 1; call <= 4; ++call) {
        CHECK(!open(call));
    }

    // Another file instead: the first one must not replace it.
    const auto handler = Microsoft::WRL::Make<PreviewHandler>(handler_classes.front());
    const auto first = Microsoft::WRL::Make<DifficultStream>("int a;", true);
    const auto second = Microsoft::WRL::Make<DifficultStream>("int b;", true);
    HWND window = nullptr;
    first->on_call(3, [&] {
        handler->Unload();
        handler->Initialize(second.Get(), STGM_READ);
        handler->DoPreview();
        handler->GetWindow(&window);
    });
    CHECK(handler->Initialize(first.Get(), STGM_READ) == S_OK);
    CHECK(handler->SetWindow(parent, &bounds) == S_OK);
    CHECK(handler->DoPreview() == S_OK);
    HWND shown = nullptr;
    CHECK(handler->GetWindow(&shown) == S_OK && shown == window);
}

// Runs on a window station of its own: the user's clipboard, focus and screen stay as they are.
void test_window()
{
    const HWINSTA original = ::GetProcessWindowStation();
    const HWINSTA station = ::CreateWindowStationW(nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(station != nullptr);
    if (station == nullptr) {
        return;
    }
    const bool is_isolated = ::SetProcessWindowStation(station) != FALSE;
    CHECK(is_isolated);
    if (!is_isolated) {
        ::CloseWindowStation(station);
        return;  // or this would use the clipboard of the user
    }
    const HDESK desktop = ::CreateDesktopW(L"tests", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    std::thread{[desktop] {
        const bool has_desktop = desktop != nullptr && ::SetThreadDesktop(desktop) != FALSE;
        CHECK(has_desktop);
        if (!has_desktop) {
            return;
        }
        const HRESULT result = guarded([] {
            const HWND parent = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_VISIBLE, 0, 0, 600, 400, nullptr,
                                                  nullptr, nullptr, nullptr);
            CHECK(parent != nullptr);
            hold_key(VK_SHIFT, false);
            {
                PreviewWindow window{parent, RECT{0, 0, 600, 400}, Graphics::shared(), RGB(255, 255, 255)};
                test_selection(window);
                test_search_box(window);
                test_source_view(window);
                test_table_view(window);
                test_outline_panel(window);
                test_failing_view(window);
                test_paint_errors(window);
                test_context_menu(window);
                test_keys_from_hosts(window);
                report_search_speed(window);
            }
            test_settings(parent);
            test_theme_choice(parent);
            test_late_fonts(parent);
            test_closing_while_opening(parent);
            test_pages_at_high_zoom(parent);
            test_embedded_images();
            test_long_markdown(parent);
            test_end_while_loading(parent);
            ::DestroyWindow(parent);
        });
        CHECK(SUCCEEDED(result));
    }}.join();
    Graphics::release_shared();
    ::SetProcessWindowStation(original);
    if (desktop != nullptr) {
        ::CloseDesktop(desktop);
    }
    ::CloseWindowStation(station);
}

}  // namespace

void run_window_tests()
{
    test_window();
}

}  // namespace previewer::tests
