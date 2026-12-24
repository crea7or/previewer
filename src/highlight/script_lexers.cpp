// Python, SQL, shell, PowerShell, batch and CMake.

#include "highlight/lexer_detail.h"

#include <utility>

namespace previewer::detail {
namespace {

using enum TokenKind;

constexpr TokenKind variable = attribute;  // variables share the colour of attributes

constexpr auto python_words = sorted(std::to_array<Word>({
    {L"and"}, {L"as"}, {L"assert"}, {L"async"}, {L"await"}, {L"break"}, {L"class"}, {L"continue"}, {L"def"},
    {L"del"}, {L"elif"}, {L"else"}, {L"except"}, {L"finally"}, {L"for"}, {L"from"}, {L"global"}, {L"if"},
    {L"import"}, {L"in"}, {L"is"}, {L"lambda"}, {L"nonlocal"}, {L"not"}, {L"or"}, {L"pass"}, {L"raise"},
    {L"return"}, {L"try"}, {L"while"}, {L"with"}, {L"yield"}, {L"bool", type}, {L"bytearray", type},
    {L"bytes", type}, {L"complex", type}, {L"dict", type}, {L"float", type}, {L"frozenset", type}, {L"int", type},
    {L"list", type}, {L"object", type}, {L"set", type}, {L"str", type}, {L"tuple", type}, {L"type", type},
    {L"True", constant}, {L"False", constant}, {L"None", constant}, {L"NotImplemented", constant},
    {L"self", constant}, {L"cls", constant},
}));

constexpr auto sql_words = sorted(std::to_array<Word>({
    {L"add"}, {L"all"}, {L"alter"}, {L"and"}, {L"any"}, {L"as"}, {L"asc"}, {L"begin"}, {L"between"}, {L"by"},
    {L"cascade"}, {L"case"}, {L"check"}, {L"column"}, {L"commit"}, {L"constraint"}, {L"create"}, {L"cross"},
    {L"cursor"}, {L"database"}, {L"declare"}, {L"default"}, {L"delete"}, {L"desc"}, {L"distinct"}, {L"do"},
    {L"drop"}, {L"else"}, {L"elsif"}, {L"end"}, {L"except"}, {L"exec"}, {L"execute"}, {L"exists"}, {L"explain"},
    {L"fetch"}, {L"for"}, {L"foreign"}, {L"from"}, {L"full"}, {L"function"}, {L"go"}, {L"grant"}, {L"group"},
    {L"having"}, {L"if"}, {L"in"}, {L"index"}, {L"inner"}, {L"insert"}, {L"intersect"}, {L"into"}, {L"is"},
    {L"join"}, {L"key"}, {L"language"}, {L"lateral"}, {L"left"}, {L"like"}, {L"limit"}, {L"loop"}, {L"merge"},
    {L"natural"}, {L"not"}, {L"offset"}, {L"on"}, {L"or"}, {L"order"}, {L"outer"}, {L"over"}, {L"partition"},
    {L"primary"}, {L"procedure"}, {L"recursive"}, {L"references"}, {L"replace"}, {L"return"}, {L"returning"},
    {L"returns"}, {L"revoke"}, {L"right"}, {L"rollback"}, {L"row"}, {L"rows"}, {L"schema"}, {L"select"},
    {L"set"}, {L"table"}, {L"temporary"}, {L"then"}, {L"to"}, {L"top"}, {L"transaction"}, {L"trigger"},
    {L"truncate"}, {L"union"}, {L"unique"}, {L"update"}, {L"use"}, {L"using"}, {L"values"}, {L"view"},
    {L"when"}, {L"where"}, {L"while"}, {L"window"}, {L"with"}, {L"bigint", type}, {L"binary", type},
    {L"bit", type}, {L"blob", type}, {L"boolean", type}, {L"bytea", type}, {L"char", type}, {L"date", type},
    {L"datetime", type}, {L"datetime2", type}, {L"decimal", type}, {L"double", type}, {L"float", type},
    {L"int", type}, {L"integer", type}, {L"interval", type}, {L"json", type}, {L"jsonb", type}, {L"money", type},
    {L"nchar", type}, {L"numeric", type}, {L"nvarchar", type}, {L"real", type}, {L"serial", type},
    {L"smallint", type}, {L"text", type}, {L"time", type}, {L"timestamp", type}, {L"timestamptz", type},
    {L"tinyint", type}, {L"uniqueidentifier", type}, {L"uuid", type}, {L"varbinary", type}, {L"varchar", type},
    {L"xml", type}, {L"true", constant}, {L"false", constant}, {L"null", constant},
}));

constexpr auto shell_words = sorted(std::to_array<Word>({
    {L"case"}, {L"do"}, {L"done"}, {L"elif"}, {L"else"}, {L"esac"}, {L"fi"}, {L"for"}, {L"function"}, {L"if"},
    {L"in"}, {L"select"}, {L"then"}, {L"time"}, {L"until"}, {L"while"}, {L"alias", function}, {L"break", function},
    {L"cd", function}, {L"command", function}, {L"continue", function}, {L"declare", function},
    {L"echo", function}, {L"eval", function}, {L"exec", function}, {L"exit", function}, {L"export", function},
    {L"false", function}, {L"getopts", function}, {L"kill", function}, {L"let", function}, {L"local", function},
    {L"popd", function}, {L"printf", function}, {L"pushd", function}, {L"pwd", function}, {L"read", function},
    {L"readonly", function}, {L"return", function}, {L"set", function}, {L"shift", function},
    {L"shopt", function}, {L"source", function}, {L"test", function}, {L"trap", function}, {L"true", function},
    {L"type", function}, {L"typeset", function}, {L"ulimit", function}, {L"umask", function},
    {L"unalias", function}, {L"unset", function}, {L"wait", function},
}));

constexpr auto powershell_words = sorted(std::to_array<Word>({
    {L"begin"}, {L"break"}, {L"catch"}, {L"class"}, {L"clean"}, {L"continue"}, {L"data"}, {L"do"},
    {L"dynamicparam"}, {L"else"}, {L"elseif"}, {L"end"}, {L"enum"}, {L"exit"}, {L"filter"}, {L"finally"},
    {L"for"}, {L"foreach"}, {L"from"}, {L"function"}, {L"hidden"}, {L"if"}, {L"in"}, {L"param"}, {L"process"},
    {L"return"}, {L"static"}, {L"switch"}, {L"throw"}, {L"trap"}, {L"try"}, {L"until"}, {L"using"}, {L"while"},
}));

constexpr auto powershell_operators = sorted(std::to_array<Word>({
    {L"and"}, {L"as"}, {L"band"}, {L"bnot"}, {L"bor"}, {L"bxor"}, {L"ccontains"}, {L"ceq"}, {L"cge"}, {L"cgt"},
    {L"cle"}, {L"clike"}, {L"clt"}, {L"cmatch"}, {L"cne"}, {L"contains"}, {L"creplace"}, {L"csplit"}, {L"eq"},
    {L"f"}, {L"ge"}, {L"gt"}, {L"ieq"}, {L"imatch"}, {L"in"}, {L"is"}, {L"isnot"}, {L"join"}, {L"le"}, {L"like"},
    {L"lt"}, {L"match"}, {L"ne"}, {L"not"}, {L"notcontains"}, {L"notin"}, {L"notlike"}, {L"notmatch"}, {L"or"},
    {L"replace"}, {L"shl"}, {L"shr"}, {L"split"}, {L"xor"},
}));

constexpr auto powershell_constants = sorted(std::to_array<Word>({
    {L"$true", constant}, {L"$false", constant}, {L"$null", constant},
}));

constexpr auto batch_words = sorted(std::to_array<Word>({
    {L"call"}, {L"do"}, {L"else"}, {L"endlocal"}, {L"exit"}, {L"for"}, {L"goto"}, {L"if"}, {L"in"},
    {L"setlocal"}, {L"cmdextversion"}, {L"defined"}, {L"equ"}, {L"errorlevel"}, {L"exist"}, {L"geq"}, {L"gtr"},
    {L"leq"}, {L"lss"}, {L"neq"}, {L"not"}, {L"assoc", function}, {L"attrib", function}, {L"cd", function},
    {L"chcp", function}, {L"chdir", function}, {L"cls", function}, {L"color", function}, {L"copy", function},
    {L"date", function}, {L"del", function}, {L"dir", function}, {L"echo", function}, {L"erase", function},
    {L"find", function}, {L"findstr", function}, {L"ftype", function}, {L"md", function}, {L"mkdir", function},
    {L"mklink", function}, {L"more", function}, {L"move", function}, {L"path", function}, {L"pause", function},
    {L"popd", function}, {L"prompt", function}, {L"pushd", function}, {L"rd", function}, {L"ren", function},
    {L"rename", function}, {L"rmdir", function}, {L"set", function}, {L"shift", function}, {L"sort", function},
    {L"start", function}, {L"time", function}, {L"timeout", function}, {L"title", function}, {L"type", function},
    {L"ver", function}, {L"where", function}, {L"xcopy", function}, {L"nul", constant},
}));

constexpr auto cmake_words = sorted(std::to_array<Word>({
    {L"block"}, {L"break"}, {L"cmake_language"}, {L"continue"}, {L"else"}, {L"elseif"}, {L"endblock"},
    {L"endforeach"}, {L"endfunction"}, {L"endif"}, {L"endmacro"}, {L"endwhile"}, {L"foreach"}, {L"function"},
    {L"if"}, {L"include"}, {L"macro"}, {L"return"}, {L"while"},
}));

constexpr auto cmake_constants = sorted(std::to_array<Word>({
    {L"false", constant}, {L"no", constant}, {L"off", constant}, {L"on", constant}, {L"true", constant},
    {L"yes", constant},
}));

struct StringRules {
    wchar_t quote = L'"';
    wchar_t escape = L'\0';  // 0: none
    bool doubled = false;    // two quotes stand for one
};

// Colours a string and, separately, the variables in it. Returns true if it is closed.
// `skip_variable` moves past a variable that starts here, or returns false.
template <typename SkipVariable>
bool lex_string(LineScanner& scanner, std::size_t start, StringRules rules, SkipVariable skip_variable)
{
    bool closed = false;
    while (!scanner.done() && !closed) {
        const std::size_t here = scanner.position();
        const wchar_t ch = scanner.peek();
        if (ch == rules.quote) {
            const bool pair = rules.doubled && scanner.peek(1) == rules.quote;
            scanner.advance(pair ? 2 : 1);
            closed = !pair;
        } else if (ch == rules.escape && ch != L'\0') {
            scanner.advance(2);
        } else if (skip_variable()) {
            scanner.emit(start, here, string);
            scanner.emit(here, variable);
            start = scanner.position();
        } else {
            scanner.advance();
        }
    }
    scanner.emit(start, string);
    return closed;
}

constexpr auto no_variables = [] { return false; };

// At "$(": moves past the matching parenthesis, or past "$(" if the line has none.
void skip_substitution(LineScanner& scanner) noexcept
{
    const auto rest = scanner.may_search() ? scanner.rest() : std::wstring_view{};
    int depth = 0;
    for (std::size_t i = 1; i < rest.size(); ++i) {
        if (rest[i] == L'(') {
            ++depth;
        } else if (rest[i] == L')' && --depth == 0) {
            scanner.advance(i + 1);
            return;
        }
    }
    scanner.search_failed();
    scanner.advance(2);
}

// True at the start of the line and after a character that ends a word.
[[nodiscard]] bool starts_word(const LineScanner& scanner, std::size_t begin) noexcept
{
    const std::size_t position = scanner.position();
    return position == begin || std::wstring_view{L" \t;&|(){},="}.find(scanner.text()[position - 1]) !=
                                    std::wstring_view::npos;
}

// --- Python ----------------------------------------------------------------

class PythonLexer {
public:
    PythonLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.outer != 0) {
            continue_string(scanner_.position());
        } else {
            scanner_.skip_while(is_space);
            if (const std::size_t start = scanner_.position(); scanner_.peek() == L'@') {
                scanner_.advance();
                scanner_.skip_while([](wchar_t ch) { return is_name(ch) || ch == L'.'; });
                scanner_.emit(start, preprocessor);
            } else {
                lex_soft_keyword();
            }
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    // LexState::outer is the quote of an open string, count the number of quotes: 1 or 3.

    // "match" and "case" are keywords only at the start of a block.
    void lex_soft_keyword()
    {
        const std::size_t start = scanner_.position();
        const auto last = scanner_.rest().find_last_not_of(L" \t");
        scanner_.skip_while(is_name);
        const auto word = scanner_.since(start);
        if ((word == L"match" || word == L"case") && is_space(scanner_.peek()) &&
            scanner_.text()[start + last] == L':') {
            scanner_.emit(start, keyword);
        } else {
            scanner_.move_to(start);
        }
    }

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (ch == L'#') {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'"' || ch == L'\'') {
            open_string(start);
        } else if (is_digit(ch) || (ch == L'.' && is_digit(scanner_.peek(1)))) {
            scanner_.advance();
            skip_number(scanner_);
            scanner_.emit(start, number);
        } else if (is_name(ch)) {
            lex_word();
        } else {
            scanner_.advance();
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        scanner_.skip_while(is_name);
        const auto word = scanner_.since(start);
        const wchar_t next = scanner_.peek();
        if ((next == L'"' || next == L'\'') && word.size() <= 2 &&
            word.find_first_not_of(L"rRbBuUfFtT") == std::wstring_view::npos) {
            open_string(start);
            return;
        }
        const bool is_member = start > 0 && scanner_.text()[start - 1] == L'.';
        const auto previous = std::exchange(previous_, word);
        if (previous == L"def") {
            scanner_.emit(start, function);
        } else if (previous == L"class") {
            scanner_.emit(start, type);
        } else if (const auto kind = is_member ? std::nullopt : find_word(python_words, word)) {
            scanner_.emit(start, *kind);
        } else if (scanner_.next_visible() == L'(') {
            scanner_.emit(start, function);
        } else if (const auto guess = guess_from_case(word)) {
            scanner_.emit(start, *guess);
        }
    }

    void open_string(std::size_t start)
    {
        const wchar_t quote = scanner_.peek();
        const bool is_long = scanner_.peek(1) == quote && scanner_.peek(2) == quote;
        state_.outer = static_cast<std::uint8_t>(quote);
        state_.count = is_long ? 3 : 1;
        scanner_.advance(state_.count);
        continue_string(start);
    }

    void continue_string(std::size_t start)
    {
        const auto quote = static_cast<wchar_t>(state_.outer);
        bool escaped_end = false;
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            escaped_end = ch == L'\\' && scanner_.position() + 1 == scanner_.end();
            const bool closes =
                ch == quote && (state_.count == 1 || (scanner_.peek(1) == quote && scanner_.peek(2) == quote));
            scanner_.advance(closes ? state_.count : ch == L'\\' ? 2 : 1);
            if (closes) {
                state_ = LexState{};
                break;
            }
        }
        if (state_.count == 1 && !escaped_end) {
            state_ = LexState{};  // unterminated
        }
        scanner_.emit(start, string);
    }

