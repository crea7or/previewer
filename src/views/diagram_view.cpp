// Shows the diagrams of a file, fitted to the width of the window.

#include "views/diagram_picture.h"
#include "views/views.h"

#include <algorithm>
#include <utility>

namespace previewer {
namespace {

constexpr float page_margin = 20.0F;
constexpr float least_scale = 0.6F;  // wider diagrams are scrolled, so that the text can be read

class DiagramView final : public DocumentView {
public:
    explicit DiagramView(std::shared_ptr<const DiagramPicture> picture) noexcept : picture_{std::move(picture)} {}

    void attach_device(ID2D1RenderTarget&, const BrushSet& brushes, const Theme&) override { brushes_ = brushes; }
    void detach_device() noexcept override { brushes_.reset(); }

    double layout(float width, float, double y) override
    {
        const float before = scale_;
        width_ = width;
        shown_width_ = width;
        const float available = std::max(1.0F, width - 2.0F * page_margin);
        scale_ = std::clamp(available / picture_->size().width, least_scale, 1.0F);
        return y > static_cast<double>(page_margin)
                   ? (y - static_cast<double>(page_margin)) * static_cast<double>(scale_ / before) + static_cast<double>(page_margin)
                   : y;
    }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        const float width = picture_->size().width * scale_ + 2.0F * page_margin;
        return {static_cast<double>(std::max(width, width_)),
                static_cast<double>(picture_->size().height * scale_ + 2.0F * page_margin)};
    }

    void prepare(const Viewport& viewport) override { shown_width_ = viewport.width; }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights& highlights) const override
    {
        if (brushes_) {
            const auto origin = D2D1::Point2F(static_cast<float>(static_cast<double>(left()) - viewport.x),
                                              static_cast<float>(static_cast<double>(page_margin) - viewport.y));
            picture_->paint(target, *brushes_, origin, scale_, D2D1::RectF(0.0F, 0.0F, viewport.width, viewport.height), highlights);
        }
    }

    [[nodiscard]] std::wstring_view text() override { return picture_->text(); }

    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        return picture_->position_at(static_cast<float>(x - static_cast<double>(left())) / scale_,
                                     static_cast<float>(y - static_cast<double>(page_margin)) / scale_);
    }

    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        const DrawingBox box = picture_->locate(position);
        return {static_cast<double>(left() + box.left * scale_), static_cast<double>(page_margin + box.top * scale_),
                box.width() * scale_, box.height() * scale_};
    }

    [[nodiscard]] bool has_outline() const noexcept override { return picture_->drawing().starts.size() > 1; }

    [[nodiscard]] std::vector<OutlineEntry> outline() override
    {
        constexpr std::size_t longest = 200;
        const Drawing& drawing = picture_->drawing();
        std::vector<OutlineEntry> entries;
        for (std::size_t i = 0; has_outline() && i < drawing.starts.size(); ++i) {
            const std::size_t first = drawing.starts[i];
            const bool has_title = first < drawing.labels.size() && drawing.labels[first].style == LabelStyle::title;
            std::wstring title = has_title ? drawing.labels[first].text.substr(0, longest) : L"Diagram " + std::to_wstring(i + 1);
            std::ranges::replace(title, L'\n', L' ');
            entries.push_back(OutlineEntry{std::move(title), 0, ScrollTarget{i}});
        }
        return entries;
    }

    double resolve(ScrollTarget target) override
    {
        const Drawing& drawing = picture_->drawing();
        const bool is_known = target.place < drawing.starts.size() && drawing.starts[target.place] < drawing.labels.size();
        return is_known ? static_cast<double>(drawing.labels[drawing.starts[target.place]].box.top * scale_) : 0.0;
    }

private:
    [[nodiscard]] float left() const noexcept
    {
        const float page = std::max(width_, shown_width_);
        return std::max(page_margin, (page - picture_->size().width * scale_) / 2.0F);
    }

    std::shared_ptr<const DiagramPicture> picture_;
    float width_ = 0.0F;
    float shown_width_ = 0.0F;
    float scale_ = 1.0F;
    std::optional<BrushSet> brushes_;
};

// The reason and the source, for diagrams that cannot be drawn.
[[nodiscard]] std::unique_ptr<DocumentView> make_problem_view(DiagramLanguage language, const std::wstring& text,
                                                              const std::wstring& problem, std::shared_ptr<Graphics> graphics)
{
    std::wstring page = L"> [!NOTE]\n> ";
    for (const wchar_t ch : problem) {
        const bool is_mark = ch > L' ' && ch < 0x7F && !(ch >= L'0' && ch <= L'9') && !(ch >= L'A' && ch <= L'Z') &&
                             !(ch >= L'a' && ch <= L'z');
        page += is_mark ? L"\\" : L"";
        page += ch == L'\n' ? L' ' : ch;
    }
    std::size_t fence = 3;
    for (std::size_t i = 0, run = 0; i < text.size(); ++i) {
        run = text[i] == L'`' ? run + 1 : 0;
        fence = std::max(fence, run + 1);
    }
    page += L"\n\n" + std::wstring(fence, L'`') + (language == DiagramLanguage::plantuml ? L"plantuml\n" : L"mermaid\n") +
            text.substr(0, text.find_last_not_of(L" \n") + 1) + L"\n" + std::wstring(fence, L'`') + L"\n";
    return make_markdown_view(std::move(page), std::move(graphics));
}

}  // namespace

std::unique_ptr<DocumentView> make_diagram_view(const std::wstring& text, DiagramLanguage language, std::shared_ptr<Graphics> graphics)
{
    if (text.size() > DiagramLimits::text) {
        return nullptr;
    }
    ParsedDiagrams parsed = parse_diagrams(language, text);
    if (parsed.problem.empty()) {
        if (auto picture = DiagramPicture::make(parsed.diagrams, *graphics)) {
            return std::make_unique<DiagramView>(std::move(picture));
        }
        parsed.problem = L"The diagram is too large to be drawn.";
    }
    return make_problem_view(language, text, parsed.problem, std::move(graphics));
}

}  // namespace previewer
