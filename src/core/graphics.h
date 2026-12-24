#pragma once
// Device-independent factories and text formats, shared by all previews in the process.

#include "core/win.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace previewer {

class Graphics {
public:
    // Returns the shared instance. It outlives the previews: at low integrity DirectWrite
    // cannot use the system font cache and needs some 300 ms to load the fonts again.
    [[nodiscard]] static std::shared_ptr<Graphics> shared();

    // Lets go of the shared instance; call before the DLL is unloaded.
    static void release_shared() noexcept;

    Graphics();

    // Loads the fonts of the shared instance on another thread, once. Until fonts_ready() is true,
    // anything that measures or draws text waits for them.
    static void preload_fonts() noexcept;
    void load_fonts() noexcept;
    [[nodiscard]] bool fonts_ready() const noexcept { return fonts_ready_; }

    [[nodiscard]] ID2D1Factory& d2d() const noexcept { return *d2d_.Get(); }
    [[nodiscard]] IDWriteFactory& dwrite() const noexcept { return *dwrite_.Get(); }

    [[nodiscard]] const std::wstring& code_font() const;

    [[nodiscard]] ComPtr<IDWriteTextFormat> make_format(const std::wstring& family, float size,
                                                        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
                                                        float line_spacing = 1.0F) const;
    [[nodiscard]] ComPtr<IDWriteTextLayout> make_layout(std::wstring_view text, IDWriteTextFormat& format,
                                                        float max_width) const;

private:
    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    mutable std::once_flag code_font_known_;
    mutable std::wstring code_font_;
    std::atomic<bool> loading_ = false;
    std::atomic<bool> fonts_ready_ = false;
};

[[nodiscard]] DWRITE_TEXT_METRICS metrics_of(IDWriteTextLayout& layout);

}  // namespace previewer
