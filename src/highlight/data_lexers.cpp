// JSON, YAML, TOML and INI. Keys get the colour of attributes, so that they stand out
// from the values.

#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

constexpr auto json_words = sorted(std::to_array<Word>({
    {L"true", constant}, {L"false", constant}, {L"null", constant}, {L"NaN", constant}, {L"Infinity", constant},
}));

constexpr auto toml_words = sorted(std::to_array<Word>({
    {L"true", constant}, {L"false", constant}, {L"inf", constant}, {L"nan", constant},
}));

// YAML and INI files accept these in any letter case.
constexpr auto setting_words = sorted(std::to_array<Word>({
    {L"true", constant}, {L"false", constant}, {L"yes", constant}, {L"no", constant}, {L"on", constant},
    {L"off", constant}, {L"null", constant}, {L"none", constant}, {L"~", constant},
}));

[[nodiscard]] constexpr std::wstring_view trimmed(std::wstring_view text) noexcept
{
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

[[nodiscard]] std::optional<TokenKind> kind_of_value(std::wstring_view value) noexcept
{
    return is_number(value) ? std::optional{number} : find_word_ignore_case(setting_words, value);
}

[[nodiscard]] constexpr bool is_key_character(wchar_t ch) noexcept
{
    return is_word(ch) || ch == L'-' || ch == L'.';
}

// --- JSON ------------------------------------------------------------------

class JsonLexer {
public:
    JsonLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.mode == block_comment) {
            continue_comment(scanner_.position());
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    enum Mode : std::uint8_t { code, block_comment };

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            scanner_.skip_quoted(ch);
            scanner_.emit(start, scanner_.next_visible() == L':' ? attribute : string);
        } else if (ch == L'/' && next == L'/') {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'/' && next == L'*') {
            scanner_.advance(2);
            continue_comment(start);
        } else if (is_digit(ch) || ((ch == L'-' || ch == L'+' || ch == L'.') && (is_digit(next) || next == L'.'))) {
            scanner_.advance();
            skip_number(scanner_);
            scanner_.emit(start, number);
        } else if (is_word_start(ch)) {
            scanner_.skip_while(is_word);
            if (scanner_.next_visible() == L':') {
                scanner_.emit(start, attribute);
            } else if (const auto kind = find_word(json_words, scanner_.since(start))) {
                scanner_.emit(start, *kind);
            }
        } else {
            scanner_.advance();
        }
    }

    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"*/") ? code : block_comment;
        scanner_.emit(start, comment);
    }

    LineScanner scanner_;
    LexState state_;
};

// --- YAML ------------------------------------------------------------------

class YamlLexer {
public:
    YamlLexer(LineScanner scanner, LexState state) noexcept
        : scanner_{scanner}, state_{state}, begin_{scanner.position()}
    {
    }

