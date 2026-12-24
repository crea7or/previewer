// A table with fixed column names and row numbers. Only the visible cells get a text layout.

#include "core/error.h"
#include "views/highlights.h"
#include "views/table_document.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>

namespace previewer {
namespace {

constexpr float font_size = 13.0F;
constexpr float cell_padding = 8.0F;
constexpr float min_column = 24.0F;
constexpr float max_column = 420.0F;  // longer cells end in an ellipsis
constexpr float wide_character = 14.0F;
constexpr float bold_factor = 1.1F;  // column names are bold
constexpr std::size_t max_cell_characters = 400;
constexpr std::size_t rows_that_decide_alignment = 1000;

class TableView final : public DocumentView {
public:
    TableView(TableDocument table, bool truncated, std::shared_ptr<Graphics> graphics)
        : table_{std::move(table)}, graphics_{std::move(graphics)}, truncated_{truncated},
          first_row_{table_.has_header ? 1U : 0U}
    {
        make_formats();
        measure_columns();
        find_number_columns();
    }

    void attach_device(ID2D1RenderTarget&, const BrushSet& brushes, const Theme&) override { brushes_ = brushes; }
    void detach_device() noexcept override { brushes_.reset(); }

    double layout(float, float, double y) override { return y; }

    [[nodiscard]] float header_height() const noexcept override { return table_.has_header ? row_height_ : 0.0F; }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        const std::size_t rows = table_.row_count() + (truncated_ ? 2 : 0);
        return {static_cast<double>(gutter_width_) + column_starts_.back() + 1.0,
                static_cast<double>(rows) * static_cast<double>(row_height_) + 1.0};
    }

    void prepare(const Viewport& viewport) override
    {
        view_ = viewport;
        const std::size_t body = table_.row_count() - first_row_;
        const auto index = [&](double y) {
            return std::min(body, static_cast<std::size_t>(std::max(0.0, y) / static_cast<double>(row_height_)));
        };
        Cells next;
        next.first_row = first_row_ + index(viewport.y);
        next.last_row = std::min(table_.row_count(), first_row_ + index(viewport.bottom()) + 1);
        next.first_column = column_at(viewport.x);
        next.last_column =
            std::min<std::size_t>(table_.columns, column_at(viewport.x + static_cast<double>(viewport.width)) + 1);
        if (table_.has_header) {
            append_row(next, 0);
        }
        for (std::size_t row = next.first_row; row < next.last_row; ++row) {
            append_row(next, row);
        }
        cells_ = std::move(next);
    }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights& highlights) const override
    {
        if (!brushes_) {
            return;
        }
        const BrushSet& brushes = *brushes_;
        const float right = std::min(viewport.width, column_left(table_.columns) + 1.0F);
        const auto fill = [&](float x0, float y0, float x1, float y1, ThemeColor color) {
            target.FillRectangle(D2D1::RectF(x0, y0, x1, y1), brushes[color]);
        };
        for (std::size_t row = cells_.first_row; row < cells_.last_row; ++row) {
            paint_row(target, highlights, row);
            const float bottom = row_top(row) + row_height_;
            fill(0.0F, bottom - 1.0F, right, bottom, ThemeColor::table_header);
        }
        const float body_bottom = row_top(table_.row_count());
        for (std::size_t column = cells_.first_column; column <= cells_.last_column; ++column) {
            const float x = column_left(column);
            fill(x - 1.0F, 0.0F, x, std::min(viewport.height, body_bottom), ThemeColor::table_header);
        }

        // The row numbers and the column names stay in place and cover what scrolls below them.
        fill(0.0F, 0.0F, gutter_width_ - 1.0F, viewport.height, ThemeColor::background);
        for (std::size_t row = cells_.first_row; row < cells_.last_row; ++row) {
            const auto& number = cells_.numbers[row - cells_.first_row];
            target.DrawTextLayout(D2D1::Point2F(0.0F, row_top(row)), number.Get(), brushes[ThemeColor::muted]);
        }
        if (truncated_ && body_bottom < viewport.height) {
            target.DrawTextLayout(D2D1::Point2F(cell_padding, body_bottom + row_height_), note_.Get(),
                                  brushes[ThemeColor::muted]);
        }
        if (table_.has_header) {
            fill(0.0F, 0.0F, viewport.width, row_height_, ThemeColor::table_header);
            target.PushAxisAlignedClip(D2D1::RectF(gutter_width_, 0.0F, viewport.width, row_height_),
                                       D2D1_ANTIALIAS_MODE_ALIASED);
            paint_row(target, highlights, 0);
            target.PopAxisAlignedClip();
            fill(0.0F, row_height_ - 1.0F, viewport.width, row_height_, ThemeColor::border);
        }
    }

