#pragma once
// Paints the selection and search matches behind text.

#include "core/document_view.h"

#include <optional>
#include <vector>

namespace previewer {

// Boxes around a part of a layout, one per line and run, relative to the layout.
[[nodiscard]] std::vector<D2D1_RECT_F> boxes_of(IDWriteTextLayout& layout, TextRange range);

// `piece` is the part of the document text that `layout` shows at `origin`.
void paint_highlights(ID2D1RenderTarget& target, const BrushSet& brushes, const Highlights& highlights,
                      IDWriteTextLayout& layout, TextRange piece, D2D1_POINT_2F origin);

// For a piece of the document that is not shown as text. Nothing if it has no highlight.
[[nodiscard]] std::optional<ThemeColor> highlight_of(const Highlights& highlights, TextRange piece);

// Offset in the layout's text that is nearest to a point.
[[nodiscard]] std::size_t offset_at(IDWriteTextLayout& layout, float x, float y);

}  // namespace previewer
