#pragma once
// The search box in the top right corner of a preview. It only edits the query; the
// parent window searches and gets told by messages.

#include "core/theme.h"
#include "core/win.h"

#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

namespace previewer {

class SearchBar {
public:
    // Sent to the parent.
    static constexpr UINT query_changed = WM_APP + 1;
    static constexpr UINT step = WM_APP + 2;  // wparam: 1 for the next match, 0 for the previous one
    static constexpr UINT closed = WM_APP + 3;
    static constexpr UINT key_arrived = WM_APP + 7;  // sent before a key message is handled

    static constexpr float bottom = 42.0F;  // where the bar ends, in DIPs

    SearchBar(HWND parent, const Theme& theme, float dpi_scale);
    ~SearchBar();
    SearchBar(const SearchBar&) = delete;
    SearchBar& operator=(const SearchBar&) = delete;
    SearchBar(SearchBar&&) = delete;
    SearchBar& operator=(SearchBar&&) = delete;

    static void unregister_class() noexcept;

    void place(SIZE parent_size, float dpi_scale);
    void set_theme(const Theme& theme);
    void set_status(std::wstring status);

    [[nodiscard]] std::wstring query() const;
    void set_query(const std::wstring& query);  // does not tell the parent

    // Gives the box the keyboard and selects its text.
    void focus() noexcept;
    [[nodiscard]] bool owns(HWND window) const noexcept { return window != nullptr && window == edit_; }

private:
    struct ObjectDeleter {
        void operator()(HGDIOBJ object) const noexcept { ::DeleteObject(object); }
    };
    template <typename Handle>
    using UniqueObject = std::unique_ptr<std::remove_pointer_t<Handle>, ObjectDeleter>;

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    static LRESULT CALLBACK edit_proc(HWND edit, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id,
                                      DWORD_PTR parent) noexcept;
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    void on_paint() noexcept;

    HWND parent_;
    HWND window_ = nullptr;
    HWND edit_ = nullptr;
    Theme theme_;
    float dpi_scale_;
    UniqueObject<HFONT> font_;
    UniqueObject<HBRUSH> background_;
    std::wstring status_;
    bool quiet_ = false;  // the text is changed by us, not by the user
};

}  // namespace previewer