    [[nodiscard]] std::wstring_view text() override { return table_.text; }

    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        std::size_t row = 0;
        if (y >= static_cast<double>(header_height())) {
            const double index = (y - static_cast<double>(header_height())) / static_cast<double>(row_height_);
            if (index >= static_cast<double>(table_.row_count() - first_row_)) {
                return table_.text.size();
            }
            row = first_row_ + static_cast<std::size_t>(std::max(0.0, index));
        }
        if (x - view_.x < static_cast<double>(gutter_width_)) {
            return table_.cells[table_.rows[row]];
        }
        const std::size_t column = column_at(x);
        if (column >= table_.cell_count(row)) {
            return table_.cells[table_.rows[row + 1]] - 1;
        }
        const std::size_t cell = table_.rows[row] + column;
        const double left = static_cast<double>(gutter_width_ + cell_padding) + column_starts_[column];
        const std::size_t offset = offset_at(*layout_of(row, column).Get(), static_cast<float>(x - left), 0.0F);
        return table_.cells[cell] + std::min(offset, table_.cell(cell).size());
    }

    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        const auto last_start = [](const std::vector<std::uint32_t>& starts, std::size_t value) {
            const auto next = std::upper_bound(starts.begin(), starts.end() - 1, value);
            return static_cast<std::size_t>(next - starts.begin()) - 1;  // the first one is 0
        };
        const std::size_t cell = last_start(table_.cells, position);
        const std::size_t row = last_start(table_.rows, cell);
        const std::size_t column = cell - table_.rows[row];
        float x = 0.0F;
        float y = 0.0F;
        DWRITE_HIT_TEST_METRICS hit{};
        const std::size_t offset = std::min(position - table_.cells[cell], shown_text(cell).size());
        check(layout_of(row, column)->HitTestTextPosition(static_cast<UINT32>(offset), FALSE, &x, &y, &hit));
        // The column names are always in view, so any place in view will do for them.
        const double top = row < first_row_
                               ? view_.y + static_cast<double>(view_.height / 2.0F)
                               : static_cast<double>(row) * static_cast<double>(row_height_);
        return {static_cast<double>(gutter_width_ + cell_padding + x) + column_starts_[column], top, hit.width,
                row_height_};
    }

