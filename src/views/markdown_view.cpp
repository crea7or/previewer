// Lays out and paints a MarkdownDocument.
//
// Each block has a height, estimated at first. The blocks in view are measured at once, the others in slices.
// Only heights are kept. DirectWrite layouts exist for the visible blocks alone.

#include "core/error.h"
#include "views/diagram_picture.h"
#include "views/embedded_images.h"
#include "views/highlights.h"
#include "views/markdown_document.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numeric>
#include <ranges>
#include <utility>

namespace previewer {
namespace {

constexpr float page_margin = 20.0F;
constexpr float body_size = 14.0F;
constexpr float code_size = 12.5F;
constexpr std::array<float, 6> heading_sizes{26.0F, 21.0F, 18.0F, 16.0F, 14.0F, 13.0F};
constexpr float code_padding = 10.0F;
constexpr float cell_padding_x = 10.0F;
constexpr float cell_padding_y = 5.0F;
constexpr float min_text_width = 40.0F;
constexpr float least_indent = 26.0F;  // however narrow the page is: room for a list marker
constexpr float marker_gap = 8.0F;
constexpr std::uint32_t measured_table_rows = 50;  // rows that decide the column widths

[[nodiscard]] constexpr DWRITE_TEXT_ALIGNMENT to_dwrite(Alignment alignment) noexcept
{
    switch (alignment) {
    case Alignment::center: return DWRITE_TEXT_ALIGNMENT_CENTER;
    case Alignment::right: return DWRITE_TEXT_ALIGNMENT_TRAILING;
    case Alignment::left: break;
    }
    return DWRITE_TEXT_ALIGNMENT_LEADING;
}

class MarkdownView final : public DocumentView {
public:
    MarkdownView(MarkdownDocument document, std::shared_ptr<Graphics> graphics, std::chrono::milliseconds image_wait)
        : document_{std::move(document)}, graphics_{std::move(graphics)}, images_{document_.images},
          bitmaps_(document_.images.size()), diagrams_(document_.diagrams.size()), patience_{image_wait}
    {
        const std::wstring body = L"Segoe UI";
        body_format_ = graphics_->make_format(body, body_size, DWRITE_FONT_WEIGHT_NORMAL, 1.15F);
        table_header_format_ = graphics_->make_format(body, body_size, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1.15F);
        code_format_ = graphics_->make_format(graphics_->code_font(), code_size, DWRITE_FONT_WEIGHT_NORMAL, 1.15F);
        for (std::size_t i = 0; i < heading_sizes.size(); ++i) {
            heading_formats_[i] = graphics_->make_format(body, heading_sizes[i], DWRITE_FONT_WEIGHT_SEMI_BOLD);
        }
        const std::size_t count = document_.blocks.size();
        heights_.resize(count);
        measured_.resize(count);
        tops_.resize(count);
        lines_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const Block& block = document_.blocks[i];
            if (block.kind == BlockKind::image) {
                image_blocks_.push_back(i);
            }
            const bool has_lines = block.kind != BlockKind::table_row && !block.cells.empty();
            lines_.push_back(has_lines ? 1U + static_cast<std::uint32_t>(std::ranges::count(block.cells.front().text, L'\n'))
                                       : 1U);
        }
    }

    void attach_device(ID2D1RenderTarget& target, const BrushSet& brushes, const Theme&) override
    {
        detach_device();
        target_ = &target;
        brushes_ = brushes;
    }
    void detach_device() noexcept override
    {
        visible_.clear();
        std::ranges::fill(bitmaps_, nullptr);
        brushes_.reset();
        target_.Reset();
    }

    [[nodiscard]] bool reflows_on_zoom() const noexcept override { return true; }

    double layout(float width, float height, double y) override
    {
        y = settle(y);
        if (width == width_) {
            return y;
        }
        // Remember which block is at the top, and how far it is scrolled.
        const std::size_t anchor = y > 0.0 ? block_at(y) : heights_.size();
        double offset = 0.0;
        if (anchor < heights_.size() && heights_[anchor] > 0.0F) {
            offset = (y - top_of(anchor)) / static_cast<double>(heights_[anchor]);
        }
        width_ = width;
        diagram_right_ = 0.0F;
        visible_.clear();
        table_columns_.assign(document_.tables.size(), {});
        for (std::size_t i = 0; i < heights_.size(); ++i) {
            heights_[i] = estimate(i);
        }
        measured_.assign(heights_.size(), false);
        next_ = 0;
        known_tops_ = 0;

        if (anchor < heights_.size()) {
            measure_block(anchor);
            y = top_of(anchor) + offset * static_cast<double>(heights_[anchor]);
        } else {
            y = std::min(y, 0.0);
        }
        return lay_out_at(y, height);
    }

    [[nodiscard]] DocumentSize size() const noexcept override
    {
        const auto margin = static_cast<double>(page_margin);
        // Only diagrams can be wider than the window.
        return {diagram_right_ > width_ ? static_cast<double>(diagram_right_) : 0.0, margin + (heights_.empty() ? margin : bottom_of(heights_.size() - 1))};
    }

