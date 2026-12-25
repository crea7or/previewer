#pragma once
// Child window that shows a document. It turns messages into changes of the page and paints it.

#include "core/commands.h"
#include "core/document_view.h"
#include "core/graphics.h"
#include "core/outline_panel.h"
#include "core/page.h"
#include "core/search_bar.h"
#include "core/settings.h"
#include "core/text_search.h"
#include "core/theme.h"
#include "core/theme_watcher.h"
#include "core/win.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace previewer {

// What a window shows. For tests and tools.
enum class Content { nothing, picture, document, source, message };

class PreviewWindow {
public:
    PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics,
                  std::optional<COLORREF> host_background, Settings settings = {});
    ~PreviewWindow();
    PreviewWindow(const PreviewWindow&) = delete;
    PreviewWindow& operator=(const PreviewWindow&) = delete;
    PreviewWindow(PreviewWindow&&) = delete;
    PreviewWindow& operator=(PreviewWindow&&) = delete;

    // Removes the window class; call when the DLL is unloaded.
    static void unregister_class() noexcept;

    // Lays the document out and makes the window visible.
    void show(Preview preview);

    // Makes the empty window visible and calls `load` as soon as the fonts are loaded.
    void show_later(std::function<Preview()> load);

    // Sent to the window: returns 1 if the document is there.
    static constexpr UINT is_loaded = WM_APP + 6;  // returns a Content
    static constexpr UINT deliver_key = WM_APP + 9;

    void set_parent(HWND parent, const RECT& bounds);
    void set_bounds(const RECT& bounds);
    void set_host_background(COLORREF color);
    void focus() noexcept;

    // Offers a message before the host acts on it. Returns true if it is done with.
    // Returns true if the host has nothing more to do. Some hosts, prevhost.exe among them, translate and dispatch
    // the message even then. Each key takes effect once in both cases.
    bool translate(const MSG& message);

    // Handles a key pressed in the document. Returns false if the key is not ours.
    bool handle_key(UINT virtual_key);

    [[nodiscard]] HWND handle() const noexcept { return window_; }

    [[nodiscard]] float zoom() const noexcept { return page_.zoom(); }

    [[nodiscard]] bool is_dark() const noexcept { return theme_.dark; }

    // As it would be copied, with Windows line breaks.
    [[nodiscard]] std::wstring selected_text() const { return page_.selected_text(); }

private:
    // Timers of the window.
    static constexpr UINT_PTR layout_timer = 1;
    static constexpr UINT_PTR drag_timer = 2;
    static constexpr UINT_PTR poll_timer = 3;
    static constexpr UINT_PTR load_timer = 4;
    static constexpr UINT_PTR watch_timer = 5;

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam);
    bool translate_own(const MSG& message);
    void deliver_waiting_key();
    [[nodiscard]] bool was_translated(UINT message, WPARAM wparam, LPARAM lparam) noexcept;

    std::optional<MSG> translated_key_;  // of this window: already handled, but the host may dispatch it too
    std::optional<MSG> waiting_key_;     // of the search box or outline: for the host to dispatch, or else for us

    void on_paint();
    void on_size();
    void arrange();
    void on_scroll_bar(int bar, UINT request);
    void on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal);
    void on_click(POINT point);
    [[nodiscard]] bool on_set_cursor() const;

    bool run(Command command);
    [[nodiscard]] CommandState state_of(Command command) const;
    bool cancel();
    void on_context_menu(LPARAM position);

    void on_button_down(POINT point, bool extend);
    void on_double_click(POINT point);
    void on_button_up(POINT point);
    void drag_to(POINT point);
    void scroll_while_dragging();
    void end_drag() noexcept;

    void select(std::size_t anchor, std::size_t caret);
    bool select_all();
    bool copy_selection() const;

    // An empty query keeps the last one.
    bool open_search(const std::wstring& query);
    void close_search();
    void find_matches();
    void on_query_changed();
    bool go_to_match(bool forward);
    void show_match(TextRange match);
    void update_search_status();

    bool toggle_outline();
    void close_outline();
    void refresh_outline();
    void go_to_entry(std::size_t index);

    bool toggle_source();
    bool toggle_canvas();
    bool choose_theme(ThemeChoice choice);
    [[nodiscard]] CommandState theme_state(ThemeChoice choice) const;
    void refresh_theme();
    void reload_theme();
    [[nodiscard]] Page make_page(std::unique_ptr<DocumentView> view) const;
    void watch_view() noexcept;
    void load_if_ready();
    void poll_views();
    void replace_with_source();
    void on_paint_error(HRESULT error);
    [[nodiscard]] Content content() const;
    void paint_failure(HDC dc) const noexcept;

    void ensure_device();
    void drop_device() noexcept;
    void relayout();
    void continue_layout();
    void settle();
    void page_moved();
    void scroll_to(double x, double y);
    void set_zoom(float zoom, POINT anchor);
    void update_scroll_bars();
    void apply_window_theme() noexcept;
    void invalidate() const noexcept;

    std::shared_ptr<Graphics> graphics_;
    std::optional<COLORREF> host_background_;
    Settings settings_;
    ThemeChoice theme_choice_;
    Theme theme_;
    HWND window_ = nullptr;
    std::optional<ThemeWatcher> theme_watcher_;  // made after the first paint, as it takes some milliseconds
    SIZE window_size_{};
    Surface surface_;  // the window without the outline
    bool updating_scroll_bars_ = false;
    bool dragging_ = false;
    bool dark_canvas_ = false;  // light in every theme: most artwork is made for white paper

    std::unique_ptr<SearchBar> search_bar_;
    TextSearch search_;
    std::size_t search_origin_ = 0;  // where the search starts while the user types

    std::unique_ptr<OutlinePanel> outline_;
    std::vector<OutlineEntry> entries_;  // in outline_

    std::function<Preview()> load_;  // until the fonts are loaded
    std::function<std::unique_ptr<DocumentView>()> make_source_;  // until the source is first shown
    bool showing_source_ = false;
    int failed_paints_ = 0;  // since the last one that worked
    bool gave_up_ = false;   // nothing can show this file

    // The views use the device, so they are declared last and destroyed first.
    ComPtr<ID2D1HwndRenderTarget> target_;
    std::optional<BrushSet> brushes_;
    Page other_;  // the source, or the formatted view while the source is shown
    Page page_;
};

}  // namespace previewer
