// Renders the visible part of an SVG at device resolution, so zooming stays sharp
// and the cost depends on the window, not on the zoomed size.

#include "core/error.h"
#include "core/text_decode.h"
#include "views/svg_guard.h"
#include "views/views.h"

#include <lunasvg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <string>

namespace previewer {
namespace {

constexpr float page_margin = 16.0F;
constexpr float checker_size = 8.0F;

struct FontFiles {
    const char* family;
    std::array<const char*, 4> files;  // regular, bold, italic, bold italic
    bool always;                       // lunasvg falls back to it
};

constexpr auto font_table = std::to_array<FontFiles>({
    {"Arial", {"arial.ttf", "arialbd.ttf", "ariali.ttf", "arialbi.ttf"}, true},
    {"Times New Roman", {"times.ttf", "timesbd.ttf", "timesi.ttf", "timesbi.ttf"}, true},
    {"Courier New", {"cour.ttf", "courbd.ttf", "couri.ttf", "courbi.ttf"}, true},
    {"Segoe UI", {"segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf"}, false},
    {"Verdana", {"verdana.ttf", "verdanab.ttf", "verdanai.ttf", "verdanaz.ttf"}, false},
    {"Georgia", {"georgia.ttf", "georgiab.ttf", "georgiai.ttf", "georgiaz.ttf"}, false},
    {"Tahoma", {"tahoma.ttf", "tahomabd.ttf", nullptr, nullptr}, false},
    {"Trebuchet MS", {"trebuc.ttf", "trebucbd.ttf", "trebucit.ttf", "trebucbi.ttf"}, false},
    {"Calibri", {"calibri.ttf", "calibrib.ttf", "calibrii.ttf", "calibriz.ttf"}, false},
    {"Consolas", {"consola.ttf", "consolab.ttf", "consolai.ttf", "consolaz.ttf"}, false},
    {"Comic Sans MS", {"comic.ttf", "comicbd.ttf", "comici.ttf", "comicz.ttf"}, false},
    {"Impact", {"impact.ttf", nullptr, nullptr, nullptr}, false},
});

// lunasvg would scan the whole font folder. Load only what this document can use.
void load_fonts(std::string_view svg)
{
    static std::mutex mutex;
    static std::array<bool, font_table.size()> loaded{};

    if (svg.find("<text") == std::string_view::npos) {
        return;
    }
    std::array<char, MAX_PATH> windows{};
    if (::GetWindowsDirectoryA(windows.data(), static_cast<UINT>(windows.size())) == 0) {
        return;
    }
    const std::string folder = std::string{windows.data()} + "\\Fonts\\";
    const std::scoped_lock lock{mutex};
    for (std::size_t i = 0; i < font_table.size(); ++i) {
        const FontFiles& font = font_table[i];
        if (loaded[i] || (!font.always && svg.find(font.family) == std::string_view::npos)) {
            continue;
        }
        loaded[i] = true;
        for (std::size_t style = 0; style < font.files.size(); ++style) {
            if (font.files[style] != nullptr) {
                const bool bold = (style & 1U) != 0;
                const bool italic = (style & 2U) != 0;
                ::lunasvg_add_font_face_from_file(font.family, bold, italic, (folder + font.files[style]).c_str());
            }
        }
    }
}

class SvgView final : public DocumentView {
public:
    explicit SvgView(std::unique_ptr<lunasvg::Document> document)
        : document_{std::move(document)}, image_width_{document_->width()}, image_height_{document_->height()}
    {
    }

    void attach_device(ID2D1RenderTarget& target, const BrushSet&, const Theme&) override
    {
        detach_device();
        target_ = &target;
        create_brushes();
    }
    void detach_device() noexcept override
    {
        bitmap_.Reset();
        base_.Reset();
        square_.Reset();
        target_.Reset();
    }

    double layout(float width, float height, double y) override
    {
        const float space_x = std::max(1.0F, width - 2.0F * page_margin);
        const float space_y = std::max(1.0F, height - 2.0F * page_margin);
        fit_ = std::min(space_x / image_width_, space_y / image_height_);
        page_ = D2D1::SizeF(width, height);
        bitmap_.Reset();
        return y;
    }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        return {static_cast<double>(page_.width), static_cast<double>(page_.height)};
    }