    LineScanner scanner_;
    LexState state_;
    std::wstring_view previous_;
};

// --- SQL -------------------------------------------------------------------

class SqlLexer {
public:
    SqlLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.mode == block_comment) {
            continue_comment(scanner_.position());
        } else if (state_.mode == quoted) {
            continue_string(scanner_.position());
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    enum Mode : std::uint8_t { code, block_comment, quoted };

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        if (ch == L'-' && next == L'-') {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'/' && next == L'*') {
            scanner_.advance(2);
            continue_comment(start);
        } else if (ch == L'\'') {
            scanner_.advance();
            continue_string(start);
        } else if (ch == L'"' || ch == L'`') {
            scanner_.advance();
            scanner_.skip_past(std::wstring_view{&ch, 1});  // a name in quotes
        } else if (is_digit(ch) || (ch == L'.' && is_digit(next))) {
            scanner_.advance();
            skip_number(scanner_);
            scanner_.emit(start, number);
        } else if (ch == L':' && next == L':') {
            scanner_.advance(2);  // a cast
        } else if (ch == L'@' || ((ch == L':' || ch == L'$') && is_name(next))) {
            scanner_.skip_while([ch](wchar_t c) { return c == ch; });
            scanner_.skip_while(is_name);
            scanner_.emit(start, variable);
        } else if (is_name(ch)) {
            lex_word();
        } else {
            scanner_.advance();
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        scanner_.skip_while(is_name);
        const auto word = scanner_.since(start);
        if (word.size() == 1 && scanner_.peek() == L'\'') {
            scanner_.advance();  // N'..', E'..' and similar
            continue_string(start);
        } else if (const auto kind = find_word_ignore_case(sql_words, word)) {
            scanner_.emit(start, *kind);
        } else if (scanner_.peek() == L'(') {
            scanner_.emit(start, function);
        }
    }

    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"*/") ? code : block_comment;
        scanner_.emit(start, comment);
    }

    void continue_string(std::size_t start)
    {
        const bool closed = lex_string(scanner_, start, {.quote = L'\'', .doubled = true}, no_variables);
        state_.mode = closed ? code : quoted;
    }

    LineScanner scanner_;
    LexState state_;
};

