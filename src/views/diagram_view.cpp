// Shows the diagrams of a file, fitted to the width of the window.

#include "views/diagram_picture.h"
#include "views/markdown_document.h"
#include "views/views.h"

#include <algorithm>
#include <utility>

namespace previewer {
namespace {

constexpr float page_margin = 20.0F;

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
        scale_ = std::clamp(available / picture_->size().width, DiagramPicture::least_scale, 1.0F);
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
            std::wstring title = drawing.starts[i].title.substr(0, longest);
            if (title.empty()) {
                title = L"Diagram " + std::to_wstring(i + 1);
            }
            std::ranges::replace(title, L'\n', L' ');
            entries.push_back(OutlineEntry{std::move(title), 0, ScrollTarget{i}});
        }
        return entries;
    }

    double resolve(ScrollTarget target) override
    {
        const auto& starts = picture_->drawing().starts;
        return target.place < starts.size() && target.place > 0
                   ? static_cast<double>(page_margin + starts[target.place].top * scale_ - page_margin / 2.0F)
                   : 0.0;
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

// A reason as Markdown. Its characters are only text.
[[nodiscard]] std::wstring note_of(const std::wstring& problem)
{
    std::wstring note = L"> [!NOTE]\n> ";
    for (const wchar_t ch : problem) {
        const bool is_mark = ch > L' ' && ch < 0x7F && !(ch >= L'0' && ch <= L'9') && !(ch >= L'A' && ch <= L'Z') &&
                             !(ch >= L'a' && ch <= L'z');
        note += is_mark ? L"\\" : L"";
        note += ch == L'\n' ? L' ' : ch;
    }
    return note + L"\n\n";
}

// A code block, whose text can have such marks itself.
[[nodiscard]] std::wstring fenced(std::wstring_view text, std::wstring_view language)
{
    std::size_t length = 3;
    for (std::size_t i = 0, run = 0; i < text.size(); ++i) {
        run = text[i] == L'`' ? run + 1 : 0;
        length = std::max(length, run + 1);
    }
    const std::wstring fence(length, L'`');
    return fence + std::wstring{language} + L"\n" + std::wstring{text.substr(0, text.find_last_not_of(L" \n") + 1)} + L"\n" + fence + L"\n\n";
}

// The reason and the source, for diagrams that cannot be drawn, between those that can.
[[nodiscard]] std::unique_ptr<DocumentView> make_problem_view(DiagramLanguage language, const std::wstring& text,
                                                              const ParsedDiagrams& parsed, std::shared_ptr<Graphics> graphics)
{
    const std::wstring name = language == DiagramLanguage::plantuml ? L"plantuml" : L"mermaid";
    const std::wstring source_name = name + std::wstring{diagram_source_suffix};
    std::wstring page;
    for (const DiagramBlock& block : parsed.blocks) {
        page += block.problem.empty() ? fenced(block.source, name) : note_of(block.problem) + fenced(block.source, source_name);
    }
    if (page.empty()) {
        page = note_of(parsed.problem) + fenced(text, source_name);
    }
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
    return make_problem_view(language, text, parsed, std::move(graphics));
}

}  // namespace previewer