    void prepare(const Viewport& viewport) override
    {
        const bool current = bitmap_ && viewport.x == drawn_.x && viewport.y == drawn_.y &&
                             viewport.width == drawn_.width && viewport.height == drawn_.height &&
                             viewport.scale == drawn_.scale;
        if (current || !target_) {
            return;
        }
        const auto width = static_cast<int>(std::lround(viewport.width * viewport.scale));
        const auto height = static_cast<int>(std::lround(viewport.height * viewport.scale));
        if (width <= 0 || height <= 0) {
            return;
        }
        lunasvg::Bitmap pixels{width, height};
        if (pixels.isNull()) {
            throw HResultError{E_OUTOFMEMORY};
        }
        pixels.clear(0);
        const D2D1_POINT_2F origin = image_origin(viewport);
        const float scale = fit_ * viewport.scale;
        document_->render(pixels, lunasvg::Matrix{scale, 0.0F, 0.0F, scale, origin.x * viewport.scale,
                                                  origin.y * viewport.scale});

        const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        bitmap_.Reset();
        check(target_->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(width), static_cast<UINT32>(height)),
                                    pixels.data(), static_cast<UINT32>(pixels.stride()),
                                    D2D1::BitmapProperties(format), &bitmap_));
        drawn_ = viewport;
    }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights&) const override
    {
        if (!bitmap_) {
            return;
        }
        paint_checkerboard(target, viewport);
        const D2D1_SIZE_F size = bitmap_->GetSize();
        target.DrawBitmap(bitmap_.Get(),
                          D2D1::RectF(0.0F, 0.0F, size.width / viewport.scale, size.height / viewport.scale), 1.0F,
                          D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    }

    // B switches the background, for white or black artwork.
    bool on_key(UINT virtual_key) override
    {
        if (virtual_key != L'B') {
            return false;
        }
        dark_ = !dark_;
        create_brushes();
        return true;
    }

private:
    void create_brushes()
    {
        if (!target_) {
            return;
        }
        base_.Reset();
        square_.Reset();
        check(target_->CreateSolidColorBrush(D2D1::ColorF(dark_ ? 0x2B2B2B : 0xFFFFFF), &base_));
        check(target_->CreateSolidColorBrush(D2D1::ColorF(dark_ ? 0x363636 : 0xF0F0F0), &square_));
    }

    // Top-left corner of the image relative to the viewport.
    [[nodiscard]] D2D1_POINT_2F image_origin(const Viewport& viewport) const noexcept
    {
        const auto place = [](float page, float image, double scroll) {
            return static_cast<float>(static_cast<double>((page - image) / 2.0F) - scroll);
        };
        // Zoomed out, the page is smaller than the viewport: centre in the viewport instead.
        return D2D1::Point2F(place(std::max(page_.width, viewport.width), image_width_ * fit_, viewport.x),
                             place(std::max(page_.height, viewport.height), image_height_ * fit_, viewport.y));
    }

    void paint_checkerboard(ID2D1RenderTarget& target, const Viewport& viewport) const
    {
        const D2D1_POINT_2F origin = image_origin(viewport);
        const D2D1_RECT_F area = D2D1::RectF(std::max(0.0F, origin.x), std::max(0.0F, origin.y),
                                             std::min(viewport.width, origin.x + image_width_ * fit_),
                                             std::min(viewport.height, origin.y + image_height_ * fit_));
        if (area.left >= area.right || area.top >= area.bottom) {
            return;
        }
        target.FillRectangle(area, base_.Get());
        target.PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
        const auto columns = static_cast<int>(std::ceil((area.right - area.left) / checker_size));
        const auto rows = static_cast<int>(std::ceil((area.bottom - area.top) / checker_size));
        for (int row = 0; row < rows; ++row) {
            for (int column = row % 2; column < columns; column += 2) {
                const float x = area.left + static_cast<float>(column) * checker_size;
                const float y = area.top + static_cast<float>(row) * checker_size;
                target.FillRectangle(D2D1::RectF(x, y, x + checker_size, y + checker_size), square_.Get());
            }
        }
        target.PopAxisAlignedClip();
    }

    std::unique_ptr<lunasvg::Document> document_;
    float image_width_;
    float image_height_;
    float fit_ = 1.0F;  // image units to DIPs at zoom 1
    D2D1_SIZE_F page_{};
    bool dark_ = false;  // light in every theme: most artwork is made for white paper

    ComPtr<ID2D1RenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> base_;
    ComPtr<ID2D1SolidColorBrush> square_;
    ComPtr<ID2D1Bitmap> bitmap_;
    Viewport drawn_;  // what bitmap_ shows
};

}  // namespace

std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text)
{
    const std::string svg = to_utf8(text);
    if (!is_svg_safe_to_render(svg)) {
        return nullptr;
    }
    load_fonts(svg);
    auto document = lunasvg::Document::loadFromData(svg);
    if (!document || !(document->width() > 0.0F) || !(document->height() > 0.0F)) {
        return nullptr;
    }
    return std::make_unique<SvgView>(std::move(document));
}

}  // namespace previewer
