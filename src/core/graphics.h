#pragma once
// Device-independent factories and text formats, shared by all previews in the process.

#include "core/win.h"

#include <memory>
#include <string>
#include <string_view>

namespace previewer {

class Graphics {
public:
    // Returns the shared instance. It outlives the previews: at low integrity DirectWrite
    // cannot use the system font cache and needs some 400 ms to load the fonts again.
    [[nodiscard]] static std::shared_ptr<Graphics> shared();

    // Lets go of the shared instance; call before the DLL is unloaded.
    static void release_shared() noexcept;

    Graphics();

    [[nodiscard]] ID2D1Factory& d2d() const noexcept { return *d2d_.Get(); }
    [[nodiscard]] IDWriteFactory& dwrite() const noexcept { return *dwrite_.Get(); }

    [[nodiscard]] const std::wstring& code_font() const noexcept { return code_font_; }

    [[nodiscard]] ComPtr<IDWriteTextFormat> make_format(const std::wstring& family, float size,
                                                        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL,
                                                        float line_spacing = 1.0F) const;
    [[nodiscard]] ComPtr<IDWriteTextLayout> make_layout(std::wstring_view text, IDWriteTextFormat& format,
                                                        float max_width) const;

private:
    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> dwrite_;
    std::wstring code_font_;
};

[[nodiscard]] DWRITE_TEXT_METRICS metrics_of(IDWriteTextLayout& layout);

}  // namespace previewer