    [[nodiscard]] LexState run()
    {
        if (state_.mode == block_text && lex_block_text()) {
            return state_;
        }
        if (state_.mode == double_quoted || state_.mode == single_quoted) {
            continue_quoted(begin_);
        } else if (state_.data == 0) {
            lex_document_marker();
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    // LexState::data is the depth of [] and {}, count the least indentation of block text.
    enum Mode : std::uint8_t { code, block_text, double_quoted, single_quoted };

    [[nodiscard]] bool lex_block_text()
    {
        scanner_.skip_while(is_space);
        const std::size_t indent = scanner_.position() - begin_;
        if (scanner_.done()) {
            return true;  // empty lines belong to the text
        }
        if (indent >= state_.count) {
            scanner_.move_to_end();
            scanner_.emit(begin_ + indent, string);
            return true;
        }
        state_ = LexState{};
        scanner_.move_to(begin_);
        return false;
    }

    void lex_document_marker()
    {
        const bool marker = (scanner_.looking_at(L"---") || scanner_.looking_at(L"...")) &&
                            (scanner_.peek(3) == L'\0' || is_space(scanner_.peek(3)));
        if (marker) {
            scanner_.advance(3);
        } else if (scanner_.peek() == L'%') {
            scanner_.move_to_end();
        }
        scanner_.emit(begin_, preprocessor);
    }

    [[nodiscard]] bool ends_token(std::size_t offset) const noexcept
    {
        const wchar_t ch = scanner_.peek(offset);
        return ch == L'\0' || is_space(ch) || (state_.data > 0 && is_flow_mark(ch));
    }

    [[nodiscard]] static constexpr bool is_flow_mark(wchar_t ch) noexcept
    {
        return ch == L',' || ch == L'[' || ch == L']' || ch == L'{' || ch == L'}';
    }

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (is_space(ch)) {
            scanner_.skip_while(is_space);
        } else if (ch == L'#' && (start == begin_ || is_space(scanner_.text()[start - 1]))) {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if ((ch == L'-' || ch == L'?') && ends_token(1)) {
            scanner_.advance();
            set_indent(start);
        } else if (ch == L'&' || ch == L'*' || ch == L'!') {
            while (!ends_token(0)) {
                scanner_.advance();
            }
            scanner_.emit(start, ch == L'!' ? type : preprocessor);
        } else if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            state_.mode = ch == L'"' ? double_quoted : single_quoted;
            continue_quoted(start);
        } else if ((ch == L'|' || ch == L'>') && state_.data == 0 && starts_block_text()) {
            scanner_.skip_while([](wchar_t c) { return !is_space(c); });
            scanner_.emit(start, keyword);
            state_.mode = block_text;
            state_.count = indent_;
        } else if (ch == L'[' || ch == L'{') {
            scanner_.advance();
            ++state_.data;
        } else if ((ch == L']' || ch == L'}') && state_.data > 0) {
            scanner_.advance();
            --state_.data;
        } else if (ch == L',' || (ch == L':' && ends_token(1))) {
            scanner_.advance();
        } else {
            lex_scalar();
        }
    }

    // | or > with an optional indentation and chomping mark, then nothing but a comment.
    [[nodiscard]] bool starts_block_text() const noexcept
    {
        auto rest = scanner_.rest().substr(1);
        rest.remove_prefix(std::min(rest.find_first_not_of(L"+-0123456789"), rest.size()));
        const auto content = std::ranges::find_if_not(rest, is_space);
        return content == rest.end() || (*content == L'#' && content != rest.begin());
    }

    void lex_scalar()
    {
        const std::size_t start = scanner_.position();
        bool is_key = false;
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            if (ch == L':' && ends_token(1)) {
                is_key = true;
                break;
            }
            if ((state_.data > 0 && is_flow_mark(ch)) || (is_space(ch) && scanner_.peek(1) == L'#')) {
                break;
            }
            scanner_.advance();
        }
        const auto value = trimmed(scanner_.since(start));
        if (is_key) {
            scanner_.emit(start, start + value.size(), attribute);
            set_indent(start);
        } else if (const auto kind = kind_of_value(value)) {
            scanner_.emit(start, start + value.size(), *kind);
        }
    }

    void continue_quoted(std::size_t start)
    {
        const bool closed = state_.mode == double_quoted ? scanner_.skip_quoted(L'"') : skip_single_quoted();
        if (!closed) {
            scanner_.emit(start, string);
            return;
        }
        state_.mode = code;
        const bool is_key = scanner_.next_visible() == L':';
        scanner_.emit(start, is_key ? attribute : string);
        if (is_key) {
            set_indent(start);
        }
    }

    [[nodiscard]] bool skip_single_quoted() noexcept
    {
        while (scanner_.skip_past(L"'")) {
            if (scanner_.peek() != L'\'') {
                return true;
            }
            scanner_.advance();
        }
        return false;
    }

    // Block text must be indented more than the key or list item it belongs to.
    void set_indent(std::size_t start) noexcept
    {
        indent_ = static_cast<std::uint16_t>(std::min<std::size_t>(start - begin_ + 1, 0xFFFF));
    }

    LineScanner scanner_;
    LexState state_;
    std::size_t begin_;
    std::uint16_t indent_ = 0;
};

// --- TOML ------------------------------------------------------------------

