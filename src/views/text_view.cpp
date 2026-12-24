// Source code with line numbers. Only the visible rows ever get a text layout,
// so opening a file costs little more than finding its line breaks.

#include "core/error.h"
#include "highlight/css_color.h"
#include "highlight/lexer.h"
#include "highlight/outline.h"
#include "views/highlights.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace previewer {
namespace {

constexpr float font_size = 13.0F;
constexpr float padding = 8.0F;
constexpr unsigned tab_columns = 4;
// Longer lines (minified files) continue on extra rows: DirectWrite is slow on huge layouts.
constexpr unsigned max_row_columns = 1000;
constexpr std::size_t max_bracket_lines = 50'000;  // to look through for the other bracket

[[nodiscard]] constexpr bool is_wide(wchar_t ch) noexcept
{
    return ch >= 0x1100 && !(ch >= 0xDC00 && ch <= 0xDFFF) && !(ch >= 0x2000 && ch < 0x2E80);
}

class TextView final : public DocumentView {
public:
    TextView(std::wstring text, Language language, bool truncated, std::shared_ptr<Graphics> graphics)
        : text_{std::move(text)}, content_size_{text_.size()}, language_{language}, graphics_{std::move(graphics)},
          format_{graphics_->make_format(graphics_->code_font(), font_size)},
          number_format_{graphics_->make_format(graphics_->code_font(), font_size)}
    {
        if (truncated) {
            text_ += L"\n\n[The file is too large. Only its beginning is shown.]";
        }
        measure_font();
        index_lines();
    }

    void attach_device(ID2D1RenderTarget& target, const BrushSet& brushes, const Theme& theme) override
    {
        target_ = &target;
        brushes_ = brushes;
        background_ = theme[ThemeColor::background];
        rows_cache_.clear();
    }
    void detach_device() noexcept override
    {
        rows_cache_.clear();
        brushes_.reset();
        target_.Reset();
    }

    double layout(float, float, double y) override { return y; }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        return {static_cast<double>(gutter_width_ + 2.0F * padding + static_cast<float>(widest_row_) * column_width_),
                static_cast<double>(rows_.size()) * row_height() + 2.0 * static_cast<double>(padding)};
    }

