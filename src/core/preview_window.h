#pragma once
// Child window that hosts a DocumentView: scrolling, zoom, selection, search and the render target.

#include "core/document_view.h"
#include "core/graphics.h"
#include "core/outline_panel.h"
#include "core/search_bar.h"
#include "core/settings.h"
#include "core/theme.h"
#include "core/win.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace previewer {

class PreviewWindow {
public:
    PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics, const Theme& theme,
                  Settings settings = {});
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
    static constexpr UINT is_loaded = WM_APP + 6;

    void set_parent(HWND parent, const RECT& bounds);
    void set_bounds(const RECT& bounds);
    void set_theme(const Theme& theme);
    void focus() noexcept;

    // Offers a message before the host acts on it. Returns true if it is done with.
    bool translate(const MSG& message);

    // Handles a key pressed in the document. Returns false if the key is not ours.
    bool handle_key(UINT virtual_key);

    [[nodiscard]] HWND handle() const noexcept { return window_; }

    [[nodiscard]] float zoom() const noexcept { return page_.zoom; }

    // As it would be copied, with Windows line breaks.
    [[nodiscard]] std::wstring selected_text() const;

private:
    // A view and what the user did in it. A selection runs from anchor to caret, in either direction.
    struct Page {
        std::unique_ptr<DocumentView> view;
        double x = 0.0;
        double y = 0.0;
        float zoom = 1.0F;
        std::size_t anchor = 0;
        std::size_t caret = 0;
        std::optional<BracketPair> brackets;  // next to the caret
    };

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam);

    void on_paint();
    void on_size();
    void arrange();
    void on_scroll_bar(int bar, UINT request);
    void on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal);
    void on_click(POINT point);
    void on_context_menu(LPARAM position);
    [[nodiscard]] bool on_set_cursor() const;

    void on_button_down(POINT point, bool extend);
    void on_double_click(POINT point);
    void on_button_up(POINT point);
    void drag_to(POINT point);
    void scroll_while_dragging();
    void end_drag() noexcept;

    [[nodiscard]] bool has_text() const { return page_.view && !page_.view->text().empty(); }
    [[nodiscard]] TextRange selection() const noexcept;
    [[nodiscard]] std::size_t position_under(POINT point) const;
    void select(TextRange range);
    void select_all();
    bool copy_selection() const;
    void reveal(TextRange range);

    // An empty query keeps the last one.
    bool open_search(const std::wstring& query);
    void close_search();
    void find_matches();
    void on_query_changed();
    bool go_to_match(bool forward);
    void update_search_status();

    bool toggle_outline();
    void close_outline();
    void refresh_outline();
    void go_to_entry(std::size_t index);

    bool toggle_source();
    bool toggle_canvas();
    [[nodiscard]] Page make_page(std::unique_ptr<DocumentView> view) const;
    void watch_view() noexcept;
    void load_if_ready();
    void poll_views();
    void replace_with_source();

    void ensure_device();
    void drop_device() noexcept;
    void relayout();
    void continue_layout();
    void scroll_to(double x, double y);
    void set_zoom(float zoom, POINT anchor);
    void update_scroll_bars();
    void apply_window_theme() noexcept;
    void invalidate() const noexcept;

    [[nodiscard]] float scale() const noexcept { return dpi_scale_ * page_.zoom; }
    [[nodiscard]] Viewport viewport() const noexcept;
    [[nodiscard]] std::optional<LinkTarget> link_under(POINT point) const;

    std::shared_ptr<Graphics> graphics_;
    Theme theme_;
    Settings settings_;
    HWND window_ = nullptr;
    SIZE window_size_{};
    SIZE client_{};  // without the outline
    float dpi_scale_ = 1.0F;
    bool updating_scroll_bars_ = false;
    bool dragging_ = false;
    bool dark_canvas_ = false;  // light in every theme: most artwork is made for white paper

    std::unique_ptr<SearchBar> search_;
    std::wstring query_;
    std::size_t search_origin_ = 0;  // where the search starts while the user types
    std::vector<std::uint32_t> matches_;

    std::unique_ptr<OutlinePanel> outline_;
    std::vector<OutlineEntry> entries_;  // in outline_

    std::function<Preview()> load_;  // until the fonts are loaded
    std::function<std::unique_ptr<DocumentView>()> make_source_;  // until the source is first shown
    bool showing_source_ = false;

    // The views use the device, so they are declared last and destroyed first.
    ComPtr<ID2D1HwndRenderTarget> target_;
    std::optional<BrushSet> brushes_;
    Page other_;  // the source, or the formatted view while the source is shown
    Page page_;
};

}  // namespace previewer