class TomlLexer {
public:
    TomlLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.mode != code) {
            continue_long_string(scanner_.position());
        } else if (state_.count == 0) {
            lex_table_header();
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    // LexState::count is the depth of arrays, which can span lines.
    enum Mode : std::uint8_t { code, long_double, long_single };

    void lex_table_header()
    {
        scanner_.skip_while(is_space);
        const std::size_t start = scanner_.position();
        if (scanner_.peek() != L'[') {
            return;
        }
        while (!scanner_.done() && scanner_.peek() != L'#') {
            const wchar_t ch = scanner_.peek();
            scanner_.advance();
            if (ch == L'"' || ch == L'\'') {
                scanner_.skip_past(std::wstring_view{&ch, 1});
            }
        }
        scanner_.emit(start, start + trimmed(scanner_.since(start)).size(), type);
    }

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        if (ch == L'#') {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (scanner_.looking_at(LR"(""")") || scanner_.looking_at(L"'''")) {
            scanner_.advance(3);
            state_.mode = ch == L'"' ? long_double : long_single;
            continue_long_string(start);
        } else if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            ch == L'"' ? scanner_.skip_quoted(ch) : scanner_.skip_past(L"'");
            scanner_.emit(start, is_before_equals() ? attribute : string);
        } else if (ch == L'[') {
            scanner_.advance();
            if (state_.count < 0xFFFF) {
                ++state_.count;
            }
        } else if (ch == L']') {
            scanner_.advance();
            if (state_.count > 0) {
                --state_.count;
            }
        } else if (is_word_start(ch) || is_digit(ch) || ch == L'+' || ch == L'-') {
            scanner_.advance();
            scanner_.skip_while([](wchar_t c) { return is_key_character(c) || c == L':' || c == L'+'; });
            const auto word = scanner_.since(start);
            if (is_before_equals()) {
                scanner_.emit(start, attribute);
            } else if (is_digit(ch) || is_digit(next)) {
                scanner_.emit(start, number);  // or a date or time
            } else if (const auto kind = find_word(toml_words, word.substr(ch == L'+' || ch == L'-' ? 1 : 0))) {
                scanner_.emit(start, *kind);
            }
        } else {
            scanner_.advance();
        }
    }

    [[nodiscard]] bool is_before_equals() const noexcept { return scanner_.next_visible() == L'='; }

    void continue_long_string(std::size_t start)
    {
        const bool escapes = state_.mode == long_double;
        const std::wstring_view mark = escapes ? std::wstring_view{LR"(""")"} : std::wstring_view{L"'''"};
        while (!scanner_.done()) {
            if (scanner_.looking_at(mark)) {
                scanner_.advance(mark.size());
                state_.mode = code;
                break;
            }
            scanner_.advance(escapes && scanner_.peek() == L'\\' ? 2 : 1);
        }
        scanner_.emit(start, string);
    }

    LineScanner scanner_;
    LexState state_;
};

// --- INI -------------------------------------------------------------------

void lex_ini_line(LineScanner scanner)
{
    scanner.skip_while(is_space);
    const std::size_t start = scanner.position();
    const auto line = trimmed(scanner.rest());
    if (line.empty()) {
        return;
    }
    if (line.front() == L';' || line.front() == L'#') {
        scanner.emit(start, start + line.size(), comment);
        return;
    }
    if (line.front() == L'[') {
        scanner.skip_past(L"]");
        scanner.emit(start, type);
        return;
    }
    const auto separator = line.find_first_of(L"=:");
    if (separator == std::wstring_view::npos) {
        return;
    }
    const auto key = trimmed(line.substr(0, separator));
    if (line[separator] == L':' && std::ranges::any_of(key, is_space)) {
        return;  // more likely "proxy_pass http://..." than a key
    }
    scanner.emit(start, start + key.size(), attribute);
    scanner.advance(separator + 1);
    scanner.skip_while(is_space);
    const std::size_t value_start = scanner.position();
    const wchar_t quote = scanner.peek();
    if (quote == L'"' || quote == L'\'') {
        scanner.advance();
        scanner.skip_past(std::wstring_view{&quote, 1});
        scanner.emit(value_start, string);
    } else if (const auto value = trimmed(scanner.rest()); const auto kind = kind_of_value(value)) {
        scanner.emit(value_start, value_start + value.size(), *kind);
    }
}

}  // namespace

// Zero bytes fade, the characters stand out.
LexState lex_hex_dump(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    constexpr std::size_t numbers = hex_line_bytes * 3 + 2;
    if (line.end - line.begin <= numbers) {
        return state;
    }
    LineScanner scanner{text, line, tokens};
    for (std::size_t i = 0; i < hex_line_bytes; ++i) {
        const std::size_t start = line.begin + i * 3 + (i >= hex_line_bytes / 2 ? 1U : 0U);
        if (text.substr(start, 2) == L"00") {
            scanner.emit(start, start + 2, comment);
        }
    }
    scanner.emit(line.begin + numbers, line.end, string);
    return state;
}

LexState lex_json(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return JsonLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_yaml(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return YamlLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_toml(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return TomlLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_ini(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    lex_ini_line(LineScanner{text, line, tokens});
    return state;
}

}  // namespace previewer::detail
