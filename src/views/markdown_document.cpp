#include "views/markdown_document.h"

#include "core/error.h"
#include "diagram/drawing.h"
#include "highlight/language.h"

#include <md4c.h>

extern "C" {
#include <entity.h>
}

#include <algorithm>
#include <iterator>
#include <cwctype>
#include <exception>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace previewer {
namespace {

constexpr float list_indent = 26.0F;
constexpr float quote_indent = 18.0F;
constexpr float max_indent = 260.0F;    // deeper levels stop moving right
constexpr std::size_t max_quote_bars = 8;
constexpr unsigned code_chunk_lines = 64;  // long code becomes many blocks, so that layout stays incremental
constexpr std::size_t code_chunk_characters = 16 * 1024;

void append_code_point(std::wstring& text, unsigned code_point)
{
    if (code_point == 0 || code_point > 0x10FFFF || (code_point >= 0xD800 && code_point <= 0xDFFF)) {
        text.push_back(L'\xFFFD');
    } else if (code_point >= 0x10000) {
        const unsigned offset = code_point - 0x10000;
        text.push_back(static_cast<wchar_t>(0xD800 + (offset >> 10)));
        text.push_back(static_cast<wchar_t>(0xDC00 + (offset & 0x3FF)));
    } else {
        text.push_back(static_cast<wchar_t>(code_point));
    }
}

// "&amp;", "&#65;" or "&#x41;". Unknown names are kept as written.
void append_entity(std::wstring& text, std::wstring_view entity)
{
    if (entity.size() > 3 && entity[1] == L'#') {
        const bool hex = entity[2] == L'x' || entity[2] == L'X';
        unsigned value = 0;
        for (const wchar_t ch : entity.substr(hex ? 3 : 2)) {
            if (ch == L';' || value > 0x10FFFF) {
                break;
            }
            const unsigned digit = ch <= L'9' ? ch - L'0' : (ch | 0x20U) - L'a' + 10U;
            value = value * (hex ? 16U : 10U) + digit;
        }
        append_code_point(text, value);
        return;
    }
    std::string name;
    std::ranges::transform(entity, std::back_inserter(name), [](wchar_t ch) { return static_cast<char>(ch); });
    if (const ENTITY* found = ::entity_lookup(name.data(), name.size())) {
        append_code_point(text, found->codepoints[0]);
        if (found->codepoints[1] != 0) {
            append_code_point(text, found->codepoints[1]);
        }
    } else {
        text += entity;
    }
}

// An address or the name of a language. Entities in it are not decoded yet.
[[nodiscard]] std::wstring attribute_text(const MD_ATTRIBUTE& attribute)
{
    std::wstring text;
    for (std::size_t i = 0; attribute.text != nullptr && attribute.substr_offsets[i] < attribute.size; ++i) {
        const MD_OFFSET start = attribute.substr_offsets[i];
        const std::wstring_view part{attribute.text + start, attribute.substr_offsets[i + 1] - start};
        switch (attribute.substr_types[i]) {
        case MD_TEXT_ENTITY: append_entity(text, part); break;
        case MD_TEXT_NULLCHAR: text += L'\xFFFD'; break;
        default: text += part; break;
        }
    }
    return text;
}

// Text of an HTML fragment. Tags and comments go, line breaks stay.
[[nodiscard]] std::wstring strip_html(std::wstring_view html)
{
    std::wstring text;
    while (!html.empty()) {
        const auto open = html.find(L'<');
        text += html.substr(0, open);
        if (open == std::wstring_view::npos) {
            break;
        }
        html.remove_prefix(open);
        const bool is_comment = html.starts_with(L"<!--");
        const auto close = html.find(is_comment ? L"-->" : L">");
        if (close == std::wstring_view::npos) {
            break;
        }
        html.remove_prefix(close + (is_comment ? 3 : 1));
    }
    const auto first = text.find_first_not_of(L" \t\n");
    if (first == std::wstring::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(L" \t\n") - first + 1);
}

// GitHub's rule for heading anchors.
[[nodiscard]] std::wstring anchor_name(std::wstring_view heading)
{
    std::wstring name;
    for (const wchar_t ch : heading) {
        if (ch == L' ') {
            name.push_back(L'-');
        } else if (std::iswalnum(ch) != 0 || ch == L'-' || ch == L'_') {
            name.push_back(static_cast<wchar_t>(std::towlower(ch)));
        }
    }
    return name;
}

// Turns md4c's callbacks into blocks.
class DocumentBuilder {
public:
    [[nodiscard]] MarkdownDocument build(std::wstring_view text)
    {
        MD_PARSER parser{};
        parser.flags = MD_DIALECT_GITHUB;
        parser.enter_block = [](MD_BLOCKTYPE type, void* detail, void* self) {
            return from(self).protect([&](DocumentBuilder& builder) { builder.enter_block(type, detail); });
        };
        parser.leave_block = [](MD_BLOCKTYPE type, void*, void* self) {
            return from(self).protect([&](DocumentBuilder& builder) { builder.leave_block(type); });
        };
        parser.enter_span = [](MD_SPANTYPE type, void* detail, void* self) {
            return from(self).protect([&](DocumentBuilder& builder) { builder.enter_span(type, detail); });
        };
        parser.leave_span = [](MD_SPANTYPE type, void*, void* self) {
            return from(self).protect([&](DocumentBuilder& builder) { builder.leave_span(type); });
        };
        parser.text = [](MD_TEXTTYPE type, const MD_CHAR* data, MD_SIZE size, void* self) {
            return from(self).protect([&](DocumentBuilder& builder) { builder.add_text(type, {data, size}); });
        };
        const int result = ::md_parse(text.data(), static_cast<MD_SIZE>(text.size()), &parser, this);
        if (error_) {
            std::rethrow_exception(error_);
        }
        if (result != 0) {
            throw HResultError{E_FAIL};
        }
        return std::move(document_);
    }

private:
    struct List {
        bool ordered = false;
        bool tight = true;
        std::uint32_t next_number = 1;
        bool started = false;
    };