    double lay_out_at(double y, float height) override
    {
        const auto length = static_cast<double>(height);
        if (y >= size().height) {
            return lay_out_end(length);
        }
        std::size_t index = block_at(y);
        while (index < heights_.size() && top_of(index) <= y + length) {
            measure_block(index++);
        }
        return y > 0.0 && index == heights_.size() && size().height < y + length ? lay_out_end(length) : y;
    }

    double settle(double y) override
    {
        for (const Change& change : std::exchange(changes_, {})) {
            y += change.old_bottom <= y ? change.growth : 0.0;
        }
        return y;
    }

    bool continue_layout(std::chrono::steady_clock::time_point deadline) override
    {
        while (next_ < heights_.size() && std::chrono::steady_clock::now() < deadline) {
            if (!measured_[next_]) {
                change_height(next_);
            }
            ++next_;
        }
        return next_ < heights_.size();
    }

    // Pictures that are not ready in time appear later.
    [[nodiscard]] bool is_busy() const noexcept override { return images_.is_busy(); }

    Progress poll() override
    {
        const std::size_t index = images_.done();
        if (!images_.advance(std::chrono::milliseconds{0}) || !measured_[image_blocks_[index]]) {
            return Progress::none;
        }
        change_height(image_blocks_[index]);
        visible_.clear();
        return Progress::resized;
    }

    void prepare(const Viewport& viewport) override
    {
        const std::size_t first = block_at(viewport.y);
        std::size_t last = first;
        while (last < heights_.size() && top_of(last) < viewport.bottom()) {
            ++last;
        }
        std::vector<VisibleBlock> next;
        next.reserve(last - first);
        for (std::size_t index = first; index < last; ++index) {
            const bool cached = index >= first_visible_ && index - first_visible_ < visible_.size();
            next.push_back(cached ? std::move(visible_[index - first_visible_]) : make_visible(index));
        }
        visible_ = std::move(next);
        first_visible_ = first;
    }

    void paint(ID2D1RenderTarget& target, const Viewport& viewport, const Highlights& highlights) const override
    {
        if (!brushes_) {
            return;
        }
        D2D1_MATRIX_3X2_F before{};
        target.GetTransform(&before);
        target.SetTransform(D2D1::Matrix3x2F::Translation(static_cast<float>(-viewport.x), 0.0F) *
                            *D2D1::Matrix3x2F::ReinterpretBaseType(&before));
        for (std::size_t i = 0; i < visible_.size(); ++i) {
            const std::size_t index = first_visible_ + i;
            const auto top = static_cast<float>(top_of(index) - viewport.y);
            paint_quotes(target, index, top);
            paint_block(target, index, visible_[i], top, viewport, highlights);
        }
        target.SetTransform(before);
    }