    void prepare(const Viewport& viewport) override
    {
        const double top = std::max(0.0, viewport.y - static_cast<double>(padding));
        const double bottom = std::max(0.0, viewport.bottom() - static_cast<double>(padding));
        const auto first = std::min(rows_.size(), static_cast<std::size_t>(top / row_height()));
        const auto last = std::min(rows_.size(), static_cast<std::size_t>(std::ceil(bottom / row_height())));

        std::vector<CachedRow> next;
        next.reserve(last - first);
        for (std::size_t row = first; row < last; ++row) {
            const bool cached = row >= first_cached_ && row - first_cached_ < rows_cache_.size();
            next.push_back(cached ? std::move(rows_cache_[row - first_cached_]) : make_row(row));
        }
        rows_cache_ = std::move(next);
        first_cached_ = first;
    }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights& highlights) const override
    {
        if (!brushes_) {
            return;
        }
        const auto x = static_cast<float>(static_cast<double>(gutter_width_ + padding) - viewport.x);
        const auto y_of = [&](std::size_t index) {
            return static_cast<float>(static_cast<double>(padding) +
                                      static_cast<double>(first_cached_ + index) * row_height() - viewport.y);
        };
        for (std::size_t i = 0; i < rows_cache_.size(); ++i) {
            for (const ColorBox& color : rows_cache_[i].colors) {
                const D2D1_RECT_F& box = color.box;
                const float y = y_of(i);
                target.FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(x + box.left, y + box.top, x + box.right, y + box.bottom), 3.0F, 3.0F),
                    color.brush.Get());
            }
            paint_row_highlights(target, highlights, i, D2D1::Point2F(x, y_of(i)));
            target.DrawTextLayout(D2D1::Point2F(x, y_of(i)), rows_cache_[i].text.Get(), (*brushes_)[ThemeColor::text],
                                  D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
        // The gutter stays in place and covers text scrolled sideways.
        target.FillRectangle(D2D1::RectF(0.0F, 0.0F, gutter_width_, viewport.height),
                             (*brushes_)[ThemeColor::background]);
        for (std::size_t i = 0; i < rows_cache_.size(); ++i) {
            if (rows_cache_[i].number) {
                target.DrawTextLayout(D2D1::Point2F(0.0F, y_of(i)), rows_cache_[i].number.Get(),
                                      (*brushes_)[ThemeColor::muted]);
            }
        }
    }

    [[nodiscard]] std::wstring_view text() override { return std::wstring_view{text_}.substr(0, content_size_); }

    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        const double row = std::floor((y - static_cast<double>(padding)) / row_height());
        if (row < 0.0) {
            return 0;
        }
        if (row >= static_cast<double>(rows_.size())) {
            return content_size_;
        }
        const auto index = static_cast<std::size_t>(row);
        const auto left = static_cast<float>(x - static_cast<double>(gutter_width_ + padding));
        const std::size_t offset = left <= 0.0F ? 0 : offset_at(*layout_of(index).Get(), left, 0.0F);
        return std::min(rows_[index].start + std::min<std::size_t>(offset, rows_[index].length), content_size_);
    }

    [[nodiscard]] std::optional<BracketPair> brackets_at(std::size_t position) override
    {
        if (language_ == Language::hex_dump || language_ == Language::plain) {
            return std::nullopt;
        }
        for (const std::size_t place : {position, position - 1}) {  // after the caret first
            if (place < content_size_ && is_bracket(text_[place]) && is_code(place)) {
                const auto other = other_bracket(place);
                return other ? std::optional{BracketPair{place, *other}} : std::nullopt;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        const std::size_t index = row_of(position);
        const auto offset = static_cast<UINT32>(std::min<std::size_t>(position - rows_[index].start, rows_[index].length));
        float x = 0.0F;
        float y = 0.0F;
        DWRITE_HIT_TEST_METRICS hit{};
        check(layout_of(index)->HitTestTextPosition(offset, FALSE, &x, &y, &hit));
        return {static_cast<double>(gutter_width_ + padding + x),
                static_cast<double>(padding) + static_cast<double>(index) * row_height(), hit.width, row_height_};
    }

    [[nodiscard]] bool has_outline() const noexcept override { return has_symbols(language_); }

    [[nodiscard]] std::vector<OutlineEntry> outline() override
    {
        std::vector<OutlineEntry> entries;
        for (Symbol& symbol : find_symbols(language_, text())) {
            entries.push_back(OutlineEntry{std::move(symbol.title), symbol.level, ScrollTarget{symbol.position}});
        }
        return entries;
    }

    double resolve(ScrollTarget target) override { return static_cast<double>(row_of(target.place)) * row_height(); }

private:
    struct Row {
        std::uint32_t start = 0;
        std::uint32_t length = 0;
        std::uint32_t line = 0;

        [[nodiscard]] std::uint32_t end() const noexcept { return start + length; }
    };
    // Shows a colour of a style sheet behind its name.
    struct ColorBox {
        D2D1_RECT_F box{};
        ComPtr<ID2D1SolidColorBrush> brush;
    };
    struct CachedRow {
        ComPtr<IDWriteTextLayout> text;
        std::vector<ColorBox> colors;
        ComPtr<IDWriteTextLayout> number;  // null on continuation rows
    };

    [[nodiscard]] double row_height() const noexcept { return static_cast<double>(row_height_); }

    [[nodiscard]] std::size_t row_of(std::size_t position) const noexcept
    {
        const auto next = std::ranges::upper_bound(rows_, position, {}, &Row::start);
        return static_cast<std::size_t>(next - rows_.begin()) - 1;  // the first row starts at 0
    }

    // --- brackets ----------------------------------------------------------

    static constexpr std::wstring_view brackets_ = L"()[]{}";  // each with its partner

    [[nodiscard]] static bool is_bracket(wchar_t ch) noexcept { return brackets_.find(ch) != std::wstring_view::npos; }

    [[nodiscard]] std::size_t line_of(std::size_t position) const noexcept { return rows_[row_of(position)].line; }

    // Brackets in comments and strings do not count, nor do those in the quoted names of JSON.
    [[nodiscard]] bool is_code(std::size_t position)
    {
        const auto& tokens = tokens_of(line_of(position));
        const auto token = std::ranges::upper_bound(tokens, position, {}, [](const Token& t) { return t.start + t.length; });
        return token == tokens.end() || token->start > position ||
               (token->kind != TokenKind::comment && token->kind != TokenKind::string &&
                !(token->kind == TokenKind::attribute && (text_[token->start] == L'"' || text_[token->start] == L'\'')));
    }

    [[nodiscard]] std::optional<std::size_t> other_bracket(std::size_t position)
    {
        const std::size_t kind = brackets_.find(text_[position]);
        const bool forward = kind % 2 == 0;
        const wchar_t same = text_[position];
        const wchar_t partner = brackets_[forward ? kind + 1 : kind - 1];
        const std::size_t first_line = line_of(position);
        std::size_t open = 0;
        for (std::size_t step = 0; step < max_bracket_lines; ++step) {
            if (forward ? first_line + step >= line_count() : step > first_line) {
                break;
            }
            const std::size_t line = forward ? first_line + step : first_line - step;
            const LineRange range = line_range(line);
            const std::size_t begin = forward && step == 0 ? position : range.begin;
            const std::size_t end = !forward && step == 0 ? position + 1 : range.end;
            for (std::size_t i = 0; begin + i < end; ++i) {
                const std::size_t place = forward ? begin + i : end - 1 - i;
                const wchar_t ch = text_[place];
                if ((ch != same && ch != partner) || !is_code(place)) {
                    continue;
                }
                open += ch == same ? 1U : 0U;
                if (ch == partner && --open == 0) {
                    return place < content_size_ ? std::optional{place} : std::nullopt;
                }
            }
        }
        return std::nullopt;
    }

    // Uncoloured unless the row is on the screen.
    [[nodiscard]] ComPtr<IDWriteTextLayout> layout_of(std::size_t index) const
    {
        if (index >= first_cached_ && index - first_cached_ < rows_cache_.size()) {
            return rows_cache_[index - first_cached_].text;
        }
        return graphics_->make_layout(std::wstring_view{text_}.substr(rows_[index].start, rows_[index].length),
                                      *format_.Get(), 1.0e6F);
    }

    void paint_row_highlights(ID2D1RenderTarget& target, const Highlights& highlights, std::size_t cached,
                              D2D1_POINT_2F origin) const
    {
        const Row& row = rows_[first_cached_ + cached];
        IDWriteTextLayout& layout = *rows_cache_[cached].text.Get();
        for (const std::size_t bracket : highlights.brackets.value_or(BracketPair{text_.size(), text_.size()})) {
            if (bracket >= row.start && bracket < row.end()) {
                for (const D2D1_RECT_F& box : boxes_of(layout, TextRange{bracket - row.start, bracket - row.start + 1})) {
                    const D2D1_RECT_F place = D2D1::RectF(origin.x + box.left, origin.y + 1.0F, origin.x + box.right,
                                                          origin.y + row_height_ - 1.0F);
                    target.FillRectangle(place, (*brushes_)[ThemeColor::match]);
                }
            }
        }
        paint_highlights(target, *brushes_, highlights, layout, TextRange{row.start, row.end()}, origin);
        // A selected line break shows as a narrow box, which also makes empty lines visible.
        const TextRange& selection = highlights.selection;
        const bool ends_line = row.end() < content_size_ && text_[row.end()] == L'\n';
        if (ends_line && selection.begin <= row.end() && selection.end > row.end()) {
            const float left = origin.x + metrics_of(layout).widthIncludingTrailingWhitespace;
            target.FillRectangle(D2D1::RectF(left, origin.y, left + column_width_ * 0.6F, origin.y + row_height_),
                                 (*brushes_)[ThemeColor::selection]);
        }
    }

    void measure_font()
    {
        constexpr std::wstring_view sample = L"0000000000";
        const auto metrics = metrics_of(*graphics_->make_layout(sample, *format_.Get(), 1.0e6F).Get());
        column_width_ = metrics.width / static_cast<float>(sample.size());
        row_height_ = std::ceil(metrics.height * 1.1F);
        for (IDWriteTextFormat* format : {format_.Get(), number_format_.Get()}) {
            check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            // Fixed spacing keeps rows aligned when a fallback font is taller.
            check(format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, row_height_, row_height_ * 0.78F));
        }
        check(format_->SetIncrementalTabStop(column_width_ * static_cast<float>(tab_columns)));
        check(number_format_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING));
    }

    void index_lines()
    {
        const auto size = static_cast<std::uint32_t>(text_.size());
        std::uint32_t row_start = 0;
        std::uint32_t line = 0;
        unsigned columns = 0;
        line_starts_.push_back(0);

        const auto end_row = [&](std::uint32_t end) {
            rows_.push_back(Row{row_start, end - row_start, line});
            widest_row_ = std::max(widest_row_, columns);
            columns = 0;
        };
        for (std::uint32_t i = 0; i < size; ++i) {
            const wchar_t ch = text_[i];
            if (ch == L'\n') {
                end_row(i);
                row_start = i + 1;
                line_starts_.push_back(row_start);
                ++line;
                continue;
            }
            if (columns >= max_row_columns && !(ch >= 0xDC00 && ch <= 0xDFFF)) {
                end_row(i);
                row_start = i;
            }
            columns += ch == L'\t' ? tab_columns - columns % tab_columns : is_wide(ch) ? 2U : 1U;
        }
        if (row_start < size || rows_.empty()) {
            end_row(size);
            line_starts_.push_back(size + 1);  // as if a line break followed
        } else {
            line_starts_.back() = size;  // the last line break ends the file, it starts no line
        }
        line_states_.push_back(LexState{});

        const auto digits = line_name(line_count()).size();
        gutter_width_ = static_cast<float>(std::max<std::size_t>(digits, 3) + 2) * column_width_;
    }

    // A hex dump has the position of the first byte in place of a line number.
    [[nodiscard]] std::wstring line_name(std::size_t line) const
    {
        if (language_ != Language::hex_dump) {
            return std::to_wstring(line + 1);
        }
        std::array<wchar_t, 20> name{};
        const int length = ::swprintf_s(name.data(), name.size(), L"%08zX", line * hex_line_bytes);
        return std::wstring{name.data(), static_cast<std::size_t>(std::max(length, 0))};
    }

    [[nodiscard]] ThemeColor color_for(TokenKind kind) const noexcept
    {
        const bool is_zero = language_ == Language::hex_dump && kind == TokenKind::comment;
        return is_zero ? ThemeColor::muted : color_of(kind);
    }

    [[nodiscard]] std::size_t line_count() const noexcept { return line_starts_.size() - 1; }

    [[nodiscard]] LineRange line_range(std::size_t line) const noexcept
    {
        return {line_starts_[line], std::min<std::size_t>(line_starts_[line + 1] - 1, text_.size())};
    }

    // Tokens of a line. The last result is kept because long lines cover many rows.
    [[nodiscard]] const std::vector<Token>& tokens_of(std::size_t line)
    {
        if (tokens_line_ == line) {
            return tokens_;
        }
        tokens_line_ = line_count();  // not valid while we work
        while (line_states_.size() <= line) {
            tokens_.clear();
            const std::size_t known = line_states_.size() - 1;
            line_states_.push_back(lex_line(language_, text_, line_range(known), line_states_[known], tokens_));
        }
        tokens_.clear();
        const LexState next = lex_line(language_, text_, line_range(line), line_states_[line], tokens_);
        if (line_states_.size() == line + 1) {
            line_states_.push_back(next);
        }
        tokens_line_ = line;
        return tokens_;
    }

    [[nodiscard]] CachedRow make_row(std::size_t index)
    {
        const Row row = rows_[index];
        CachedRow cached;
        cached.text = graphics_->make_layout(std::wstring_view{text_}.substr(row.start, row.length), *format_.Get(),
                                             1.0e6F);
        if (brushes_ && language_ != Language::plain && row.start <= content_size_) {
            const auto& tokens = tokens_of(row.line);
            const std::uint32_t row_end = row.start + row.length;
            auto token = std::ranges::upper_bound(tokens, row.start, {},
                                                  [](const Token& t) { return t.start + t.length; });
            for (; token != tokens.end() && token->start < row_end; ++token) {
                const std::uint32_t begin = std::max(token->start, row.start);
                const std::uint32_t end = std::min(token->start + token->length, row_end);
                check(cached.text->SetDrawingEffect((*brushes_)[color_for(token->kind)],
                                                    DWRITE_TEXT_RANGE{begin - row.start, end - begin}));
            }
            if (language_ == Language::css || language_ == Language::html) {
                add_colors(cached, row, tokens);
            }
        }
        const bool is_note = row.start > content_size_;
        if (row.start == line_starts_[row.line] && !is_note) {
            cached.number = graphics_->make_layout(line_name(row.line), *number_format_.Get(), gutter_width_ - column_width_);
        }
        return cached;
    }

    void add_colors(CachedRow& cached, const Row& row, const std::vector<Token>& tokens) const
    {
        std::vector<std::pair<TextRange, ComPtr<ID2D1SolidColorBrush>>> fills;
        // Only the tokens of this row: a line can have thousands of rows. rgb() may begin in the row before.
        const auto ends_before = [](std::uint32_t place) {
            return [place](const Token& token) { return token.start + token.length <= place; };
        };
        const std::uint32_t from = row.start - std::min(row.start, max_color_length);
        const auto first = std::ranges::partition_point(tokens, ends_before(from));
        const auto last = std::ranges::partition_point(first, tokens.end(),
                                                       [&row](const Token& token) { return token.start < row.end(); });
        for (const ColorSpan& span : find_css_colors(text_, line_range(row.line), std::span{first, last})) {
            const std::uint32_t begin = std::max(span.start, row.start);
            const std::uint32_t end = std::min(span.start + span.length, row.end());
            if (begin >= end || !target_) {
                continue;
            }
            const auto blend = [alpha = span.color.alpha](std::uint8_t value, float behind) {
                return static_cast<float>(value) / 255.0F * alpha + behind * (1.0F - alpha);
            };
            const D2D1_COLOR_F color = D2D1::ColorF(blend(span.color.r, background_.r), blend(span.color.g, background_.g),
                                                    blend(span.color.b, background_.b));
            ComPtr<ID2D1SolidColorBrush> fill;
            ComPtr<ID2D1SolidColorBrush> ink;
            const bool is_light = color.r * 0.299F + color.g * 0.587F + color.b * 0.114F > 0.55F;
            check(target_->CreateSolidColorBrush(color, &fill));
            check(target_->CreateSolidColorBrush(D2D1::ColorF(is_light ? D2D1::ColorF::Black : D2D1::ColorF::White), &ink));
            check(cached.text->SetDrawingEffect(ink.Get(), DWRITE_TEXT_RANGE{begin - row.start, end - begin}));
            fills.emplace_back(TextRange{begin - row.start, end - row.start}, fill);
        }
        // Measured after all changes, as every change makes DirectWrite arrange the whole row again.
        for (const auto& [range, fill] : fills) {
            for (const D2D1_RECT_F& box : boxes_of(*cached.text.Get(), range)) {
                cached.colors.push_back(
                    ColorBox{D2D1::RectF(box.left - 2.0F, 1.0F, box.right + 2.0F, row_height_ - 1.0F), fill});
            }
        }
    }

    std::wstring text_;
    std::size_t content_size_;  // without the note about a truncated file
    Language language_;
    std::shared_ptr<Graphics> graphics_;
    ComPtr<IDWriteTextFormat> format_;
    ComPtr<IDWriteTextFormat> number_format_;
    float column_width_ = 0.0F;
    float row_height_ = 0.0F;
    float gutter_width_ = 0.0F;

    std::vector<Row> rows_;
    std::vector<std::uint32_t> line_starts_;  // one more entry than lines
    unsigned widest_row_ = 0;

    std::vector<LexState> line_states_;  // state at the start of each line lexed so far
    std::vector<Token> tokens_;
    std::size_t tokens_line_ = static_cast<std::size_t>(-1);

    ComPtr<ID2D1RenderTarget> target_;
    std::optional<BrushSet> brushes_;
    D2D1_COLOR_F background_{};
    std::vector<CachedRow> rows_cache_;
    std::size_t first_cached_ = 0;
};

}  // namespace

std::unique_ptr<DocumentView> make_text_view(std::wstring text, Language language, bool truncated,
                                             std::shared_ptr<Graphics> graphics)
{
    return std::make_unique<TextView>(std::move(text), language, truncated, std::move(graphics));
}

}  // namespace previewer
