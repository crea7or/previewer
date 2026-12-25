#include "diagram/diagram_text.h"

#include "highlight/language.h"

#include <algorithm>
#include <array>

namespace previewer::detail {
namespace {

constexpr std::size_t longest_label = 2'000;

[[nodiscard]] constexpr bool is_blank(wchar_t ch) noexcept { return ch == L' ' || ch == L'\t' || ch == L'\xA0'; }
[[nodiscard]] constexpr bool is_digit(wchar_t ch) noexcept { return ch >= L'0' && ch <= L'9'; }
[[nodiscard]] constexpr bool is_letter(wchar_t ch) noexcept
{
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
}
[[nodiscard]] constexpr bool is_name_part(wchar_t ch) noexcept
{
    return is_letter(ch) || is_digit(ch) || ch == L'_' || (ch >= 0x80 && ch != L'\xA0' && ch != L'\xAB' && ch != L'\xBB');
}

// Tags for formatting. Others are text, such as List<String>.
[[nodiscard]] bool is_format_tag(std::wstring_view name) noexcept
{
    constexpr auto names = std::to_array<std::wstring_view>({L"b", L"i", L"u", L"s", L"w", L"size", L"color", L"font",
        L"back", L"plain", L"sub", L"sup", L"strong", L"em", L"code", L"span", L"div", L"p", L"center", L"small", L"big"});
    return std::ranges::any_of(names, [name](std::wstring_view known) { return equals_ignore_case(known, name); });
}

// Moves past a tag that starts here and adds what it stands for.
[[nodiscard]] bool read_tag(Cursor& cursor, std::wstring& label)
{
    const auto end = cursor.rest().substr(0, 100).find(L'>');
    if (end == std::wstring_view::npos) {
        return false;
    }
    auto tag = cursor.rest().substr(1, end - 1);
    if (tag.starts_with(L'&')) {  // an icon
        cursor.advance(end + 1);
        return true;
    }
    if (tag.starts_with(L'/')) {
        tag.remove_prefix(1);
    }
    const auto name = tag.substr(0, static_cast<std::size_t>(std::ranges::find_if_not(tag, is_letter) - tag.begin()));
    if (equals_ignore_case(name, L"br")) {
        label += L'\n';
    } else if (!is_format_tag(name)) {
        return false;
    }
    cursor.advance(end + 1);
    return true;
}

// #quot; and #35; of Mermaid.
[[nodiscard]] bool read_entity(Cursor& cursor, std::wstring& label)
{
    const auto end = cursor.rest().substr(0, 10).find(L';');
    if (end == std::wstring_view::npos || end < 2) {
        return false;
    }
    const auto name = cursor.rest().substr(1, end - 1);
    if (std::ranges::all_of(name, is_digit)) {
        unsigned value = 0;
        for (const wchar_t digit : name) {
            value = std::min(value * 10 + static_cast<unsigned>(digit - L'0'), 0x110000U);
        }
        if (value >= 0x10000 && value < 0x110000) {
            label += static_cast<wchar_t>(0xD7C0 + (value >> 10));
            label += static_cast<wchar_t>(0xDC00 + (value & 0x3FF));
        } else {
            const bool is_character = value >= 0x20 && value < 0x10000 && (value < 0xD800 || value > 0xDFFF);
            label += is_character ? static_cast<wchar_t>(value) : L'\xFFFD';
        }
        cursor.advance(end + 1);
        return true;
    }
    struct Entity {
        std::wstring_view name;
        wchar_t character;
    };
    constexpr auto entities = std::to_array<Entity>({{L"quot", L'"'}, {L"amp", L'&'}, {L"lt", L'<'}, {L"gt", L'>'},
                                                     {L"apos", L'\''}, {L"nbsp", L' '}, {L"semi", L';'}});
    const auto found = std::ranges::find(entities, name, &Entity::name);
    if (found == entities.end()) {
        return false;
    }
    label += found->character;
    cursor.advance(end + 1);
    return true;
}

[[nodiscard]] bool is_marker(DiagramLanguage language, const Cursor& cursor) noexcept
{
    const auto rest = cursor.rest();
    return rest.starts_with(L"**") || (language == DiagramLanguage::plantuml && rest.starts_with(L"\"\""));
}

constexpr auto plantuml_blocks = std::to_array<std::wstring_view>({L"header", L"footer", L"caption", L"legend", L"title"});

[[nodiscard]] bool read_text_block(std::wstring_view statement, std::wstring_view word, const Line& line, LineReader& lines, CommonParts& parts)
{
    auto text = trimmed(statement.substr(word.size()));
    if (word == L"legend") {  // the block has the text, the statement only the place
        while (!text.empty()) {
            const auto place = text.substr(0, text.find(L' '));
            constexpr auto places = std::to_array<std::wstring_view>({L"left", L"right", L"center", L"top", L"bottom"});
            if (std::ranges::none_of(places, [place](std::wstring_view known) { return equals_ignore_case(known, place); })) {
                fail_at(line);
            }
            text = trimmed(text.substr(place.size()));
        }
    }
    std::wstring block;
    if (text.empty()) {
        const std::wstring apart = L"end " + std::wstring{word};
        const std::wstring joined = L"end" + std::wstring{word};
        block = lines.take_block(line, std::array<std::wstring_view, 2>{apart, joined});
    } else {
        block = text;
    }
    std::wstring label = label_text(DiagramLanguage::plantuml, block);
    if (word == L"title") {
        parts.texts.title = std::move(label);
    } else if (word == L"header") {
        parts.texts.header = std::move(label);
    } else if (!label.empty()) {
        parts.texts.remarks.push_back(std::move(label));
    }
    return true;
}

[[nodiscard]] bool read_plantuml_common(const Line& line, LineReader& lines, CommonParts& parts)
{
    const std::wstring_view text = line.text;
    if (text.starts_with(L"!")) {
        if (starts_with_word(text, L"!theme") || starts_with_word(text, L"!pragma")) {
            return true;
        }
        const auto name = text.substr(0, text.find(L' '));
        if (name == L"!include") {  // the rest can be drawn, but the reader has to know
            if (!parts.has_include) {
                parts.has_include = true;
                parts.texts.remarks.push_back(L"Line " + std::to_wstring(line.number) +
                                              L" includes another file. Such files are not opened, so parts can be missing.");
            }
            return true;
        }
        throw DiagramError{L"Line " + std::to_wstring(line.number) + L" uses \x201C" + std::wstring{name.substr(0, 40)} +
                           L"\x201D. Other files are not opened and macros are not supported.", line.number};
    }
    if (starts_with_word(text, L"skinparam")) {
        if (text.ends_with(L'{')) {
            for (std::size_t open = 1; open > 0;) {
                if (lines.done()) {
                    fail_at(line);
                }
                const std::wstring& inner = lines.take().text;
                open += inner.ends_with(L'{') ? 1U : 0U;
                open -= inner == L"}" ? 1U : 0U;
            }
        }
        return true;
    }
    if (text == L"<style>") {
        static_cast<void>(lines.take_block(line, std::array<std::wstring_view, 1>{L"</style>"}));
        return true;
    }
    if (equals_ignore_case(text, L"left to right direction")) {
        parts.direction = Direction::right;
        return true;
    }
    if (equals_ignore_case(text, L"top to bottom direction")) {
        parts.direction = Direction::down;
        return true;
    }
    // A participant can have such a name too.
    const auto space = text.find(L' ');
    const auto second = space == std::wstring_view::npos ? std::wstring_view{} : trimmed(text.substr(space));
    if (starts_with_arrow(second) || second.starts_with(L":")) {
        return false;
    }
    const bool has_side = starts_with_word(text, L"left") || starts_with_word(text, L"right") || starts_with_word(text, L"center");
    const auto statement = has_side && (starts_with_word(second, L"header") || starts_with_word(second, L"footer")) ? second : text;
    for (const std::wstring_view word : plantuml_blocks) {
        if (starts_with_word(statement, word)) {
            return read_text_block(statement, word, line, lines, parts);
        }
    }
    if (starts_with_word(text, L"mainframe")) {
        parts.texts.remarks.push_back(label_text(DiagramLanguage::plantuml, second));
        return true;
    }
    // The readers know what else can be hidden.
    if (equals_ignore_case(second, L"footbox") && (starts_with_word(text, L"hide") || starts_with_word(text, L"show"))) {
        parts.repeats_participants = starts_with_word(text, L"show");
        return true;
    }
    constexpr auto ignored = std::to_array<std::wstring_view>({L"scale", L"allowmixing", L"allow_mixing"});
    return std::ranges::any_of(ignored, [text](std::wstring_view word) { return starts_with_word(text, word); });
}

[[nodiscard]] bool read_mermaid_common(const Line& line, LineReader& lines, CommonParts& parts)
{
    const std::wstring_view text = line.text;
    if (starts_with_word(text, L"accDescr") && text.ends_with(L'{')) {
        static_cast<void>(lines.take_block(line, std::array<std::wstring_view, 1>{L"}"}));
        return true;
    }
    if (starts_with_word(text, L"accTitle") || starts_with_word(text, L"accDescr")) {
        return true;
    }
    if (starts_with_word(text, L"title")) {
        auto title = trimmed(text.substr(5));
        if (title.starts_with(L':')) {
            title = trimmed(title.substr(1));
        } else if (starts_with_arrow(title)) {
            return false;
        }
        parts.texts.title = label_text(DiagramLanguage::mermaid, title);
        return true;
    }
    if (starts_with_word(text, L"direction")) {
        if (const auto direction = direction_from(trimmed(text.substr(9)))) {
            parts.direction = *direction;
            return true;
        }
    }
    return false;
}

}  // namespace

void fail_at(const Line& line)
{
    constexpr std::size_t longest = 80;
    std::wstring text = line.text.substr(0, longest);
    std::ranges::replace(text, L'\n', L' ');
    throw DiagramError{L"Line " + std::to_wstring(line.number) + L" is not supported: " + text +
                       (line.text.size() > longest ? L"\x2026" : L""), line.number};
}

void fail_too_large() { throw DiagramError{L"The diagram is too large to be drawn."}; }

std::wstring_view trimmed(std::wstring_view text) noexcept
{
    while (!text.empty() && is_blank(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_blank(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool starts_with_word(std::wstring_view text, std::wstring_view word) noexcept
{
    return text.size() >= word.size() && equals_ignore_case(text.substr(0, word.size()), word) &&
           (text.size() == word.size() || !is_name_part(text[word.size()]));
}

bool starts_with_arrow(std::wstring_view text) noexcept
{
    text = trimmed(text);
    if (text.starts_with(L'"')) {
        const auto end = text.find(L'"', 1);
        return end != std::wstring_view::npos && !text.substr(end + 1).starts_with(L'"') && starts_with_arrow(text.substr(end + 1));
    }
    const std::size_t signs = std::min(text.find_first_not_of(L"<|*^#}+"), text.size());
    const bool has_letter = signs == 0 && !text.empty() && (text[0] == L'o' || text[0] == L'x' || text[0] == L'0');
    text.remove_prefix(std::min(has_letter ? 1 : signs, text.size()));
    if (text.size() < 2) {
        return false;
    }
    const wchar_t next = text[1];
    switch (text[0]) {
    case L'-': return next == L'-' || next == L'>' || next == L'[' || next == L'.' || (!has_letter && !is_blank(next));
    case L'.': return next == L'.' || next == L'>';
    case L'=': return next == L'=' || next == L'>';
    case L'~': return next == L'~' || next == L'>';
    default: return false;
    }
}

std::wstring label_text(DiagramLanguage language, std::wstring_view source)
{
    source = trimmed(source);
    if (language == DiagramLanguage::mermaid && source.size() >= 2 && source.starts_with(L'`') && source.ends_with(L'`')) {
        source = source.substr(1, source.size() - 2);  // Markdown
    }
    std::wstring label;
    for (Cursor cursor{source}; !cursor.done();) {
        if (label.size() >= longest_label) {
            if (label.back() >= 0xD800 && label.back() <= 0xDBFF) {  // the first half of a character
                label.pop_back();
            }
            label += L'\x2026';
            break;
        }
        if (cursor.peek() == L'\\' && cursor.peek(1) == L'n') {
            label += L'\n';
            cursor.advance(2);
        } else if (cursor.peek() == L'\\' && cursor.peek(1) == L't' && language == DiagramLanguage::plantuml) {
            label += L"    ";
            cursor.advance(2);
        } else if (is_marker(language, cursor)) {
            cursor.advance(2);
        } else if ((cursor.peek() == L'<' && read_tag(cursor, label)) ||
                   (cursor.peek() == L'#' && language == DiagramLanguage::mermaid && read_entity(cursor, label))) {
            continue;
        } else {
            label += cursor.peek();
            cursor.advance();
        }
    }
    return std::wstring{trimmed(label)};
}

void Cursor::skip_space() noexcept
{
    while (is_blank(peek())) {
        advance();
    }
}

bool Cursor::take(std::wstring_view mark) noexcept
{
    const bool found = rest().starts_with(mark);
    advance(found ? mark.size() : 0);
    return found;
}

bool Cursor::take_word(std::wstring_view word) noexcept
{
    const std::size_t start = position_;
    skip_space();
    if (!starts_with_word(rest(), word)) {
        position_ = start;
        return false;
    }
    advance(word.size());
    skip_space();
    return true;
}

std::wstring_view Cursor::take_name() noexcept
{
    const std::size_t start = position_;
    while (!done()) {
        if (is_name_part(peek()) || (peek() == L'.' && position_ > start && is_name_part(peek(1)))) {
            advance();
        } else if (position_ > start && peek() == L':' && peek(1) == L':' && is_name_part(peek(2))) {
            advance(2);
        } else {
            break;
        }
    }
    return text_.substr(start, position_ - start);
}

std::size_t Cursor::count(wchar_t ch) noexcept
{
    const std::size_t start = position_;
    while (peek() == ch && !done()) {
        advance();
    }
    return position_ - start;
}

std::optional<std::wstring_view> Cursor::take_until(std::wstring_view mark) noexcept
{
    const auto found = rest().find(mark);
    if (found == std::wstring_view::npos) {
        return std::nullopt;
    }
    const auto text = rest().substr(0, found);
    advance(found + mark.size());
    return text;
}

std::optional<std::wstring_view> Cursor::take_quoted() noexcept
{
    if (peek() != L'"') {
        return std::nullopt;
    }
    const std::size_t start = position_;
    advance();
    const auto text = take_until(L"\"");
    if (!text) {
        position_ = start;
    }
    return text;
}

std::wstring LineReader::take_block(const Line& opening, std::span<const std::wstring_view> ends)
{
    std::wstring text;
    while (!done()) {
        const Line& line = take();
        if (std::ranges::any_of(ends, [&line](std::wstring_view end) { return equals_ignore_case(end, line.text); })) {
            return text;
        }
        text += (text.empty() ? L"" : L"\n") + line.text;
    }
    fail_at(opening);
}

bool read_common(DiagramLanguage language, const Line& line, LineReader& lines, CommonParts& parts)
{
    return language == DiagramLanguage::plantuml ? read_plantuml_common(line, lines, parts)
                                                 : read_mermaid_common(line, lines, parts);
}

std::optional<Direction> direction_from(std::wstring_view name) noexcept
{
    if (equals_ignore_case(name, L"TB") || equals_ignore_case(name, L"TD")) {
        return Direction::down;
    }
    if (equals_ignore_case(name, L"BT")) {
        return Direction::up;
    }
    if (equals_ignore_case(name, L"LR")) {
        return Direction::right;
    }
    return equals_ignore_case(name, L"RL") ? std::optional{Direction::left} : std::nullopt;
}

}  // namespace previewer::detail