    [[nodiscard]] std::optional<LinkTarget> link_at(double x, double y) const override
    {
        const std::size_t index = block_at(y);
        if (index < first_visible_ || index - first_visible_ >= visible_.size()) {
            return std::nullopt;
        }
        const auto& cells = visible_[index - first_visible_].cells;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            BOOL trailing = FALSE;
            BOOL inside = FALSE;
            DWRITE_HIT_TEST_METRICS hit{};
            check(cells[i].layout->HitTestPoint(static_cast<float>(x - static_cast<double>(cells[i].x)),
                                                static_cast<float>(y - top_of(index) -
                                                                   static_cast<double>(cells[i].y)),
                                                &trailing, &inside, &hit));
            if (inside == FALSE) {
                continue;
            }
            for (const TextSpan& span : document_.blocks[index].cells[i].spans) {
                if (span.link != no_index && hit.textPosition >= span.start &&
                    hit.textPosition < span.start + span.length) {
                    return to_target(document_.links[span.link]);
                }
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool has_outline() const noexcept override { return true; }

    [[nodiscard]] std::vector<OutlineEntry> outline() override
    {
        constexpr std::size_t longest = 200;
        std::vector<OutlineEntry> entries;
        std::uint32_t top_level = 6;
        for (std::size_t i = 0; i < document_.blocks.size(); ++i) {
            const Block& block = document_.blocks[i];
            if (block.kind == BlockKind::heading && !block.cells.empty()) {
                top_level = std::min<std::uint32_t>(top_level, block.level);
                std::wstring title = block.cells.front().text.substr(0, longest);
                std::ranges::replace(title, L'\n', L' ');
                entries.push_back(OutlineEntry{std::move(title), static_cast<int>(block.level), ScrollTarget{i}});
            }
        }
        for (OutlineEntry& entry : entries) {
            entry.level -= static_cast<int>(top_level);
        }
        return entries;
    }

    double resolve(ScrollTarget target) override
    {
        return target.place < heights_.size() ? top_of(target.place) : 0.0;
    }

    // Blocks on lines of their own, table cells separated by tabs.
    [[nodiscard]] std::wstring_view text() override
    {
        if (!pieces_.empty()) {
            return text_;
        }
        for (std::size_t index = 0; index < document_.blocks.size(); ++index) {
            const Block& block = document_.blocks[index];
            for (std::size_t i = 0; i < block.cells.size(); ++i) {
                if (!pieces_.empty()) {
                    text_ += i > 0 ? L'\t' : L'\n';
                }
                pieces_.push_back(Piece{static_cast<std::uint32_t>(text_.size()), static_cast<std::uint32_t>(index),
                                        static_cast<std::uint32_t>(i)});
                text_ += block.cells[i].text;
            }
        }
        return text_;
    }

    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        const std::size_t size = text().size();
        const std::size_t index = block_at(y);
        const std::size_t piece = first_piece(index);
        if (index >= heights_.size() || piece >= pieces_.size()) {
            return size;
        }
        if (y < top_of(index) || document_.blocks[index].cells.empty()) {
            return pieces_[piece].start;
        }
        if (document_.blocks[index].kind == BlockKind::diagram) {
            const DiagramPicture& picture = diagram_of(document_.blocks[index]);
            const float scale = diagram_scale(document_.blocks[index]);
            const auto left = static_cast<double>(page_margin + indent_of(document_.blocks[index]));
            return pieces_[piece].start + picture.position_at(static_cast<float>(x - left) / scale, static_cast<float>(y - top_of(index)) / scale);
        }
        if (shows_picture(document_.blocks[index])) {
            const DocumentRect place = picture_place(index);
            const bool behind = x > place.x + static_cast<double>(place.width) / 2.0;
            return pieces_[piece].start + (behind ? document_.blocks[index].cells.front().text.size() : 0);
        }
        const VisibleBlock block = visible_block(index);
        const auto left = static_cast<float>(x);
        std::size_t cell = 0;
        while (cell + 1 < block.cells.size() && block.cells[cell + 1].x - cell_padding_x <= left) {
            ++cell;
        }
        if (cell >= block.cells.size()) {
            return pieces_[piece].start;
        }
        const CellLayout& hit = block.cells[cell];
        const auto top = static_cast<float>(y - top_of(index)) - hit.y;
        return pieces_[piece + cell].start + std::min(offset_at(*hit.layout.Get(), left - hit.x, top),
                                                      document_.blocks[index].cells[cell].text.size());
    }

    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        static_cast<void>(text());
        if (pieces_.empty()) {
            return {};
        }
        const auto next = std::ranges::upper_bound(pieces_, position, {}, &Piece::start);
        const Piece& piece = *std::prev(next);  // the first piece starts at 0
        if (document_.blocks[piece.block].kind == BlockKind::diagram) {
            const Block& block = document_.blocks[piece.block];
            const float scale = diagram_scale(block);
            const DrawingBox box = diagram_of(block).locate(position - piece.start);
            return {static_cast<double>(page_margin + indent_of(block) + box.left * scale),
                    top_of(piece.block) + static_cast<double>(box.top * scale), box.width() * scale, box.height() * scale};
        }
        if (shows_picture(document_.blocks[piece.block])) {
            return picture_place(piece.block);
        }
        const VisibleBlock block = visible_block(piece.block);
        if (piece.cell >= block.cells.size()) {
            return {};
        }
        const CellLayout& cell = block.cells[piece.cell];
        float x = 0.0F;
        float y = 0.0F;
        DWRITE_HIT_TEST_METRICS hit{};
        check(cell.layout->HitTestTextPosition(static_cast<UINT32>(position - piece.start), FALSE, &x, &y, &hit));
        return {static_cast<double>(cell.x + x), top_of(piece.block) + static_cast<double>(cell.y + y),
                hit.width, hit.height};
    }

private:
    // A paragraph, code block or table cell in text_.
    struct Piece {
        std::uint32_t start = 0;
        std::uint32_t block = 0;
        std::uint32_t cell = 0;
    };
    struct CellLayout {
        ComPtr<IDWriteTextLayout> layout;
        std::vector<D2D1_RECT_F> code_boxes;  // relative to the layout
        float x = 0.0F;                       // page coordinates
        float y = 0.0F;                       // relative to the block
    };
    struct VisibleBlock {
        std::vector<CellLayout> cells;
        ComPtr<IDWriteTextLayout> marker;
    };
    // A block that became higher or lower.
    struct Change {
        double old_bottom = 0.0;
        double growth = 0.0;
    };

    // Index of the first piece of a block, or of the next block that has one.
    [[nodiscard]] std::size_t first_piece(std::size_t block) const noexcept
    {
        return static_cast<std::size_t>(std::ranges::lower_bound(pieces_, block, {}, &Piece::block) - pieces_.begin());
    }

    [[nodiscard]] VisibleBlock visible_block(std::size_t index)
    {
        const bool cached = index >= first_visible_ && index - first_visible_ < visible_.size();
        return cached ? visible_[index - first_visible_] : make_visible(index);
    }

    // Or else its caption.
    [[nodiscard]] bool shows_picture(const Block& block) const noexcept
    {
        return block.kind == BlockKind::image && !images_[block.image].empty();
    }