private:
    using Layout = ComPtr<IDWriteTextLayout>;

    // The layouts of the visible cells: the column names, then the rows.
    struct Cells {
        std::size_t first_row = 0;
        std::size_t last_row = 0;
        std::size_t first_column = 0;
        std::size_t last_column = 0;
        std::vector<Layout> layouts;  // null where a row is too short
        std::vector<Layout> numbers;

        [[nodiscard]] std::size_t width() const noexcept { return last_column - first_column; }
    };

    void make_formats()
    {
        const std::wstring family = L"Segoe UI";
        format_ = graphics_->make_format(family, font_size);
        header_format_ = graphics_->make_format(family, font_size, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        const float height = metrics_of(*graphics_->make_layout(L"0", *format_.Get(), max_column).Get()).height;
        row_height_ = std::ceil(height) + 6.0F;
        for (IDWriteTextFormat* format : {format_.Get(), header_format_.Get()}) {
            check(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP));
            // Fixed spacing keeps rows aligned when a fallback font is taller.
            check(format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, row_height_, row_height_ * 0.7F));
            ComPtr<IDWriteInlineObject> ellipsis;
            check(graphics_->dwrite().CreateEllipsisTrimmingSign(format, &ellipsis));
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            check(format->SetTrimming(&trimming, ellipsis.Get()));
        }
        if (truncated_) {
            note_ = graphics_->make_layout(L"[The file is too large. Only its beginning is shown.]", *format_.Get(),
                                           1000.0F);
        }
    }

    // Adds up character widths: laying out every cell would take far too long.
    void measure_columns()
    {
        std::array<float, 128> advances{};
        std::wstring printable;
        for (wchar_t ch = L' '; ch < 127; ++ch) {
            printable += ch;
        }
        for (std::size_t i = 0; i < printable.size(); ++i) {
            const auto layout = graphics_->make_layout(std::wstring_view{printable}.substr(i, 1), *format_.Get(), 100.0F);
            advances[printable[i]] = metrics_of(*layout.Get()).widthIncludingTrailingWhitespace;
        }
        std::vector<float> widths(table_.columns, min_column);
        for (std::size_t row = 0; row < table_.row_count(); ++row) {
            const float factor = row < first_row_ ? bold_factor : 1.0F;
            for (std::uint32_t column = 0; column < table_.cell_count(row); ++column) {
                float width = 2.0F * cell_padding + 2.0F;
                for (const wchar_t ch : table_.cell(table_.rows[row] + column)) {
                    width += (ch < advances.size() ? advances[ch] : wide_character) * factor;
                    if (width >= max_column) {
                        break;
                    }
                }
                widths[column] = std::max(widths[column], std::ceil(std::min(width, max_column)));
            }
        }
        column_starts_.reserve(widths.size() + 1);
        column_starts_.push_back(0.0);
        for (const float width : widths) {
            column_starts_.push_back(column_starts_.back() + static_cast<double>(width));
        }
        const auto digits = std::max<std::size_t>(std::to_wstring(table_.row_count()).size(), 2);
        gutter_width_ = std::ceil(static_cast<float>(digits) * advances[L'0']) + 2.0F * cell_padding;
    }

    void find_number_columns()
    {
        is_number_column_.assign(table_.columns, false);
        std::vector<bool> has_text(table_.columns, false);
        const std::size_t last = std::min(table_.row_count(), rows_that_decide_alignment);
        for (std::size_t row = first_row_; row < last; ++row) {
            for (std::uint32_t column = 0; column < table_.cell_count(row); ++column) {
                const auto cell = table_.cell(table_.rows[row] + column);
                if (is_number(cell)) {
                    is_number_column_[column] = true;
                } else if (!cell.empty()) {
                    has_text[column] = true;
                }
            }
        }
        for (std::size_t column = 0; column < has_text.size(); ++column) {
            is_number_column_[column] = is_number_column_[column] && !has_text[column];
        }
    }

    // The column under a document position, the last one for positions further right.
    [[nodiscard]] std::size_t column_at(double x) const noexcept
    {
        const auto next = std::ranges::upper_bound(column_starts_, x - static_cast<double>(gutter_width_));
        const auto index = static_cast<std::size_t>(next - column_starts_.begin());
        return std::clamp<std::size_t>(index, 1, table_.columns) - 1;
    }

    // Both relative to the viewport.
    [[nodiscard]] float column_left(std::size_t column) const noexcept
    {
        return static_cast<float>(static_cast<double>(gutter_width_) + column_starts_[column] - view_.x);
    }
    [[nodiscard]] float row_top(std::size_t row) const noexcept
    {
        return static_cast<float>(static_cast<double>(row) * static_cast<double>(row_height_) - view_.y);
    }

    // Very long cells are cut anyway, so spare DirectWrite the rest.
    [[nodiscard]] std::wstring_view shown_text(std::size_t cell) const noexcept
    {
        return table_.cell(cell).substr(0, max_cell_characters);
    }

    [[nodiscard]] Layout make_cell(std::size_t row, std::size_t column) const
    {
        const auto width = static_cast<float>(column_starts_[column + 1] - column_starts_[column]);
        auto layout = graphics_->make_layout(shown_text(table_.rows[row] + column),
                                             row < first_row_ ? *header_format_.Get() : *format_.Get(),
                                             width - 2.0F * cell_padding);
        if (is_number_column_[column]) {
            check(layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING));
        }
        return layout;
    }

    [[nodiscard]] const Layout* cached(std::size_t row, std::size_t column) const noexcept
    {
        const bool is_header = row < first_row_;
        if (column < cells_.first_column || column >= cells_.last_column ||
            (!is_header && (row < cells_.first_row || row >= cells_.last_row))) {
            return nullptr;
        }
        const std::size_t index = is_header ? 0 : row - cells_.first_row + first_row_;
        const std::size_t place = index * cells_.width() + column - cells_.first_column;
        return place < cells_.layouts.size() && cells_.layouts[place] ? std::addressof(cells_.layouts[place]) : nullptr;
    }

    [[nodiscard]] Layout layout_of(std::size_t row, std::size_t column) const
    {
        const Layout* const known = cached(row, column);
        return known != nullptr ? *known : make_cell(row, column);
    }

    void append_row(Cells& cells, std::size_t row) const
    {
        for (std::size_t column = cells.first_column; column < cells.last_column; ++column) {
            cells.layouts.push_back(column < table_.cell_count(row) ? layout_of(row, column) : nullptr);
        }
        if (row < first_row_) {
            return;
        }
        if (row >= cells_.first_row && row - cells_.first_row < cells_.numbers.size()) {
            cells.numbers.push_back(cells_.numbers[row - cells_.first_row]);
            return;
        }
        const auto number = std::to_wstring(row + 1 - first_row_);
        cells.numbers.push_back(graphics_->make_layout(number, *format_.Get(), gutter_width_ - cell_padding));
        check(cells.numbers.back()->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING));
    }

    void paint_row(ID2D1RenderTarget& target, const Highlights& highlights, std::size_t row) const
    {
        const float top = row < first_row_ ? 0.0F : row_top(row);
        const std::size_t end = std::min<std::size_t>(cells_.last_column, table_.cell_count(row));
        for (std::size_t column = cells_.first_column; column < end; ++column) {
            const Layout* const layout = cached(row, column);
            if (layout == nullptr) {
                continue;
            }
            const std::size_t cell = table_.rows[row] + column;
            const auto origin = D2D1::Point2F(column_left(column) + cell_padding, top);
            const TextRange piece{table_.cells[cell], table_.cells[cell] + shown_text(cell).size()};
            paint_highlights(target, *brushes_, highlights, *layout->Get(), piece, origin);
            target.DrawTextLayout(origin, layout->Get(), (*brushes_)[ThemeColor::text],
                                  D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
    }

    TableDocument table_;
    std::shared_ptr<Graphics> graphics_;
    bool truncated_;
    std::size_t first_row_;  // 1 if the first one is the header
    ComPtr<IDWriteTextFormat> format_;
    ComPtr<IDWriteTextFormat> header_format_;
    Layout note_;
    float row_height_ = 0.0F;
    float gutter_width_ = 0.0F;
    std::vector<double> column_starts_;  // one more entry than columns
    std::vector<bool> is_number_column_;

    std::optional<BrushSet> brushes_;
    Viewport view_;  // of the last prepare()
    Cells cells_;
};

}  // namespace

std::unique_ptr<DocumentView> make_table_view(std::wstring_view text, std::optional<wchar_t> separator, bool truncated,
                                              std::shared_ptr<Graphics> graphics)
{
    TableDocument table = parse_table(text, separator);
    if (table.row_count() == 0) {
        return nullptr;
    }
    return std::make_unique<TableView>(std::move(table), truncated, std::move(graphics));
}

}  // namespace previewer
