#include "views/highlights.h"

#include "core/error.h"

#include <algorithm>

namespace previewer {

std::vector<D2D1_RECT_F> boxes_of(IDWriteTextLayout& layout, TextRange range)
{
    const auto start = static_cast<UINT32>(range.begin);
    const auto length = static_cast<UINT32>(range.size());
    UINT32 count = 0;
    const HRESULT query = layout.HitTestTextRange(start, length, 0.0F, 0.0F, nullptr, 0, &count);
    if (query != E_NOT_SUFFICIENT_BUFFER) {
        check(query);
        return {};
    }
    std::vector<DWRITE_HIT_TEST_METRICS> hits(count);
    check(layout.HitTestTextRange(start, length, 0.0F, 0.0F, hits.data(), count, &count));
    std::vector<D2D1_RECT_F> boxes(hits.size());
    std::ranges::transform(hits, boxes.begin(), [](const DWRITE_HIT_TEST_METRICS& hit) {
        return D2D1::RectF(hit.left, hit.top, hit.left + hit.width, hit.top + hit.height);
    });
    return boxes;
}

void paint_highlights(ID2D1RenderTarget& target, const BrushSet& brushes, const Highlights& highlights,
                      IDWriteTextLayout& layout, TextRange piece, D2D1_POINT_2F origin)
{
    const auto fill = [&](TextRange range, ThemeColor color) {
        const std::size_t begin = std::max(range.begin, piece.begin);
        const std::size_t end = std::min(range.end, piece.end);
        if (begin >= end) {
            return;
        }
        for (const D2D1_RECT_F& box : boxes_of(layout, TextRange{begin - piece.begin, end - piece.begin})) {
            target.FillRectangle(D2D1::RectF(origin.x + box.left, origin.y + box.top, origin.x + box.right,
                                             origin.y + box.bottom),
                                 brushes[color]);
        }
    };
    fill(highlights.selection, ThemeColor::selection);
    if (highlights.matches.empty()) {
        return;
    }
    const std::size_t length = highlights.match_length;
    const std::size_t first = piece.begin >= length ? piece.begin - length + 1 : 0;
    for (auto match = std::ranges::lower_bound(highlights.matches, first);
         match != highlights.matches.end() && *match < piece.end; ++match) {
        fill(TextRange{*match, *match + length}, highlights.selection == TextRange{*match, *match + length}
                                                     ? ThemeColor::current_match
                                                     : ThemeColor::match);
    }
}

std::size_t offset_at(IDWriteTextLayout& layout, float x, float y)
{
    BOOL trailing = FALSE;
    BOOL inside = FALSE;
    DWRITE_HIT_TEST_METRICS hit{};
    check(layout.HitTestPoint(x, y, &trailing, &inside, &hit));
    return std::size_t{hit.textPosition} + (trailing != FALSE ? hit.length : 0U);
}

}  // namespace previewer