    [[nodiscard]] DocumentRect picture_place(std::size_t index) const noexcept
    {
        const Block& block = document_.blocks[index];
        return {static_cast<double>(page_margin + indent_of(block)), top_of(index),
                std::min(images_[block.image].size.width, text_width(block)), heights_[index]};
    }

    // --- measuring ---------------------------------------------------------

    [[nodiscard]] double top_of(std::size_t index) const noexcept
    {
        for (; known_tops_ <= index; ++known_tops_) {
            const double above = known_tops_ == 0 ? static_cast<double>(page_margin) : bottom_of(known_tops_ - 1);
            tops_[known_tops_] = above + static_cast<double>(document_.blocks[known_tops_].space_before);
        }
        return tops_[index];
    }

    [[nodiscard]] double bottom_of(std::size_t index) const noexcept
    {
        return top_of(index) + static_cast<double>(heights_[index]);
    }

    // First block that ends below `y`.
    [[nodiscard]] std::size_t block_at(double y) const noexcept
    {
        const auto all = std::views::iota(std::size_t{0}, heights_.size());
        return static_cast<std::size_t>(
            std::ranges::upper_bound(all, y, {}, [this](std::size_t index) { return bottom_of(index); }) - all.begin());
    }

    // For blocks that nothing in view lies below of.
    void measure_block(std::size_t index)
    {
        if (!measured_[index]) {
            heights_[index] = measure(index);
            measured_[index] = true;
            known_tops_ = std::min(known_tops_, index + 1);
        }
    }

    // For all others. settle() then tells how far the page has moved.
    void change_height(std::size_t index)
    {
        const double old_bottom = bottom_of(index);
        measured_[index] = false;
        measure_block(index);
        changes_.push_back(Change{old_bottom, bottom_of(index) - old_bottom});
    }

    // The last blocks that fill the viewport. Returns the position that shows them.
    [[nodiscard]] double lay_out_end(double length)
    {
        double used = static_cast<double>(page_margin);
        for (std::size_t index = heights_.size(); index > 0 && used <= length; --index) {
            measure_block(index - 1);
            used += static_cast<double>(heights_[index - 1] + document_.blocks[index - 1].space_before);
        }
        return std::max(0.0, size().height - length);
    }

    // Good enough for the scroll bar, and much faster than a layout.
    [[nodiscard]] float estimate(std::size_t index) const noexcept
    {
        constexpr float line_height = 1.5F;  // both relative to the size of the font
        constexpr float character_width = 0.5F;
        const Block& block = document_.blocks[index];
        const auto text_of = [&](float size, float width) {
            std::size_t longest = 0;
            for (const RichText& cell : block.cells) {
                longest = std::max(longest, cell.text.size());
            }
            const float wrapped = std::ceil(static_cast<float>(longest) * character_width * size / std::max(width, 1.0F));
            return std::max(static_cast<float>(lines_[index]), wrapped) * line_height * size;
        };
        const float width = text_width(block);
        switch (block.kind) {
        case BlockKind::rule: return 1.0F;
        case BlockKind::code: return text_of(code_size, width) + (block.continues ? 0.0F : 2.0F * code_padding);
        case BlockKind::table_row:
            return text_of(body_size, width / static_cast<float>(std::max<std::size_t>(block.cells.size(), 1))) +
                   2.0F * cell_padding_y;
        case BlockKind::heading:
            return text_of(heading_sizes[std::clamp<std::size_t>(block.level, 1, heading_sizes.size()) - 1], width);
        case BlockKind::diagram: return static_cast<float>(lines_[index]) * 40.0F;
        case BlockKind::image:
        case BlockKind::paragraph: break;
        }
        return text_of(body_size, width);
    }

    [[nodiscard]] float measure(std::size_t index)
    {
        const Block& block = document_.blocks[index];
        switch (block.kind) {
        case BlockKind::rule: return 1.0F;
        case BlockKind::image: return image_height(block);
        case BlockKind::diagram: {
            const DrawingSize size = diagram_of(block).size();
            const float scale = diagram_scale(block);
            diagram_right_ = std::max(diagram_right_, page_margin * 2.0F + indent_of(block) + size.width * scale);
            return size.height * scale;
        }
        case BlockKind::code: {
            const float padding = (block.continues ? 0.0F : code_padding) + (is_code_continued(index) ? 0.0F : code_padding);
            return text_height(block, 0, text_width(block) - 2.0F * code_padding) + padding;
        }
        case BlockKind::table_row: {
            const auto& columns = columns_of(block.table);
            float height = 0.0F;
            for (std::size_t i = 0; i < std::min(block.cells.size(), columns.size()); ++i) {
                height = std::max(height, text_height(block, i, columns[i] - 2.0F * cell_padding_x));
            }
            return height + 2.0F * cell_padding_y;
        }
        case BlockKind::heading: return text_height(block, 0, text_width(block)) + (block.level <= 2 ? 6.0F : 0.0F);
        case BlockKind::paragraph: break;
        }
        return text_height(block, 0, text_width(block));
    }

    [[nodiscard]] bool is_code_continued(std::size_t index) const noexcept
    {
        return index + 1 < document_.blocks.size() && document_.blocks[index + 1].kind == BlockKind::code &&
               document_.blocks[index + 1].continues;
    }

