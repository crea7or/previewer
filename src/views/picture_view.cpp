// Renders the visible part of an SVG or image at device resolution, so zooming stays sharp
// and the cost depends on the window, not on the zoomed size. The drawing itself
// happens in a separate process.

#include "core/error.h"
#include "core/text_decode.h"
#include "views/picture_process.h"
#include "views/views.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

namespace previewer {
namespace {

constexpr float page_margin = 16.0F;
constexpr float checker_size = 8.0F;

// Most files are loaded and drawn within this time. Slower ones appear when they are done.
constexpr std::chrono::milliseconds patience{100};
// Later there is something to show already. Quick files still change without a delay.
constexpr std::chrono::milliseconds repaint_patience{15};

class PictureView final : public DocumentView {
public:
    PictureView(std::string_view content, PictureKind kind) : process_{content, {}, kind}, kind_{kind}
    {
        const auto start = std::chrono::steady_clock::now();
        advance(patience_);
        spend_patience(start);
    }

    // False if the file cannot be shown.
    [[nodiscard]] bool usable() const noexcept { return process_.state() != PictureProcess::State::failed; }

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
        page_ = D2D1::SizeF(width, height);
        fit_image();
        return y;
    }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        return {static_cast<double>(page_.width), static_cast<double>(page_.height)};
    }

    void prepare(const Viewport& viewport) override
    {
        const auto start = std::chrono::steady_clock::now();
        const auto stop = start + std::max(bitmap_ ? repaint_patience : patience_, repaint_patience);
        const bool was_busy = is_busy();
        while (target_ && !is_current(viewport) && usable()) {
            if (process_.state() == PictureProcess::State::idle) {
                start_drawing(viewport);
            }
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(stop - std::chrono::steady_clock::now());
            // Wait once for a slow drawing, not at every repaint.
            if (was_busy || left.count() <= 0 || !advance(left)) {
                break;
            }
        }
        spend_patience(start);
    }

    [[nodiscard]] bool is_busy() const noexcept override { return process_.state() != PictureProcess::State::idle; }

    Progress poll() override
    {
        if (process_.state() == PictureProcess::State::working && advance(std::chrono::milliseconds{0})) {
            return Progress::changed;
        }
        return usable() ? Progress::none : Progress::failed;
    }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights&) const override
    {
        if (!bitmap_) {
            return;
        }
        paint_checkerboard(target, viewport);
        const D2D1_SIZE_F size = bitmap_->GetSize();
        if (is_current(viewport)) {
            target.DrawBitmap(bitmap_.Get(),
                              D2D1::RectF(0.0F, 0.0F, size.width / viewport.scale, size.height / viewport.scale), 1.0F,
                              D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            return;
        }
        // Still the previous place and scale: put it where that part of the image is now.
        const D2D1_POINT_2F origin = image_origin(viewport);
        const float factor = fit_ / drawn_.scale;
        const float x = origin.x - drawn_.x * factor;
        const float y = origin.y - drawn_.y * factor;
        target.DrawBitmap(bitmap_.Get(), D2D1::RectF(x, y, x + size.width * factor, y + size.height * factor));
    }

    [[nodiscard]] bool has_canvas() const noexcept override { return true; }

    void set_dark_canvas(bool dark) override
    {
        dark_ = dark;
        create_brushes();
    }

private:
    [[nodiscard]] bool is_current(const Viewport& viewport) const noexcept
    {
        return bitmap_ && frame_for(viewport) == drawn_;
    }

    void spend_patience(std::chrono::steady_clock::time_point start) noexcept
    {
        const auto spent = std::chrono::ceil<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        patience_ = std::max(patience_ - spent, std::chrono::milliseconds{0});
    }

    // Takes over what the process has finished. Returns false if it has not.
    bool advance(std::chrono::milliseconds timeout)
    {
        if (process_.wait(timeout) != PictureProcess::State::idle) {
            return false;
        }
        if (!image_) {
            image_ = process_.image_size();
            fit_image();
        } else if (target_) {
            const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
            const auto size = D2D1::SizeU(static_cast<UINT32>(requested_.width), static_cast<UINT32>(requested_.height));
            bitmap_.Reset();
            check(target_->CreateBitmap(size, process_.pixels(), size.width * 4U, D2D1::BitmapProperties(format),
                                        &bitmap_));
            drawn_ = requested_;
        }
        return true;
    }

    [[nodiscard]] PictureFrame frame_for(const Viewport& viewport) const noexcept
    {
        const D2D1_POINT_2F origin = image_origin(viewport);
        return {.width = std::max(1, static_cast<int>(std::lround(viewport.width * viewport.scale))),
                .height = std::max(1, static_cast<int>(std::lround(viewport.height * viewport.scale))),
                .scale = fit_ * viewport.scale,
                .x = origin.x * viewport.scale,
                .y = origin.y * viewport.scale};
    }

    void start_drawing(const Viewport& viewport)
    {
        requested_ = frame_for(viewport);
        process_.render(requested_);
    }

    // Scales the image to the page.
    void fit_image() noexcept
    {
        if (image_) {
            const float space_x = std::max(1.0F, page_.width - 2.0F * page_margin);
            const float space_y = std::max(1.0F, page_.height - 2.0F * page_margin);
            fit_ = std::min(space_x / image_->width, space_y / image_->height);
            if (kind_ == PictureKind::image) {
                fit_ = std::min(fit_, 1.0F);  // pixels do not get sharper
            }
        }
    }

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
        return D2D1::Point2F(place(std::max(page_.width, viewport.width), image_->width * fit_, viewport.x),
                             place(std::max(page_.height, viewport.height), image_->height * fit_, viewport.y));
    }

    void paint_checkerboard(ID2D1RenderTarget& target, const Viewport& viewport) const
    {
        const D2D1_POINT_2F origin = image_origin(viewport);
        const D2D1_RECT_F area = D2D1::RectF(std::max(0.0F, origin.x), std::max(0.0F, origin.y),
                                             std::min(viewport.width, origin.x + image_->width * fit_),
                                             std::min(viewport.height, origin.y + image_->height * fit_));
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

    PictureProcess process_;
    PictureKind kind_;
    std::optional<D2D1_SIZE_F> image_;  // once it is loaded
    float fit_ = 1.0F;  // image units to DIPs at zoom 1
    D2D1_SIZE_F page_{};
    bool dark_ = false;

    ComPtr<ID2D1RenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> base_;
    ComPtr<ID2D1SolidColorBrush> square_;
    ComPtr<ID2D1Bitmap> bitmap_;
    PictureFrame drawn_;      // what bitmap_ shows
    PictureFrame requested_;  // what the process is drawing
    std::chrono::milliseconds patience_ = patience;  // left for the first picture
};

}  // namespace

namespace {

[[nodiscard]] std::unique_ptr<DocumentView> make_picture_view(std::string_view content, PictureKind kind)
{
    std::unique_ptr<PictureView> view;
    // Without the worker process there is no picture, but the caller can still show the source.
    const HRESULT result = guarded([&] { view = std::make_unique<PictureView>(content, kind); });
    if (FAILED(result) || !view->usable()) {
        return nullptr;
    }
    return view;
}

}  // namespace

std::unique_ptr<DocumentView> make_svg_view(std::wstring_view text)
{
    return make_picture_view(to_utf8(text), PictureKind::svg);
}

std::unique_ptr<DocumentView> make_image_view(std::span<const std::byte> bytes)
{
    return make_picture_view(std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()},
                             PictureKind::image);
}

}  // namespace previewer
