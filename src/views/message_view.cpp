#include "core/error.h"
#include "views/views.h"

#include <algorithm>

namespace previewer {
namespace {

class MessageView final : public DocumentView {
public:
    MessageView(std::wstring message, std::shared_ptr<Graphics> graphics)
        : message_{std::move(message)}, graphics_{std::move(graphics)}, format_{graphics_->make_format(L"Segoe UI", 14.0F)}
    {
        check(format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
    }

    void attach_device(ID2D1RenderTarget&, const BrushSet& brushes, const Theme&) override
    {
        brush_ = brushes[ThemeColor::muted];
    }
    void detach_device() noexcept override { brush_.Reset(); }

    double layout(float width, float height, double) override
    {
        const float text_width = std::max(1.0F, width - 2.0F * margin);
        text_ = graphics_->make_layout(message_, *format_.Get(), text_width);
        top_ = std::max(margin, (height - metrics_of(*text_.Get()).height) / 2.0F);
        return 0.0;
    }

    [[nodiscard]] DocumentSize size() const noexcept override { return {}; }
    void prepare(const Viewport&) override {}

    void paint(ID2D1RenderTarget& target, const Viewport&, const Highlights&) const override
    {
        if (text_ && brush_) {
            target.DrawTextLayout(D2D1::Point2F(margin, top_), text_.Get(), brush_.Get());
        }
    }

private:
    static constexpr float margin = 16.0F;

    std::wstring message_;
    std::shared_ptr<Graphics> graphics_;
    ComPtr<IDWriteTextFormat> format_;
    ComPtr<IDWriteTextLayout> text_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    float top_ = 0.0F;
};

}  // namespace

std::unique_ptr<DocumentView> make_message_view(std::wstring message, std::shared_ptr<Graphics> graphics)
{
    return std::make_unique<MessageView>(std::move(message), std::move(graphics));
}

}  // namespace previewer