    [[nodiscard]] float text_width(const Block& block) const noexcept
    {
        return std::max(min_text_width, width_ - 2.0F * page_margin - indent_of(block));
    }

    // Deep quotes and lists must not push their text out of a narrow page.
    [[nodiscard]] float widest_indent() const noexcept
    {
        return std::max(least_indent, width_ - 2.0F * page_margin - min_text_width);
    }
    [[nodiscard]] float indent_of(const Block& block) const noexcept { return std::min(block.indent, widest_indent()); }

    [[nodiscard]] float text_height(const Block& block, std::size_t cell, float width) const
    {
        return metrics_of(*make_text(block, cell, width).Get()).height;
    }

    [[nodiscard]] IDWriteTextFormat& format_of(const Block& block) const noexcept
    {
        switch (block.kind) {
        case BlockKind::heading:
            return *heading_formats_[std::clamp<std::size_t>(block.level, 1, heading_formats_.size()) - 1].Get();
        case BlockKind::code: return *code_format_.Get();
        case BlockKind::table_row: return block.header ? *table_header_format_.Get() : *body_format_.Get();
        default: return *body_format_.Get();
        }
    }

    // Layout with fonts but without colours, enough for measuring.
    [[nodiscard]] ComPtr<IDWriteTextLayout> make_text(const Block& block, std::size_t cell, float width) const
    {
        const RichText& rich = block.cells[cell];
        IDWriteTextFormat& format = format_of(block);
        auto layout = graphics_->make_layout(rich.text, format, std::max(width, 1.0F));
        check(layout->SetTextAlignment(to_dwrite(rich.alignment)));
        for (const TextSpan& span : rich.spans) {
            const DWRITE_TEXT_RANGE range{span.start, span.length};
            if (span.style.bold) {
                check(layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range));
            }
            if (span.style.italic) {
                check(layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range));
            }
            if (span.style.strike) {
                check(layout->SetStrikethrough(TRUE, range));
            }
            if (span.style.code) {
                check(layout->SetFontFamilyName(graphics_->code_font().c_str(), range));
                check(layout->SetFontSize(format.GetFontSize() * 0.9F, range));
            }
        }
        return layout;
    }

    [[nodiscard]] const std::vector<float>& columns_of(std::uint32_t index)
    {
        std::vector<float>& columns = table_columns_[index];
        if (!columns.empty()) {
            return columns;
        }
        const Table& table = document_.tables[index];
        const float available = text_width(document_.blocks[table.first_row]);
        std::vector<float> natural(table.columns, 0.0F);
        for (std::uint32_t row = 0; row < std::min(table.row_count, measured_table_rows); ++row) {
            const Block& block = document_.blocks[table.first_row + row];
            for (std::size_t i = 0; i < std::min(block.cells.size(), natural.size()); ++i) {
                // Rounded up, or the text could wrap again at exactly its own width.
                const auto metrics = metrics_of(*make_text(block, i, available).Get());
                natural[i] = std::max(natural[i], std::ceil(metrics.width) + 1.0F + 2.0F * cell_padding_x);
            }
        }
        columns = natural;
        const float total = std::accumulate(natural.begin(), natural.end(), 0.0F);
        if (total <= available) {
            return columns;
        }
        // Too wide: columns keep a readable minimum and share the rest by need.
        const float floor = std::min(70.0F, available / static_cast<float>(natural.size()));
        float fixed = 0.0F;
        float flexible = 0.0F;
        for (const float width : natural) {
            fixed += std::min(width, floor);
            flexible += std::max(0.0F, width - floor);
        }
        const float share = flexible > 0.0F ? std::max(0.0F, available - fixed) / flexible : 0.0F;
        for (float& width : columns) {
            width = std::min(width, floor) + std::max(0.0F, width - floor) * share;
        }
        return columns;
    }

    // Made once, for every width and zoom. The parser limits how much all of them can be.
    [[nodiscard]] const DiagramPicture& diagram_of(const Block& block)
    {
        auto& picture = diagrams_[block.diagram];
        if (!picture) {
            picture = DiagramPicture::make(document_.diagrams[block.diagram], *graphics_);
            if (!picture) {  // the parser has left such diagrams out
                check(E_UNEXPECTED);
            }
        }
        return *picture;
    }

    // Wide ones are scrolled when their text would get too small.
    [[nodiscard]] float diagram_scale(const Block& block)
    {
        return std::clamp(text_width(block) / diagram_of(block).size().width, DiagramPicture::least_scale, 1.0F);
    }

    [[nodiscard]] float image_height(const Block& block)
    {
        const auto start = std::chrono::steady_clock::now();
        const auto left = [&] {
            return patience_ - std::chrono::floor<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        };
        while (images_.done() <= block.image && left().count() > 0 && images_.advance(left())) {
        }
        // After one wait in vain there must be no other. It could finish this image, whose block has the height of
        // its caption by then, and only poll() corrects that.
        const bool is_done = images_.done() > block.image;
        patience_ = is_done ? std::max(left(), std::chrono::milliseconds{0}) : std::chrono::milliseconds{0};

        const DecodedImage& image = images_[block.image];
        if (image.empty()) {
            return metrics_of(*make_alternative(block).Get()).height;
        }
        return image.size.height * std::min(1.0F, text_width(block) / image.size.width);
    }

    // In place of a picture that is not ready or cannot be shown.
    [[nodiscard]] ComPtr<IDWriteTextLayout> make_alternative(const Block& block) const
    {
        const std::wstring& text = block.cells.front().text;
        return graphics_->make_layout(text.empty() ? std::wstring_view{L"Picture"} : std::wstring_view{text},
                                      *body_format_.Get(), text_width(block));
    }

    // --- preparing ---------------------------------------------------------

    [[nodiscard]] VisibleBlock make_visible(std::size_t index)
    {
        const Block& block = document_.blocks[index];
        VisibleBlock visible;
        const float left = page_margin + indent_of(block);
        switch (block.kind) {
        case BlockKind::rule: break;
        case BlockKind::diagram: static_cast<void>(diagram_of(block)); break;
        case BlockKind::image:
            if (images_[block.image].empty()) {
                visible.cells.push_back(CellLayout{.layout = make_alternative(block), .x = left});
                if (brushes_) {
                    check(visible.cells.back().layout->SetDrawingEffect((*brushes_)[ThemeColor::muted],
                                                                        DWRITE_TEXT_RANGE{0, UINT32_MAX}));
                }
            } else {
                prepare_bitmap(block.image);
            }
            break;
        case BlockKind::table_row: {
            const auto& columns = columns_of(block.table);
            float x = left;
            for (std::size_t i = 0; i < std::min(block.cells.size(), columns.size()); ++i) {
                visible.cells.push_back(
                    make_cell(block, i, columns[i] - 2.0F * cell_padding_x, x + cell_padding_x, cell_padding_y));
                x += columns[i];
            }
            break;
        }
        case BlockKind::code:
            visible.cells.push_back(make_cell(block, 0, text_width(block) - 2.0F * code_padding, left + code_padding,
                                              block.continues ? 0.0F : code_padding));
            break;
        case BlockKind::heading:
        case BlockKind::paragraph: visible.cells.push_back(make_cell(block, 0, text_width(block), left, 0.0F)); break;
        }
        if (block.marker.kind == ListMarker::Kind::number) {
            constexpr float marker_width = 60.0F;
            visible.marker =
                graphics_->make_layout(std::to_wstring(block.marker.number) + L".", *body_format_.Get(), marker_width);
            check(visible.marker->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING));
        }
        return visible;
    }

    [[nodiscard]] CellLayout make_cell(const Block& block, std::size_t index, float width, float x, float y) const
    {
        CellLayout cell{.layout = make_text(block, index, width), .x = x, .y = y};
        if (!brushes_) {
            return cell;
        }
        const auto color = [&](ThemeColor value, std::uint32_t start, std::uint32_t length) {
            check(cell.layout->SetDrawingEffect((*brushes_)[value], DWRITE_TEXT_RANGE{start, length}));
        };
        for (const Token& token : block.tokens) {
            color(color_of(token.kind), token.start, token.length);
        }
        for (const TextSpan& span : block.cells[index].spans) {
            if (span.link != no_index) {
                color(ThemeColor::link, span.start, span.length);
            } else if (span.style.muted) {
                color(ThemeColor::muted, span.start, span.length);
            }
            if (span.style.code) {
                add_code_boxes(cell, span);
            }
        }
        return cell;
    }

    static void add_code_boxes(CellLayout& cell, const TextSpan& span)
    {
        for (const D2D1_RECT_F& box : boxes_of(*cell.layout.Get(), TextRange{span.start, span.start + span.length})) {
            cell.code_boxes.push_back(D2D1::RectF(box.left - 2.0F, box.top + 1.0F, box.right + 2.0F, box.bottom - 1.0F));
        }
    }

    void prepare_bitmap(std::size_t index)
    {
        const DecodedImage& image = images_[index];
        if (target_ && !bitmaps_[index]) {
            const auto properties = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0F, 96.0F);
            check(target_->CreateBitmap(D2D1::SizeU(image.width, image.height), image.pixels.data(), image.width * 4,
                                        properties, &bitmaps_[index]));
        }
    }

    // --- painting ----------------------------------------------------------

    void paint_quotes(ID2D1RenderTarget& target, std::size_t index, float top) const
    {
        const Block& block = document_.blocks[index];
        const float bottom = top + heights_[index];
        for (const QuoteBar& bar : block.quotes) {
            const auto same_quote = [&bar](const QuoteBar& other) { return other.id == bar.id; };
            const bool joined = index > 0 && std::ranges::any_of(document_.blocks[index - 1].quotes, same_quote);
            const float left = page_margin + std::min(bar.x, widest_indent());
            target.FillRectangle(D2D1::RectF(left, joined ? top - block.space_before : top, left + 3.0F, bottom),
                                 (*brushes_)[bar.color]);
        }
    }

    void paint_block(ID2D1RenderTarget& target, std::size_t index, const VisibleBlock& visible, float top,
                     const Viewport& viewport, const Highlights& highlights) const
    {
        const Block& block = document_.blocks[index];
        const float left = page_margin + indent_of(block);
        const float right = left + text_width(block);
        const float bottom = top + heights_[index];
        const BrushSet& brushes = *brushes_;

        switch (block.kind) {
        case BlockKind::rule:
            target.FillRectangle(D2D1::RectF(left, top, right, bottom), brushes[ThemeColor::border]);
            break;
        case BlockKind::code:
            target.FillRectangle(D2D1::RectF(left, top, right, bottom), brushes[ThemeColor::code_background]);
            break;
        case BlockKind::heading:
            if (block.level <= 2) {
                target.FillRectangle(D2D1::RectF(left, bottom - 1.0F, right, bottom), brushes[ThemeColor::border]);
            }
            break;
        case BlockKind::table_row: paint_table_grid(target, block, left, top, bottom); break;
        case BlockKind::image:
            if (ID2D1Bitmap* const bitmap = bitmaps_[block.image].Get(); bitmap != nullptr) {
                const float width = std::min(images_[block.image].size.width, right - left);
                target.DrawBitmap(bitmap, D2D1::RectF(left, top, left + width, bottom));
                paint_picture_highlight(target, index, D2D1::RectF(left, top, left + width, bottom), highlights);
            }
            break;
        case BlockKind::diagram: {
            const DiagramPicture& picture = *diagrams_[block.diagram];  // made by prepare()
            const float scale = std::clamp((right - left) / picture.size().width, DiagramPicture::least_scale, 1.0F);
            const auto x = static_cast<float>(viewport.x);
            picture.paint(target, brushes, D2D1::Point2F(left, top), scale, D2D1::RectF(x, 0.0F, x + viewport.width, viewport.height),
                          highlights, pieces_.empty() ? 0 : pieces_[first_piece(index)].start);
            break;
        }
        case BlockKind::paragraph: break;
        }

        paint_marker(target, block, visible, left, top);
        const bool has_highlights = !highlights.selection.empty() || !highlights.matches.empty();
        for (std::size_t i = 0; i < visible.cells.size(); ++i) {
            const CellLayout& cell = visible.cells[i];
            const float y = top + cell.y;
            for (const D2D1_RECT_F& box : cell.code_boxes) {
                target.FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(cell.x + box.left, y + box.top, cell.x + box.right, y + box.bottom),
                                      3.0F, 3.0F),
                    brushes[ThemeColor::code_background]);
            }
            if (has_highlights) {
                // Somebody asked for the text to select or search in it, so the pieces are there.
                const Piece& piece = pieces_[first_piece(index) + i];
                paint_highlights(target, brushes, highlights, *cell.layout.Get(),
                                 TextRange{piece.start, piece.start + block.cells[i].text.size()},
                                 D2D1::Point2F(cell.x, y));
            }
            target.DrawTextLayout(D2D1::Point2F(cell.x, y), cell.layout.Get(), brushes[block.color],
                                  D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
    }

    // A frame, as the caption with the match or selection is not in view.
    void paint_picture_highlight(ID2D1RenderTarget& target, std::size_t index, const D2D1_RECT_F& place,
                                 const Highlights& highlights) const
    {
        if (highlights.selection.empty() && highlights.matches.empty()) {
            return;
        }
        const std::size_t start = pieces_[first_piece(index)].start;
        const std::size_t length = document_.blocks[index].cells.front().text.size();
        if (const auto color = highlight_of(highlights, TextRange{start, start + length})) {
            constexpr float thickness = 3.0F;
            constexpr float outside = thickness / 2.0F;
            target.DrawRectangle(D2D1::RectF(place.left - outside, place.top - outside, place.right + outside,
                                             place.bottom + outside),
                                 (*brushes_)[*color], thickness);
        }
    }

    void paint_table_grid(ID2D1RenderTarget& target, const Block& block, float left, float top, float bottom) const
    {
        const BrushSet& brushes = *brushes_;
        const auto& columns = table_columns_[block.table];
        const float right = std::accumulate(columns.begin(), columns.end(), left);
        if (block.header) {
            target.FillRectangle(D2D1::RectF(left, top, right, bottom), brushes[ThemeColor::table_header]);
        }
        ID2D1SolidColorBrush* border = brushes[ThemeColor::border];
        const auto line = [&](float x0, float y0, float x1, float y1) {
            target.FillRectangle(D2D1::RectF(x0, y0, x1, y1), border);
        };
        if (!block.continues) {
            line(left, top, right, top + 1.0F);
        }
        line(left, bottom - 1.0F, right, bottom);
        float x = left;
        line(x, top, x + 1.0F, bottom);
        for (const float width : columns) {
            x += width;
            line(x - 1.0F, top, x, bottom);
        }
    }

    void paint_marker(ID2D1RenderTarget& target, const Block& block, const VisibleBlock& visible, float left,
                      float top) const
    {
        const BrushSet& brushes = *brushes_;
        const float right = left - marker_gap;
        const float middle = top + body_size * 0.76F;
        switch (block.marker.kind) {
        case ListMarker::Kind::none: break;
        case ListMarker::Kind::bullet:
            target.FillEllipse(D2D1::Ellipse(D2D1::Point2F(right - 3.0F, middle), 2.5F, 2.5F),
                               brushes[ThemeColor::text]);
            break;
        case ListMarker::Kind::number: {
            const float width = visible.marker->GetMaxWidth();
            target.DrawTextLayout(D2D1::Point2F(right - width, top), visible.marker.Get(), brushes[ThemeColor::text]);
            break;
        }
        case ListMarker::Kind::unchecked:
        case ListMarker::Kind::checked: {
            const auto box = D2D1::RoundedRect(D2D1::RectF(right - 12.0F, middle - 6.0F, right, middle + 6.0F), 2.0F,
                                               2.0F);
            if (block.marker.kind == ListMarker::Kind::unchecked) {
                target.DrawRoundedRectangle(box, brushes[ThemeColor::muted]);
                break;
            }
            target.FillRoundedRectangle(box, brushes[ThemeColor::link]);
            const D2D1_POINT_2F knee = D2D1::Point2F(right - 7.0F, middle + 3.0F);
            ID2D1SolidColorBrush* tick = brushes[ThemeColor::background];
            target.DrawLine(D2D1::Point2F(right - 9.5F, middle + 0.5F), knee, tick, 1.6F);
            target.DrawLine(knee, D2D1::Point2F(right - 2.5F, middle - 3.0F), tick, 1.6F);
            break;
        }
        }
    }

    // --- links -------------------------------------------------------------

    [[nodiscard]] std::optional<LinkTarget> to_target(const std::wstring& url) const
    {
        if (!url.starts_with(L'#')) {
            return LinkTarget{url};
        }
        const auto name = std::wstring_view{url}.substr(1);
        const auto found = std::ranges::find(document_.anchors, name, &Anchor::name);
        return found == document_.anchors.end() ? std::nullopt
                                                : std::optional<LinkTarget>{ScrollTarget{found->block}};
    }

    MarkdownDocument document_;
    std::shared_ptr<Graphics> graphics_;
    ComPtr<IDWriteTextFormat> body_format_;
    ComPtr<IDWriteTextFormat> table_header_format_;
    ComPtr<IDWriteTextFormat> code_format_;
    std::array<ComPtr<IDWriteTextFormat>, heading_sizes.size()> heading_formats_;

    std::wstring text_;  // both made by text() when first needed
    std::vector<Piece> pieces_;

    float width_ = 0.0F;
    std::vector<float> heights_;       // of all blocks
    std::vector<bool> measured_;       // or else the height is an estimate
    std::vector<std::uint32_t> lines_;  // that the text of each block has without wrapping
    std::size_t next_ = 0;             // where continue_layout() goes on
    mutable std::vector<double> tops_;  // filled when needed
    mutable std::size_t known_tops_ = 0;
    std::vector<std::vector<float>> table_columns_;
    EmbeddedImages images_;
    std::vector<ComPtr<ID2D1Bitmap>> bitmaps_;
    std::vector<std::shared_ptr<const DiagramPicture>> diagrams_;  // made when needed
    float diagram_right_ = 0.0F;  // of the widest one so far, with the margin
    std::vector<std::size_t> image_blocks_;  // of each image
    std::vector<Change> changes_;            // since the last settle()
    std::chrono::milliseconds patience_;  // shared by all images during layout

    ComPtr<ID2D1RenderTarget> target_;
    std::optional<BrushSet> brushes_;
    std::vector<VisibleBlock> visible_;
    std::size_t first_visible_ = 0;
};

// Comments and definitions of links alone would give an empty page.
[[nodiscard]] bool is_blank(const MarkdownDocument& document)
{
    return std::ranges::all_of(document.blocks, [](const Block& block) {
        const bool has_text = std::ranges::any_of(
            block.cells, [](const RichText& cell) { return cell.text.find_first_not_of(L" \n") != std::wstring::npos; });
        return !has_text && block.kind != BlockKind::rule && block.kind != BlockKind::image && block.kind != BlockKind::diagram &&
               block.marker.kind == ListMarker::Kind::none;
    });
}

}  // namespace

std::unique_ptr<DocumentView> make_markdown_view(std::wstring text, std::shared_ptr<Graphics> graphics)
{
    try {
        MarkdownDocument document = parse_markdown(text);
        return is_blank(document) ? nullptr : make_document_view(std::move(document), std::move(graphics));
    } catch (const MarkdownTooLarge&) {
        return nullptr;
    }
}

std::unique_ptr<DocumentView> make_document_view(MarkdownDocument document, std::shared_ptr<Graphics> graphics,
                                                 std::chrono::milliseconds image_wait)
{
    return std::make_unique<MarkdownView>(std::move(document), std::move(graphics), image_wait);
}

}  // namespace previewer
