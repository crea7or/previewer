// Makefiles, Dockerfiles, and lists of patterns such as .gitignore.

#include "highlight/lexer_detail.h"

namespace previewer::detail {
namespace {

using enum TokenKind;

constexpr TokenKind variable = attribute;  // variables share the colour of attributes

constexpr auto make_words = sorted(std::to_array<Word>({
    {L"-include"}, {L"define"}, {L"else"}, {L"endef"}, {L"endif"}, {L"export"}, {L"ifdef"}, {L"ifeq"},
    {L"ifndef"}, {L"ifneq"}, {L"include"}, {L"override"}, {L"private"}, {L"sinclude"}, {L"undefine"},
    {L"unexport"}, {L"vpath"},
}));

constexpr auto docker_words = sorted(std::to_array<Word>({
    {L"add"}, {L"arg"}, {L"cmd"}, {L"copy"}, {L"entrypoint"}, {L"env"}, {L"expose"}, {L"from"},
    {L"healthcheck"}, {L"label"}, {L"maintainer"}, {L"onbuild"}, {L"run"}, {L"shell"}, {L"stopsignal"},
    {L"user"}, {L"volume"}, {L"workdir"},
}));

// Whether the next line belongs to this one.
[[nodiscard]] bool is_continued(std::wstring_view line) noexcept
{
    const auto last = line.find_last_not_of(L'\\');
    const std::size_t marks = line.size() - (last == std::wstring_view::npos ? 0 : last + 1);
    return marks % 2 == 1;
}

// Moves past $(name), ${name}, $name or $@. One that is not closed takes the rest of the line.
// In a makefile a name without brackets has one character, unless it is one of the shell: $$name.
bool skip_variable(LineScanner& scanner, bool is_make) noexcept
{
    if (scanner.peek() != L'$' || scanner.peek(1) == L'\0') {
        return false;
    }
    const wchar_t open = scanner.peek(1);
    if (open == L'{' || (open == L'(' && is_make)) {
        const wchar_t close = open == L'{' ? L'}' : L')';
        scanner.advance(2);
        for (std::size_t depth = 1; depth > 0 && !scanner.done(); scanner.advance()) {
            const wchar_t ch = scanner.peek();
            depth = ch == open ? depth + 1 : ch == close ? depth - 1 : depth;
        }
        return true;
    }
    if (is_make && open != L'$') {
        scanner.advance(is_space(open) ? 1 : 2);
        return !is_space(open);
    }
    const std::size_t name = is_make ? 2 : 1;
    if (!is_name(scanner.peek(name))) {
        return false;
    }
    scanner.advance(name);
    scanner.skip_while(is_name);
    return true;
}

// A string ends with its line at the latest. Variables in it keep their colour.
void lex_string(LineScanner& scanner, bool is_make)
{
    std::size_t start = scanner.position();
    const wchar_t quote = scanner.peek();
    scanner.advance();
    while (!scanner.done() && scanner.peek() != quote) {
        const std::size_t position = scanner.position();
        if ((quote == L'"' || is_make) && skip_variable(scanner, is_make)) {
            scanner.emit(start, position, string);
            scanner.emit(position, variable);
            start = scanner.position();
        } else if (scanner.position() == position) {
            scanner.advance(scanner.peek() == L'\\' && quote == L'"' ? 2 : 1);
        }
    }
    scanner.advance();
    scanner.emit(start, string);
}

// --- Makefile --------------------------------------------------------------

class MakeLexer {
public:
    MakeLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, mode_{state.mode} {}

    [[nodiscard]] LexState run()
    {
        const std::uint8_t next = lex();
        return is_continued(line_) ? LexState{.mode = next} : LexState{};
    }

private:
    // What a line continues.
    enum Mode : std::uint8_t { nothing, recipe, value, remark };

    std::uint8_t lex()
    {
        if (mode_ == remark) {
            return lex_comment();
        }
        if (mode_ == recipe || (mode_ == nothing && scanner_.peek() == L'\t')) {
            return lex_rest(recipe);
        }
        if (mode_ == value) {
            return lex_rest(value);
        }
        lex_directives();
        const std::size_t separator = find_separator();
        if (separator == scanner_.end()) {
            return lex_rest(value);
        }
        // "a = b", "a := b", "a ?= b" set a variable, "a: b" and "a:: b" are rules.
        const wchar_t mark = scanner_.text()[separator];
        const auto after = scanner_.text().substr(separator, scanner_.end() - separator);
        const bool assigns = mark == L'=' || after.starts_with(L":=") || after.starts_with(L"::=");
        lex_names(separator, assigns ? variable : function);
        if (assigns || is_target_value()) {
            return lex_rest(value);
        }
        return lex_rest(value, true);
    }

    std::uint8_t lex_comment()
    {
        const std::size_t start = scanner_.position();
        scanner_.move_to_end();
        scanner_.emit(start, comment);
        return remark;
    }

    void lex_directives()
    {
        while (true) {
            scanner_.skip_while(is_space);
            const std::size_t start = scanner_.position();
            scanner_.skip_while([](wchar_t ch) { return is_lower(ch) || ch == L'-'; });
            const wchar_t next = scanner_.next_visible();
            if (!find_word(make_words, scanner_.since(start)) || is_name(scanner_.peek()) || next == L':' ||
                next == L'=') {
                scanner_.move_to(start);
                return;
            }
            scanner_.emit(start, keyword);
        }
    }

    // The first ':' or '=' outside of variables and before a comment, or else the end of the line.
    [[nodiscard]] std::size_t find_separator() const
    {
        LineScanner ahead = scanner_;
        while (!ahead.done()) {
            const wchar_t ch = ahead.peek();
            if (ch == L'=' || ch == L':') {
                return ahead.position();
            }
            if (ch == L'#') {
                break;
            }
            if (const std::size_t before = ahead.position(); !skip_variable(ahead, true) && ahead.position() == before) {
                ahead.advance();
            }
        }
        return ahead.end();
    }