// --- shell -----------------------------------------------------------------

class ShellLexer {
public:
    ShellLexer(LineScanner scanner, LexState state) noexcept
        : scanner_{scanner}, state_{state}, begin_{scanner.position()}, arithmetic_checked_{begin_}
    {
    }

    [[nodiscard]] LexState run()
    {
        switch (state_.mode) {
        case here_document: return continue_here_document();
        case double_quoted:
        case single_quoted:
        case escaped_quoted: continue_string(begin_); break;
        default: break;
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return next_.mode == here_document ? next_ : state_;
    }

private:
    // For a here-document, data and count say where its end mark is written; outer is 1
    // if the end may be indented.
    enum Mode : std::uint8_t { code, double_quoted, single_quoted, escaped_quoted, here_document };

    [[nodiscard]] LexState continue_here_document()
    {
        if (state_.outer != 0) {
            scanner_.skip_while(is_space);
        }
        const bool is_end = scanner_.rest() == scanner_.text().substr(state_.data, state_.count);
        scanner_.move_to_end();
        scanner_.emit(begin_, string);
        return is_end ? LexState{} : state_;
    }

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (is_space(ch)) {
            scanner_.skip_while(is_space);
        } else if (ch == L'#' && starts_word(scanner_, begin_)) {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'\\') {
            scanner_.advance(2);
        } else if (ch == L'"' || ch == L'\'' || scanner_.looking_at(L"$'")) {
            scanner_.advance(ch == L'$' ? 2 : 1);
            state_.mode = ch == L'"' ? double_quoted : ch == L'$' ? escaped_quoted : single_quoted;
            expects_command_ = false;
            continue_string(start);
        } else if (skip_variable()) {
            scanner_.emit(start, variable);
            expects_command_ = false;
        } else if (scanner_.looking_at(L"<<")) {
            lex_here_mark();
        } else if (is_name(ch) || ch == L'.' || ch == L'/' || ch == L'-' || ch == L'~') {
            lex_word();
        } else {
            scanner_.advance();
            if (std::wstring_view{L";&|({!"}.find(ch) != std::wstring_view::npos) {
                expects_command_ = true;
            }
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        const bool is_command = expects_command_ && starts_word(scanner_, begin_);
        scanner_.skip_while([](wchar_t ch) {
            return is_name(ch) || std::wstring_view{L".-/+:@%~#"}.find(ch) != std::wstring_view::npos;
        });
        const auto word = scanner_.since(start);
        if (is_command && scanner_.peek() == L'=' && std::ranges::all_of(word, is_name)) {
            scanner_.emit(start, variable);
            scanner_.advance();
            assigned_ = scanner_.position();
            return;  // a command may follow the assignment
        }
        if (start == assigned_) {
            emit_number(start, word);
            return;
        }
        if (is_command && scanner_.looking_at(L"()")) {
            scanner_.emit(start, function);
            scanner_.advance(2);
            return;
        }
        const auto kind = find_word(shell_words, word);
        if (kind && (is_command || word == L"in")) {
            scanner_.emit(start, *kind);
            expects_command_ = *kind == keyword && word != L"for" && word != L"case" && word != L"select" &&
                               word != L"function" && word != L"in";
            return;
        }
        expects_command_ = false;
        emit_number(start, word);
    }

    void emit_number(std::size_t start, std::wstring_view word)
    {
        if (is_number(word)) {
            scanner_.emit(start, number);
        }
    }

    // Whether there is a "((" before the current position. Looks at each character once.
    [[nodiscard]] bool is_after_arithmetic() noexcept
    {
        const std::size_t position = scanner_.position();
        for (; !has_arithmetic_ && arithmetic_checked_ + 1 < position; ++arithmetic_checked_) {
            has_arithmetic_ = scanner_.text().substr(arithmetic_checked_, 2) == L"((";
        }
        return has_arithmetic_;
    }

    // <<END, <<-END or << 'END'. The text starts on the next line.
    void lex_here_mark()
    {
        const bool is_shift = is_after_arithmetic();
        scanner_.advance(2);
        if (scanner_.peek() == L'<' || is_shift) {
            scanner_.advance();  // a here-string or a shift
            return;
        }
        const bool indented = scanner_.peek() == L'-';
        if (indented) {
            scanner_.advance();
        }
        scanner_.skip_while(is_space);
        const wchar_t quote = scanner_.peek();
        const bool is_quoted = quote == L'"' || quote == L'\'';
        const std::size_t start = scanner_.position();
        if (is_quoted) {
            scanner_.advance();
        }
        const std::size_t mark = scanner_.position();
        scanner_.skip_while(is_name);
        const std::size_t length = scanner_.position() - mark;
        if (length == 0 || length > 0xFFFF || is_digit(scanner_.text()[mark])) {
            scanner_.move_to(start);
            return;
        }
        if (is_quoted && scanner_.peek() == quote) {
            scanner_.advance();
        }
        scanner_.emit(start, string);
        next_ = LexState{.data = static_cast<std::uint32_t>(mark),
                         .count = static_cast<std::uint16_t>(length),
                         .mode = here_document,
                         .outer = static_cast<std::uint8_t>(indented ? 1 : 0)};
    }

    [[nodiscard]] bool skip_variable() noexcept
    {
        if (scanner_.peek() != L'$') {
            return false;
        }
        const wchar_t next = scanner_.peek(1);
        if (next == L'{') {
            scanner_.skip_past(L"}");
        } else if (next == L'(' && state_.mode == double_quoted) {
            skip_substitution(scanner_);  // outside a string, its content is code
        } else if (is_digit(next) || (next != L'\0' && std::wstring_view{L"?#@*!$-"}.find(next) != std::wstring_view::npos)) {
            scanner_.advance(2);
        } else if (is_name(next)) {
            scanner_.advance();
            scanner_.skip_while(is_name);
        } else {
            return false;
        }
        return true;
    }

    void continue_string(std::size_t start)
    {
        const bool expands = state_.mode == double_quoted;
        const StringRules rules{.quote = expands ? L'"' : L'\'',
                                .escape = state_.mode == single_quoted ? L'\0' : L'\\'};
        if (lex_string(scanner_, start, rules, [&] { return expands && skip_variable(); })) {
            state_.mode = code;
        }
    }

    LineScanner scanner_;
    LexState state_;
    LexState next_;  // a here-document that starts after this line
    std::size_t begin_;
    std::size_t arithmetic_checked_;  // the line up to here has no "(("
    bool has_arithmetic_ = false;
    std::size_t assigned_ = static_cast<std::size_t>(-1);  // where the value of an assignment starts
    bool expects_command_ = true;
};

// --- PowerShell ------------------------------------------------------------

class PowerShellLexer {
public:
    PowerShellLexer(LineScanner scanner, LexState state) noexcept
        : scanner_{scanner}, state_{state}, begin_{scanner.position()}
    {
    }