    [[nodiscard]] static DocumentBuilder& from(void* self) noexcept { return *static_cast<DocumentBuilder*>(self); }

    // Exceptions must not travel through md4c's C code: keep them for build().
    template <typename Action>
    [[nodiscard]] int protect(Action action) noexcept
    {
        try {
            action(*this);
            return 0;
        } catch (...) {
            error_ = std::current_exception();
            return -1;
        }
    }

    void enter_block(MD_BLOCKTYPE type, void* detail)
    {
        switch (type) {
        case MD_BLOCK_QUOTE:
            close_text();
            push_quote(ThemeColor::quote_bar);
            break;
        case MD_BLOCK_ADMONITION:
            close_text();
            enter_admonition(attribute_text(static_cast<const MD_BLOCK_ADMONITION_DETAIL*>(detail)->type));
            break;
        case MD_BLOCK_UL:
            close_text();
            lists_.push_back(List{.tight = static_cast<const MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0});
            break;
        case MD_BLOCK_OL: {
            const auto& list = *static_cast<const MD_BLOCK_OL_DETAIL*>(detail);
            close_text();
            lists_.push_back(List{true, list.is_tight != 0, list.start});
            break;
        }
        case MD_BLOCK_LI: enter_item(*static_cast<const MD_BLOCK_LI_DETAIL*>(detail)); break;
        case MD_BLOCK_FOOTNOTE_DEF_SECTION:
            add_block(BlockKind::rule, 20.0F);
            break;
        case MD_BLOCK_FOOTNOTE_DEF:
            close_text();
            marker_ = {ListMarker::Kind::number, static_cast<const MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail)->id};
            push_indent(list_indent);
            break;
        case MD_BLOCK_HR: add_block(BlockKind::rule, 16.0F); break;
        case MD_BLOCK_H: {
            const auto level = static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level;
            Block& block = open_text(BlockKind::heading, level <= 2 ? 24.0F : 18.0F);
            block.level = static_cast<std::uint8_t>(level);
            block.color = ThemeColor::heading;
            break;
        }
        case MD_BLOCK_P: open_paragraph(); break;
        case MD_BLOCK_CODE:
            close_text();
            read_code_language(attribute_text(static_cast<const MD_BLOCK_CODE_DETAIL*>(detail)->lang));
            raw_.clear();
            break;
        case MD_BLOCK_HTML:
            close_text();
            raw_.clear();
            break;
        case MD_BLOCK_TABLE:
            close_text();
            document_.tables.push_back(Table{.first_row = block_count(),
                                             .columns = static_cast<const MD_BLOCK_TABLE_DETAIL*>(detail)->col_count});
            break;
        case MD_BLOCK_THEAD: in_table_head_ = true; break;
        case MD_BLOCK_TBODY: in_table_head_ = false; break;
        case MD_BLOCK_TR: {
            Table& table = document_.tables.back();
            Block& row = add_block(BlockKind::table_row, table.row_count == 0 ? 12.0F : 0.0F);
            row.table = static_cast<std::uint32_t>(document_.tables.size() - 1);
            row.continues = table.row_count > 0;
            row.header = in_table_head_;
            ++table.row_count;
            break;
        }
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            count_piece();
            RichText cell;
            const auto align = static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align;
            cell.alignment = align == MD_ALIGN_CENTER  ? Alignment::center
                             : align == MD_ALIGN_RIGHT ? Alignment::right
                                                       : Alignment::left;
            document_.blocks.back().cells.push_back(std::move(cell));
            text_open_ = true;
            break;
        }
        case MD_BLOCK_DOC:
        case MD_BLOCK_BLANK: break;
        }
    }

    void leave_block(MD_BLOCKTYPE type)
    {
        switch (type) {
        case MD_BLOCK_QUOTE:
        case MD_BLOCK_ADMONITION:
            close_text();
            pop_quote();
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            close_text();
            lists_.pop_back();
            break;
        case MD_BLOCK_LI:
        case MD_BLOCK_FOOTNOTE_DEF:
            if (marker_.kind != ListMarker::Kind::none) {
                open_paragraph();  // empty item: still show its marker
            }
            close_text();
            indents_.pop_back();
            break;
        case MD_BLOCK_H:
            add_anchor();
            close_text();
            break;
        case MD_BLOCK_CODE: add_code(); break;
        case MD_BLOCK_HTML:
            if (auto text = strip_html(raw_); !text.empty()) {
                open_paragraph().cells.front().text = std::move(text);
                close_text();
            }
            break;
        case MD_BLOCK_P:
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: close_text(); break;
        default: break;
        }
    }

    void enter_span(MD_SPANTYPE type, void* detail)
    {
        if (image_depth_ > 0) {
            image_depth_ += type == MD_SPAN_IMG ? 1U : 0U;
            return;
        }
        switch (type) {
        case MD_SPAN_STRONG: ++bold_; break;
        case MD_SPAN_EM: ++italic_; break;
        case MD_SPAN_DEL: ++strike_; break;
        case MD_SPAN_CODE: ++code_; break;
        case MD_SPAN_A:
            link_ = add_link(attribute_text(static_cast<const MD_SPAN_A_DETAIL*>(detail)->href));
            break;
        case MD_SPAN_IMG: enter_image(attribute_text(static_cast<const MD_SPAN_IMG_DETAIL*>(detail)->src)); break;
        case MD_SPAN_FOOTNOTE_REF:
            append(L"[" + std::to_wstring(static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail)->id) + L"]");
            break;
        default: break;
        }
    }

    void leave_span(MD_SPANTYPE type)
    {
        if (image_depth_ > 0) {
            if (type == MD_SPAN_IMG && --image_depth_ == 0) {
                leave_image();
            }
            return;
        }
        switch (type) {
        case MD_SPAN_STRONG: --bold_; break;
        case MD_SPAN_EM: --italic_; break;
        case MD_SPAN_DEL: --strike_; break;
        case MD_SPAN_CODE: --code_; break;
        case MD_SPAN_A: link_ = no_index; break;
        default: break;
        }
    }

    void add_text(MD_TEXTTYPE type, std::wstring_view text)
    {
        switch (type) {
        case MD_TEXT_CODE:
            if (code_ > 0 || image_depth_ > 0) {
                append(text);
            } else {
                raw_ += text;
            }
            break;
        case MD_TEXT_HTML:
            if (!text_open_) {
                raw_ += text;
            } else if (text.starts_with(L"<br")) {
                append(L"\n");
            }
            break;
        case MD_TEXT_BR: append(L"\n"); break;
        case MD_TEXT_SOFTBR: append(L" "); break;
        case MD_TEXT_NULLCHAR: append(L"\xFFFD"); break;
        case MD_TEXT_ENTITY: {
            std::wstring decoded;
            append_entity(decoded, text);
            append(decoded);
            break;
        }
        default: append(text); break;
        }
    }

    // --- blocks ------------------------------------------------------------

    [[nodiscard]] std::uint32_t block_count() const noexcept
    {
        return static_cast<std::uint32_t>(document_.blocks.size());
    }

    [[nodiscard]] float indent() const noexcept { return indents_.empty() ? 0.0F : indents_.back(); }
    void push_indent(float step) { indents_.push_back(std::min(indent() + step, max_indent)); }

    void count_piece()
    {
        if (++pieces_ > MarkdownTooLarge::max_pieces) {
            throw MarkdownTooLarge{};
        }
    }

    Block& add_block(BlockKind kind, float space_before)
    {
        count_piece();
        close_text();
        Block block;
        block.kind = kind;
        block.indent = indent();
        block.space_before = document_.blocks.empty() ? 0.0F : space_before;
        block.marker = std::exchange(marker_, {});
        block.quotes = quotes_;
        return document_.blocks.emplace_back(std::move(block));
    }

    Block& open_text(BlockKind kind, float space_before)
    {
        Block& block = add_block(kind, space_before);
        block.cells.emplace_back();
        text_open_ = true;
        return block;
    }

    Block& open_paragraph()
    {
        const bool tight_item = marker_.kind != ListMarker::Kind::none && !lists_.empty() && lists_.back().tight;
        return open_text(BlockKind::paragraph, tight_item && !first_item_ ? 4.0F : 10.0F);
    }

    void close_text() noexcept { text_open_ = false; }

    void push_quote(ThemeColor color)
    {
        if (quotes_.size() < max_quote_bars) {
            quotes_.push_back(QuoteBar{++last_quote_, indent(), color});
        } else {
            ++hidden_quotes_;
        }
        push_indent(quote_indent);
    }

    void pop_quote() noexcept
    {
        if (hidden_quotes_ > 0) {
            --hidden_quotes_;
        } else {
            quotes_.pop_back();
        }
        indents_.pop_back();
    }

    void enter_admonition(std::wstring name)
    {
        const ThemeColor color = name == L"tip"         ? ThemeColor::tip
                                 : name == L"important" ? ThemeColor::important
                                 : name == L"warning"   ? ThemeColor::warning
                                 : name == L"caution"   ? ThemeColor::caution
                                                        : ThemeColor::note;
        push_quote(color);
        if (!name.empty()) {
            name.front() = static_cast<wchar_t>(std::towupper(name.front()));
        }
        open_paragraph().color = color;
        ++bold_;
        append(name);
        --bold_;
        close_text();
    }

    void enter_item(const MD_BLOCK_LI_DETAIL& item)
    {
        close_text();
        List& list = lists_.back();
        if (item.is_task != 0) {
            marker_.kind = item.task_mark == L' ' ? ListMarker::Kind::unchecked : ListMarker::Kind::checked;
        } else {
            marker_.kind = list.ordered ? ListMarker::Kind::number : ListMarker::Kind::bullet;
        }
        marker_.number = list.next_number++;
        // A nested list follows its parent item closely, a top-level one is a new block.
        first_item_ = !std::exchange(list.started, true) && lists_.size() == 1;
        push_indent(list_indent);
    }

    void read_code_language(std::wstring_view name)
    {
        is_diagram_source_ = name.ends_with(diagram_source_suffix);
        name.remove_suffix(is_diagram_source_ ? diagram_source_suffix.size() : 0);
        code_language_ = language_from_fence(name);
    }

    // Returns why it cannot be drawn, or nothing if it is.
    [[nodiscard]] std::wstring add_diagram(Language language, std::wstring_view code)
    {
        constexpr std::size_t attempt = 20;  // units of work, also for a diagram that is refused at once
        if (diagram_work_ + attempt > DiagramLimits::work) {
            return L"The document has too many diagrams to draw all of them.";
        }
        diagram_work_ += attempt;
        auto parsed = parse_diagrams(language == Language::mermaid ? DiagramLanguage::mermaid : DiagramLanguage::plantuml, code);
        if (parsed.diagrams.empty()) {
            return parsed.problem;
        }
        for (const Diagram& diagram : parsed.diagrams) {
            diagram_work_ += work_of(diagram);
        }
        if (diagram_work_ > DiagramLimits::work) {
            return L"The document has too many diagrams to draw all of them.";
        }
        // The real sizes of the texts change neither the labels nor whether there is too much to draw.
        const auto measure = [](std::wstring_view, LabelStyle, float) { return DrawingSize{10.0F, 10.0F}; };
        const auto drawing = lay_out_diagrams(parsed.diagrams, measure);
        if (!drawing) {
            return L"The diagram is too large to be drawn.";
        }
        diagram_work_ += work_of(*drawing);
        Block& block = add_block(BlockKind::diagram, 12.0F);
        block.diagram = static_cast<std::uint32_t>(document_.diagrams.size());
        document_.diagrams.push_back(std::move(parsed.diagrams));
        block.cells.push_back(RichText{.text = text_of(*drawing)});
        return {};
    }

    void add_code()
    {
        const Language language = code_language_;
        const std::wstring_view code{raw_};
        float space = 12.0F;
        if ((language == Language::plantuml || language == Language::mermaid) && !is_diagram_source_) {
            const std::wstring problem = add_diagram(language, code);
            if (problem.empty()) {
                raw_.clear();
                return;
            }
            Block& reason = add_block(BlockKind::paragraph, space);
            reason.color = ThemeColor::muted;
            reason.cells.push_back(RichText{.text = problem});
            space = 4.0F;
        }
        LexState state;
        std::size_t position = 0;
        bool first = true;
        do {
            Block& block = add_block(BlockKind::code, first ? space : 0.0F);
            block.continues = !first;
            first = false;
            const std::size_t chunk = position;
            for (unsigned lines = 0;
                 lines < code_chunk_lines && position < code.size() && position - chunk < code_chunk_characters; ++lines) {
                const std::size_t end = std::min(code.find(L'\n', position), code.size());
                state = lex_line(language, code, LineRange{position, end}, state, block.tokens);
                position = std::min(end + 1, code.size());
            }
            for (Token& token : block.tokens) {
                token.start -= static_cast<std::uint32_t>(chunk);
            }
            auto text = code.substr(chunk, position - chunk);
            if (text.ends_with(L'\n')) {
                text.remove_suffix(1);
            }
            block.cells.push_back(RichText{.text = std::wstring{text}});
        } while (position < code.size());
        raw_.clear();
    }

    void add_anchor()
    {
        const Block& heading = document_.blocks.back();
        if (heading.kind != BlockKind::heading) {
            return;
        }
        auto name = anchor_name(heading.cells.front().text);
        // Repeated headings get "-1", "-2" and so on, unless another heading has that name already.
        const std::wstring original = name;
        while (anchor_uses_.contains(name)) {
            name = original + L"-" + std::to_wstring(++anchor_uses_[original]);
        }
        anchor_uses_.emplace(name, 0);
        document_.anchors.push_back(Anchor{std::move(name), block_count() - 1});
    }

    // --- inline content ----------------------------------------------------

    [[nodiscard]] std::uint32_t add_link(std::wstring url)
    {
        document_.links.push_back(std::move(url));
        return static_cast<std::uint32_t>(document_.links.size() - 1);
    }

    void enter_image(std::wstring source)
    {
        constexpr std::wstring_view base64 = L";base64,";
        image_depth_ = 1;
        image_source_.clear();
        if (const auto data = source.find(base64); source.starts_with(L"data:image/") && data != std::wstring::npos) {
            image_source_ = source.substr(data + base64.size());
        }
        muted_ = true;
        image_text_start_ = text_open_ ? document_.blocks.back().cells.back().text.size() : 0;
    }

    void leave_image()
    {
        muted_ = false;
        if (image_source_.empty()) {
            return;  // its alternative text stays in the paragraph
        }
        if (document_.blocks.empty() || document_.blocks.back().kind == BlockKind::table_row) {
            return;
        }
        // Replace the alternative text with an image block and go on in a new paragraph.
        std::wstring alternative;
        if (text_open_) {
            RichText& text = document_.blocks.back().cells.back();
            alternative = text.text.substr(std::min(image_text_start_, text.text.size()));
            text.text.resize(text.text.size() - alternative.size());
            std::erase_if(text.spans, [&](const TextSpan& span) { return span.start >= image_text_start_; });
            if (text.text.empty() && document_.blocks.back().marker.kind == ListMarker::Kind::none) {
                document_.blocks.pop_back();
            }
        }
        document_.images.push_back(EmbeddedImage{std::exchange(image_source_, {})});
        Block& block = add_block(BlockKind::image, 10.0F);
        block.image = static_cast<std::uint32_t>(document_.images.size() - 1);
        block.cells.push_back(RichText{.text = std::move(alternative)});
    }

    void append(std::wstring_view text)
    {
        if (!text_open_) {
            if (text.find_first_not_of(L" \n") == std::wstring_view::npos) {
                return;
            }
            text.remove_prefix(text.find_first_not_of(L" \n"));
            open_paragraph();  // tight list items have no paragraph of their own
        }
        RichText& target = document_.blocks.back().cells.back();
        const SpanStyle style{bold_ > 0, italic_ > 0, strike_ > 0, code_ > 0, muted_};
        const auto start = static_cast<std::uint32_t>(target.text.size());
        const auto length = static_cast<std::uint32_t>(text.size());
        target.text += text;
        if (style == SpanStyle{} && link_ == no_index) {
            return;
        }
        if (!target.spans.empty()) {
            TextSpan& last = target.spans.back();
            if (last.start + last.length == start && last.style == style && last.link == link_) {
                last.length += length;
                return;
            }
        }
        target.spans.push_back(TextSpan{start, length, style, link_});
    }

    MarkdownDocument document_;
    std::size_t pieces_ = 0;
    std::exception_ptr error_;

    std::vector<List> lists_;
    std::vector<QuoteBar> quotes_;
    std::size_t hidden_quotes_ = 0;  // open quotes beyond max_quote_bars
    std::vector<float> indents_;     // total indent of each open container
    std::unordered_map<std::wstring, unsigned> anchor_uses_;
    ListMarker marker_;  // waits for the first block of its item
    std::uint32_t last_quote_ = 0;
    bool first_item_ = false;
    bool in_table_head_ = false;
    bool text_open_ = false;

    std::wstring raw_;  // code or HTML block being collected
    Language code_language_ = Language::plain;
    bool is_diagram_source_ = false;
    std::size_t diagram_work_ = 0;  // of all diagrams so far

    unsigned bold_ = 0;
    unsigned italic_ = 0;
    unsigned strike_ = 0;
    unsigned code_ = 0;
    bool muted_ = false;
    std::uint32_t link_ = no_index;

    unsigned image_depth_ = 0;
    std::wstring image_source_;
    std::size_t image_text_start_ = 0;
};

}  // namespace

MarkdownDocument parse_markdown(std::wstring_view text)
{
    return DocumentBuilder{}.build(text);
}

}  // namespace previewer
