#pragma once
// The list of headings or definitions on the right side of a preview. It only shows
// titles; the parent window gets told by messages which one the user wants.

#include "core/document_view.h"
#include "core/theme.h"
#include "core/win.h"

#include <memory>
#include <span>
#include <type_traits>

namespace previewer {

class OutlinePanel {
public:
    // Sent to the parent.
    static constexpr UINT chosen = WM_APP + 4;  // wparam: index of the entry
    static constexpr UINT closed = WM_APP + 5;
    static constexpr UINT key_arrived = WM_APP + 8;  // sent before a key message is handled

    OutlinePanel(HWND parent, const Theme& theme);
    ~OutlinePanel();
    OutlinePanel(const OutlinePanel&) = delete;
    OutlinePanel& operator=(const OutlinePanel&) = delete;
    OutlinePanel(OutlinePanel&&) = delete;
    OutlinePanel& operator=(OutlinePanel&&) = delete;

    static void unregister_class() noexcept;

    void set_entries(std::span<const OutlineEntry> entries);
    void set_theme(const Theme& theme);

    // Takes the right side of the parent. Returns the width that is left.
    LONG place(SIZE parent_size, float dpi_scale);

    void focus() noexcept;
    [[nodiscard]] bool owns(HWND window) const noexcept { return window != nullptr && window == list_; }

private:
    struct ObjectDeleter {
        void operator()(HGDIOBJ object) const noexcept { ::DeleteObject(object); }
    };
    template <typename Handle>
    using UniqueObject = std::unique_ptr<std::remove_pointer_t<Handle>, ObjectDeleter>;

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    static LRESULT CALLBACK list_proc(HWND list, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id,
                                      DWORD_PTR parent) noexcept;
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam) noexcept;
    void on_paint() const noexcept;
    void draw_entry(const DRAWITEMSTRUCT& item) const noexcept;
    [[nodiscard]] int pixels(float dips) const noexcept;

    HWND parent_;
    HWND window_ = nullptr;
    HWND list_ = nullptr;
    Theme theme_;
    float dpi_scale_ = 0.0F;
    UniqueObject<HFONT> font_;
    UniqueObject<HBRUSH> background_;
};

}  // namespace previewer