    [[nodiscard]] LexState run()
    {
        switch (state_.mode) {
        case block_comment: continue_comment(begin_); break;
        case double_quoted:
        case single_quoted: continue_string(begin_); break;
        case here_double:
        case here_single: continue_here_string(); break;
        default: break;
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    enum Mode : std::uint8_t { code, block_comment, double_quoted, single_quoted, here_double, here_single };

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);
        if (ch == L'<' && next == L'#') {
            scanner_.advance(2);
            continue_comment(start);
        } else if (ch == L'#' && starts_word(scanner_, begin_)) {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'`') {
            scanner_.advance(2);
        } else if (ch == L'@' && (next == L'"' || next == L'\'') && scanner_.rest().find_first_not_of(L" \t", 2) == std::wstring_view::npos) {
            scanner_.move_to_end();
            scanner_.emit(start, string);
            state_.mode = next == L'"' ? here_double : here_single;
        } else if (ch == L'"' || ch == L'\'') {
            scanner_.advance();
            state_.mode = ch == L'"' ? double_quoted : single_quoted;
            continue_string(start);
        } else if (ch == L'$' && next != L'(' && skip_variable()) {
            const auto kind = find_word_ignore_case(powershell_constants, scanner_.since(start));
            scanner_.emit(start, kind.value_or(variable));
        } else if (ch == L'[' && lex_type()) {
            return;
        } else if (ch == L'-' && is_alpha(next) && starts_word(scanner_, begin_)) {
            scanner_.advance();
            scanner_.skip_while(is_name);
            const bool is_operator =
                find_word_ignore_case(powershell_operators, scanner_.since(start + 1)).has_value();
            scanner_.emit(start, is_operator ? keyword : preprocessor);
        } else if (is_digit(ch)) {
            skip_number(scanner_);
            scanner_.emit(start, number);
        } else if (is_name(ch)) {
            lex_word();
        } else {
            scanner_.advance();
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        const wchar_t before = start > begin_ ? scanner_.text()[start - 1] : L'\0';
        scanner_.skip_while([](wchar_t ch) { return is_name(ch) || ch == L'-'; });
        const auto word = scanner_.since(start);
        if (before == L'.' || before == L':') {
            if (scanner_.peek() == L'(') {
                scanner_.emit(start, function);
            }
        } else if (const auto kind = find_word_ignore_case(powershell_words, word)) {
            scanner_.emit(start, *kind);
        } else if (const auto dash = word.find(L'-'); dash != std::wstring_view::npos && dash + 1 < word.size()) {
            scanner_.emit(start, function);  // Verb-Noun
        }
    }

    // [string] or [System.IO.Path], but not the index in $a[i].
    [[nodiscard]] bool lex_type()
    {
        const std::size_t start = scanner_.position();
        const wchar_t before = start > begin_ ? scanner_.text()[start - 1] : L' ';
        if (is_word(before) || before == L']' || before == L')' || !is_alpha(scanner_.peek(1))) {
            return false;
        }
        const auto rest = scanner_.rest();
        const auto end = std::find_if_not(rest.begin() + 1, rest.end(), [](wchar_t ch) { return is_name(ch) || ch == L'.'; });
        if (end == rest.end()) {
            return false;
        }
        scanner_.advance(static_cast<std::size_t>(end - rest.begin()));
        scanner_.emit(start + 1, type);
        return true;
    }

    [[nodiscard]] bool skip_variable() noexcept
    {
        if (scanner_.peek() != L'$') {
            return false;
        }
        const wchar_t next = scanner_.peek(1);
        if (next == L'{') {
            scanner_.skip_past(L"}");
        } else if (next == L'(') {
            skip_substitution(scanner_);
        } else if (next == L'?' || next == L'^' || next == L'$') {
            scanner_.advance(2);
        } else if (is_name(next)) {
            scanner_.advance();
            scanner_.skip_while(is_name);
            if (scanner_.peek() == L':' && is_name(scanner_.peek(1))) {
                scanner_.advance();  // $env:Path
                scanner_.skip_while(is_name);
            }
        } else {
            return false;
        }
        return true;
    }

    void continue_comment(std::size_t start)
    {
        state_.mode = scanner_.skip_past(L"#>") ? code : block_comment;
        scanner_.emit(start, comment);
    }

    void continue_string(std::size_t start)
    {
        const bool expands = state_.mode == double_quoted;
        const StringRules rules{.quote = expands ? L'"' : L'\'', .escape = expands ? L'`' : L'\0', .doubled = true};
        if (lex_string(scanner_, start, rules, [&] { return expands && skip_variable(); })) {
            state_.mode = code;
        }
    }

    // Ends only at a line that starts with the quote and '@'.
    void continue_here_string()
    {
        const bool expands = state_.mode == here_double;
        if (scanner_.looking_at(expands ? L"\"@" : L"'@")) {
            scanner_.advance(2);
            scanner_.emit(begin_, string);
            state_.mode = code;
            return;
        }
        static_cast<void>(lex_string(scanner_, begin_, {.quote = L'\0'}, [&] { return expands && skip_variable(); }));
    }

    LineScanner scanner_;
    LexState state_;
    std::size_t begin_;
};

// --- batch -----------------------------------------------------------------

class BatchLexer {
public:
    explicit BatchLexer(LineScanner scanner) noexcept : scanner_{scanner}, begin_{scanner.position()} {}

