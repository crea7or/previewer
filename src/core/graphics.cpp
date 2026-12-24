#include "core/graphics.h"

#include "core/error.h"

#include <mutex>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

[[nodiscard]] bool has_font(IDWriteFactory& factory, const wchar_t* family)
{
    ComPtr<IDWriteFontCollection> fonts;
    check(factory.GetSystemFontCollection(&fonts));
    UINT32 index = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(fonts->FindFamilyName(family, &index, &exists)) && exists != FALSE;
}

struct SharedGraphics {
    std::mutex mutex;
    std::shared_ptr<Graphics> instance;
};

// Never destroyed: at process exit Direct2D may be gone before our static objects.
[[nodiscard]] SharedGraphics& shared_graphics()
{
    static auto& shared = *new SharedGraphics;
    return shared;
}

}  // namespace

std::shared_ptr<Graphics> Graphics::shared()
{
    SharedGraphics& shared = shared_graphics();
    const std::scoped_lock lock{shared.mutex};
    if (!shared.instance) {
        shared.instance = std::make_shared<Graphics>();
    }
    return shared.instance;
}

void Graphics::release_shared() noexcept
{
    static_cast<void>(guarded([] {
        SharedGraphics& shared = shared_graphics();
        const std::scoped_lock lock{shared.mutex};
        shared.instance.reset();
    }));
}

Graphics::Graphics()
{
    check(::D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, d2d_.GetAddressOf()));
    check(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())));
}

const std::wstring& Graphics::code_font() const
{
    std::call_once(code_font_known_, [this] {
        code_font_ = has_font(*dwrite_.Get(), L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
    });
    return code_font_;
}

void Graphics::load_fonts() noexcept
{
    static_cast<void>(guarded([this] {
        const auto format = make_format(code_font(), 14.0F);
        static_cast<void>(metrics_of(*make_layout(L"a", *format.Get(), 100.0F).Get()));
    }));
    fonts_ready_ = true;  // or they never will be
}

void Graphics::preload_fonts() noexcept
{
    static_cast<void>(guarded([] {
        auto graphics = std::make_unique<std::shared_ptr<Graphics>>(shared());
        if ((*graphics)->loading_.exchange(true)) {
            return;
        }
        const auto load = [](PTP_CALLBACK_INSTANCE, void* context) noexcept {
            const std::unique_ptr<std::shared_ptr<Graphics>> owner{static_cast<std::shared_ptr<Graphics>*>(context)};
            (*owner)->load_fonts();
        };
        TP_CALLBACK_ENVIRON environment{};
        ::InitializeThreadpoolEnvironment(&environment);
        // Windows keeps the DLL loaded until the callback has returned.
        ::SetThreadpoolCallbackLibrary(&environment, &__ImageBase);
        ::SetThreadpoolCallbackRunsLong(&environment);
        if (::TrySubmitThreadpoolCallback(load, graphics.get(), &environment) != FALSE) {
            static_cast<void>(graphics.release());  // now owned by the callback
        } else {
            (*graphics)->fonts_ready_ = true;  // they are loaded when they are used
        }
    }));
}

ComPtr<IDWriteTextFormat> Graphics::make_format(const std::wstring& family, float size, DWRITE_FONT_WEIGHT weight,
                                                float line_spacing) const
{
    ComPtr<IDWriteTextFormat> format;
    check(dwrite_->CreateTextFormat(family.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                    DWRITE_FONT_STRETCH_NORMAL, size, L"", &format));
    ComPtr<IDWriteTextFormat2> format2;
    if (line_spacing != 1.0F && SUCCEEDED(format.As(&format2))) {
        const DWRITE_LINE_SPACING spacing{DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, line_spacing, line_spacing, 0.0F,
                                          DWRITE_FONT_LINE_GAP_USAGE_DEFAULT};
        check(format2->SetLineSpacing(&spacing));
    }
    return format;
}

ComPtr<IDWriteTextLayout> Graphics::make_layout(std::wstring_view text, IDWriteTextFormat& format,
                                                float max_width) const
{
    constexpr float unlimited = 1.0e6F;
    ComPtr<IDWriteTextLayout> layout;
    check(dwrite_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), &format, max_width, unlimited,
                                    &layout));
    return layout;
}

DWRITE_TEXT_METRICS metrics_of(IDWriteTextLayout& layout)
{
    DWRITE_TEXT_METRICS metrics{};
    check(layout.GetMetrics(&metrics));
    return metrics;
}

}  // namespace previewer
