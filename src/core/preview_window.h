#pragma once
// Child window that hosts a DocumentView: scrolling, zoom, DPI and the render target.

#include "core/document_view.h"
#include "core/graphics.h"
#include "core/theme.h"
#include "core/win.h"

#include <memory>
#include <optional>

namespace previewer {

class PreviewWindow {
public:
    PreviewWindow(HWND parent, const RECT& bounds, std::shared_ptr<Graphics> graphics, const Theme& theme);
    ~PreviewWindow();
    PreviewWindow(const PreviewWindow&) = delete;
    PreviewWindow& operator=(const PreviewWindow&) = delete;
    PreviewWindow(PreviewWindow&&) = delete;
    PreviewWindow& operator=(PreviewWindow&&) = delete;

    // Removes the window class; call when the DLL is unloaded.
    static void unregister_class() noexcept;

    // Lays the document out and makes the window visible.
    void show(std::unique_ptr<DocumentView> view);

    void set_parent(HWND parent, const RECT& bounds);
    void set_bounds(const RECT& bounds);
    void set_theme(const Theme& theme);
    void focus() noexcept;

    // Handles scroll and zoom keys. Returns false if the key is not ours.
    bool handle_key(UINT virtual_key);

    [[nodiscard]] HWND handle() const noexcept { return window_; }

private:
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam);

    void on_paint();
    void on_size();
    void on_scroll_bar(int bar, UINT request);
    void on_wheel(WPARAM wparam, LPARAM lparam, bool horizontal);
    void on_click(POINT point);
    [[nodiscard]] bool on_set_cursor() const;

    void ensure_device();
    void drop_device() noexcept;
    void relayout();
    void continue_layout();
    void scroll_to(double x, double y);
    void set_zoom(float zoom, POINT anchor);
    void update_scroll_bars();
    void apply_window_theme() noexcept;
    void invalidate() const noexcept;

    [[nodiscard]] float scale() const noexcept { return dpi_scale_ * zoom_; }
    [[nodiscard]] Viewport viewport() const noexcept;
    [[nodiscard]] std::optional<LinkTarget> link_under(POINT point) const;

    std::shared_ptr<Graphics> graphics_;
    Theme theme_;
    HWND window_ = nullptr;
    SIZE client_{};
    float dpi_scale_ = 1.0F;
    float zoom_ = 1.0F;
    double scroll_x_ = 0.0;
    double scroll_y_ = 0.0;
    bool updating_scroll_bars_ = false;

    // The view uses the device, so it is declared last and destroyed first.
    ComPtr<ID2D1HwndRenderTarget> target_;
    std::optional<BrushSet> brushes_;
    std::unique_ptr<DocumentView> view_;
};

}  // namespace previewer