    void run()
    {
        scanner_.skip_while([](wchar_t ch) { return is_space(ch) || ch == L'@'; });
        if (const std::size_t start = scanner_.position(); scanner_.peek() == L':') {
            const bool is_comment = scanner_.peek(1) == L':';
            scanner_.move_to_end();
            scanner_.emit(start, is_comment ? comment : function);
        }
        while (!scanner_.done()) {
            lex_item();
        }
    }

private:
    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (ch == L'^') {
            scanner_.advance(2);
        } else if (ch == L'"') {
            scanner_.advance();
            lex_string(scanner_, start, {}, [this] { return skip_variable(); });
        } else if (skip_variable()) {
            scanner_.emit(start, variable);
        } else if (is_name(ch)) {
            lex_word();
        } else {
            scanner_.advance();
            if (ch == L'&' || ch == L'|' || ch == L'(' || ch == L')') {
                in_free_text_ = false;
            }
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        const bool is_whole = starts_word(scanner_, begin_) || scanner_.text()[start - 1] == L'@';
        scanner_.skip_while([](wchar_t ch) { return is_name(ch) || ch == L'-' || ch == L'.' || ch == L'\\'; });
        const auto word = scanner_.since(start);
        if (in_free_text_ || !is_whole) {
            return;
        }
        if (is_number(word)) {
            scanner_.emit(start, number);
        } else if (find_word_ignore_case(rem, word)) {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (const auto kind = find_word_ignore_case(batch_words, word)) {
            scanner_.emit(start, *kind);
            in_free_text_ = find_word_ignore_case(free_text_commands, word).has_value();
        }
    }

    // %name%, %1, %~dp0, %%i, %%~nxi and !name!
    [[nodiscard]] bool skip_variable() noexcept
    {
        const wchar_t mark = scanner_.peek();
        const auto rest = scanner_.rest();
        if (mark == L'!') {
            const auto close = rest.find(L'!', 1);
            if (close == std::wstring_view::npos || close == 1 || !is_name(rest[1])) {
                return false;
            }
            scanner_.advance(close + 1);
            return true;
        }
        if (mark != L'%') {
            return false;
        }
        const std::size_t signs = scanner_.peek(1) == L'%' ? 2 : 1;
        const wchar_t next = scanner_.peek(signs);
        if (next == L'~') {
            scanner_.advance(signs + 1);
            scanner_.skip_while(signs == 2 ? is_alpha : +[](wchar_t ch) { return is_alpha(ch) || is_digit(ch); });
            return true;
        }
        if (signs == 2 ? is_alpha(next) : is_digit(next) || next == L'*') {
            scanner_.advance(signs + 1);
            return true;
        }
        const auto close = signs == 1 ? rest.find(L'%', 1) : std::wstring_view::npos;
        if (close == std::wstring_view::npos || close == 1) {
            return false;
        }
        scanner_.advance(close + 1);
        return true;
    }

    static constexpr auto rem = std::to_array<Word>({{L"rem", comment}});
    // Words after these are text, not commands.
    static constexpr auto free_text_commands = sorted(std::to_array<Word>({{L"echo"}, {L"set"}, {L"title"}}));

    LineScanner scanner_;
    std::size_t begin_;
    bool in_free_text_ = false;
};

// --- CMake -----------------------------------------------------------------

class CMakeLexer {
public:
    CMakeLexer(LineScanner scanner, LexState state) noexcept : scanner_{scanner}, state_{state} {}