    // After the ':' of a rule may stand a variable for this target: "debug: FLAGS = -g".
    [[nodiscard]] bool is_target_value() const
    {
        LineScanner ahead = scanner_;
        ahead.skip_while([](wchar_t ch) { return ch == L':'; });
        ahead.skip_while(is_space);
        ahead.skip_while(is_name);
        const auto rest = ahead.rest();
        const auto mark = rest.find_first_not_of(L" \t:?+!");
        return mark != std::wstring_view::npos && rest[mark] == L'=';
    }

    // Names up to `end`: targets or a variable.
    void lex_names(std::size_t end, TokenKind kind)
    {
        while (scanner_.position() < end) {
            const std::size_t start = scanner_.position();
            if (skip_variable(scanner_, true)) {
                scanner_.emit(start, variable);
                continue;
            }
            const auto is_part = [](wchar_t ch) { return !is_space(ch) && ch != L'$'; };
            if (!is_part(scanner_.peek())) {
                scanner_.advance();
                continue;
            }
            while (scanner_.position() < end && is_part(scanner_.peek())) {
                scanner_.advance();
            }
            const auto word = scanner_.since(start);
            const auto name = word.substr(0, word.find_last_not_of(L"?+!") + 1);  // of "NAME?="
            const bool is_special = name.size() > 1 && name[0] == L'.' && is_upper(name[1]);  // .PHONY
            scanner_.emit(start, start + name.size(), is_special ? constant : kind);
        }
    }

    // Commands, values or the files that a rule needs. `is_rule`: a ';' starts a command.
    std::uint8_t lex_rest(std::uint8_t mode, bool is_rule = false)
    {
        while (!scanner_.done()) {
            const std::size_t start = scanner_.position();
            const wchar_t ch = scanner_.peek();
            if (ch == L'#' && (mode != recipe || start == line_start_ || is_space(scanner_.text()[start - 1]))) {
                const std::uint8_t next = lex_comment();
                return mode == recipe ? mode : next;
            }
            if (skip_variable(scanner_, true)) {
                scanner_.emit(start, variable);
            } else if (scanner_.position() != start) {
                continue;
            } else if (mode == recipe && (ch == L'"' || ch == L'\'')) {
                lex_string(scanner_, true);
            } else {
                scanner_.advance(ch == L'\\' ? 2 : 1);
                mode = is_rule && ch == L';' ? static_cast<std::uint8_t>(recipe) : mode;
            }
        }
        return mode;
    }

    LineScanner scanner_;
    std::uint8_t mode_;
    std::size_t line_start_ = scanner_.position();
    std::wstring_view line_ = scanner_.rest();
};

// --- Dockerfile ------------------------------------------------------------

LexState lex_docker_line(LineScanner scanner, LexState state)
{
    enum Mode : std::uint8_t { instruction, continued };
    const auto line = scanner.rest();
    scanner.skip_while(is_space);
    const std::size_t begin = scanner.position();
    if (scanner.done()) {
        return state;
    }
    if (scanner.peek() == L'#') {  // also between the lines of an instruction, which goes on after it
        scanner.move_to_end();
        scanner.emit(begin, comment);
        return state;
    }
    bool is_from = false;
    if (state.mode == instruction) {
        while (true) {  // ONBUILD is followed by another one
            const std::size_t start = scanner.position();
            scanner.skip_while(is_name);
            const auto word = scanner.since(start);
            if (!find_word_ignore_case(docker_words, word)) {
                scanner.move_to(start);
                break;
            }
            scanner.emit(start, keyword);
            is_from = equals_ignore_case(word, L"from");
            scanner.skip_while(is_space);
            if (!equals_ignore_case(word, L"onbuild")) {
                break;
            }
        }
    }
    while (!scanner.done()) {
        const std::size_t start = scanner.position();
        const wchar_t ch = scanner.peek();
        if (ch == L'"' || ch == L'\'') {
            lex_string(scanner, false);
        } else if (skip_variable(scanner, false)) {
            scanner.emit(start, variable);
        } else if (ch == L'\\') {
            scanner.advance(2);
        } else if (is_name(ch) || ch == L'-' || ch == L'.' || ch == L'/') {
            scanner.skip_while([](wchar_t c) { return is_name(c) || c == L'-' || c == L'.' || c == L'/'; });
            const auto word = scanner.since(start);
            if (word.starts_with(L"--")) {
                scanner.emit(start, attribute);
            } else if (is_number(word)) {
                scanner.emit(start, number);
            } else if (is_from && equals_ignore_case(word, L"as")) {
                scanner.emit(start, keyword);
            }
        } else {
            scanner.advance();
        }
    }
    const auto last = line.find_last_not_of(L" \t");
    return LexState{.mode = static_cast<std::uint8_t>(is_continued(line.substr(0, last + 1)) ? continued : instruction)};
}

}  // namespace

LexState lex_makefile(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return MakeLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_dockerfile(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return lex_docker_line(LineScanner{text, line, tokens}, state);
}

// Comments, and the '!' that takes a pattern back.
LexState lex_patterns(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    LineScanner scanner{text, line, tokens};
    scanner.skip_while(is_space);
    const std::size_t start = scanner.position();
    if (scanner.peek() == L'#') {
        scanner.move_to_end();
        scanner.emit(start, comment);
    } else if (scanner.peek() == L'!') {
        scanner.advance();
        scanner.emit(start, keyword);
    }
    return state;
}

}  // namespace previewer::detail