    [[nodiscard]] LexState run()
    {
        if (state_.mode == quoted) {
            continue_string(scanner_.position());
        } else if (state_.mode != code) {
            continue_bracket(scanner_.position());
        }
        while (!scanner_.done()) {
            lex_item();
        }
        return state_;
    }

private:
    // LexState::count is the depth of parentheses, data the number of '=' in an open [==[.
    enum Mode : std::uint8_t { code, quoted, bracket_text, bracket_comment };

    void lex_item()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        if (ch == L'#') {
            scanner_.advance();
            if (!open_bracket(start, bracket_comment)) {
                scanner_.move_to_end();
                scanner_.emit(start, comment);
            }
        } else if (ch == L'[' && open_bracket(start, bracket_text)) {
            return;
        } else if (ch == L'"') {
            scanner_.advance();
            state_.mode = quoted;
            continue_string(start);
        } else if (skip_variable()) {
            scanner_.emit(start, variable);
        } else if (ch == L'(') {
            scanner_.advance();
            state_.count = static_cast<std::uint16_t>(std::min(state_.count + 1, 0xFFFF));
        } else if (ch == L')') {
            scanner_.advance();
            state_.count = static_cast<std::uint16_t>(std::max(state_.count - 1, 0));
        } else if (ch == L'\\') {
            scanner_.advance(2);
        } else if (is_space(ch)) {
            scanner_.skip_while(is_space);
        } else {
            lex_word();
        }
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        scanner_.advance();
        scanner_.skip_while([](wchar_t ch) {
            return !is_space(ch) && std::wstring_view{L"()#\"$\\"}.find(ch) == std::wstring_view::npos;
        });
        const auto word = scanner_.since(start);
        if (state_.count == 0) {
            if (scanner_.next_visible() == L'(') {
                scanner_.emit(start, find_word_ignore_case(cmake_words, word).value_or(function));
            }
        } else if (is_number(word)) {
            scanner_.emit(start, number);
        } else if (find_word_ignore_case(cmake_constants, word) ||
                   (word.size() > 1 && is_upper(word.front()) &&
                    std::ranges::all_of(word, [](wchar_t c) { return is_upper(c) || is_digit(c) || c == L'_'; }))) {
            scanner_.emit(start, constant);
        }
    }

    // At [[ or [=[; for a comment the '#' is already consumed.
    [[nodiscard]] bool open_bracket(std::size_t start, Mode mode)
    {
        const auto rest = scanner_.rest();
        if (rest.empty() || rest.front() != L'[') {
            return false;
        }
        const auto second = rest.find_first_not_of(L'=', 1);
        if (second == std::wstring_view::npos || rest[second] != L'[') {
            return false;
        }
        scanner_.advance(second + 1);
        state_.data = static_cast<std::uint32_t>(second - 1);
        state_.mode = mode;
        continue_bracket(start);
        return true;
    }

    void continue_bracket(std::size_t start)
    {
        const TokenKind kind = state_.mode == bracket_comment ? comment : string;
        while (scanner_.skip_past(L"]")) {
            const auto rest = scanner_.rest();
            const auto equals = std::min(rest.find_first_not_of(L'='), rest.size());
            if (equals == state_.data && equals < rest.size() && rest[equals] == L']') {
                scanner_.advance(equals + 1);
                state_.mode = code;
                state_.data = 0;
                break;
            }
        }
        scanner_.emit(start, kind);
    }

    // ${name}, $ENV{name}, $CACHE{name} and $<expression>
    [[nodiscard]] bool skip_variable() noexcept
    {
        if (scanner_.peek() != L'$') {
            return false;
        }
        const auto rest = scanner_.rest();
        std::size_t open = 1;
        while (open < rest.size() && is_upper(rest[open])) {
            ++open;
        }
        if (open == rest.size() || (rest[open] != L'{' && rest[open] != L'<')) {
            scanner_.advance();
            return true;
        }
        const wchar_t opener = rest[open];
        const wchar_t closer = opener == L'{' ? L'}' : L'>';
        int depth = 0;
        for (std::size_t i = open; scanner_.may_search() && i < rest.size(); ++i) {
            if (rest[i] == opener) {
                ++depth;
            } else if (rest[i] == closer && --depth == 0) {
                scanner_.advance(i + 1);
                return true;
            }
        }
        scanner_.search_failed();
        scanner_.advance(open + 1);
        return true;
    }

    void continue_string(std::size_t start)
    {
        if (lex_string(scanner_, start, {.escape = L'\\'}, [this] { return skip_variable(); })) {
            state_.mode = code;
        }
    }

    LineScanner scanner_;
    LexState state_;
};

}  // namespace

LexState lex_python(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return PythonLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_sql(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return SqlLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_shell(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return ShellLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_powershell(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return PowerShellLexer{LineScanner{text, line, tokens}, state}.run();
}

LexState lex_batch(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    BatchLexer{LineScanner{text, line, tokens}}.run();
    return state;
}

LexState lex_cmake(std::wstring_view text, LineRange line, LexState state, std::vector<Token>& tokens)
{
    return CMakeLexer{LineScanner{text, line, tokens}, state}.run();
}

}  // namespace previewer::detail
