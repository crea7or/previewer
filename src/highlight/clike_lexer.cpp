// C, C++, Rust, JavaScript and TypeScript.

#include "highlight/lexer_detail.h"

#include <optional>
#include <span>

namespace previewer::detail {
namespace {

using enum TokenKind;

// LexState::mode. The other fields depend on it:
//   code, template_text   count = depth of ${ } nesting, data = open braces, 8 bits per level
//   block_comment         outer = nesting depth (Rust nests comments); count and data as in code
//   quoted                outer = the quote character; count and data as in code
//   raw_string            C++: data = offset of the delimiter, count = its length
//                         Rust: count = number of #
// outer is 0 in code, raw_string and template_text.
enum Mode : std::uint8_t { code, block_comment, raw_string, quoted, template_text, verbatim, multi_quote, backtick };

constexpr std::uint16_t max_template_depth = 4;

constexpr auto c_words = sorted(std::to_array<Word>({
    {L"auto"}, {L"break"}, {L"case"}, {L"const"}, {L"continue"}, {L"default"}, {L"do"}, {L"else"}, {L"enum"},
    {L"extern"}, {L"for"}, {L"goto"}, {L"if"}, {L"inline"}, {L"register"}, {L"restrict"}, {L"return"},
    {L"sizeof"}, {L"static"}, {L"struct"}, {L"switch"}, {L"typedef"}, {L"union"}, {L"volatile"}, {L"while"},
    {L"_Alignas"}, {L"_Alignof"}, {L"_Atomic"}, {L"_Generic"}, {L"_Noreturn"}, {L"_Static_assert"},
    {L"_Thread_local"}, {L"alignas"}, {L"alignof"}, {L"constexpr"}, {L"static_assert"}, {L"thread_local"},
    {L"typeof"}, {L"_Bool", type}, {L"bool", type}, {L"char", type}, {L"double", type}, {L"float", type},
    {L"int", type}, {L"long", type}, {L"short", type}, {L"signed", type}, {L"unsigned", type}, {L"void", type},
    {L"size_t", type}, {L"ptrdiff_t", type}, {L"int8_t", type}, {L"int16_t", type}, {L"int32_t", type},
    {L"int64_t", type}, {L"uint8_t", type}, {L"uint16_t", type}, {L"uint32_t", type}, {L"uint64_t", type},
    {L"intptr_t", type}, {L"uintptr_t", type}, {L"wchar_t", type}, {L"NULL", constant}, {L"true", constant},
    {L"false", constant}, {L"nullptr", constant},
}));

constexpr auto cpp_words = sorted(std::to_array<Word>({
    {L"alignas"}, {L"alignof"}, {L"and"}, {L"asm"}, {L"auto"}, {L"break"}, {L"case"}, {L"catch"}, {L"class"},
    {L"co_await"}, {L"co_return"}, {L"co_yield"}, {L"concept"}, {L"const"}, {L"const_cast"}, {L"consteval"},
    {L"constexpr"}, {L"constinit"}, {L"continue"}, {L"decltype"}, {L"default"}, {L"delete"}, {L"do"},
    {L"dynamic_cast"}, {L"else"}, {L"enum"}, {L"explicit"}, {L"export"}, {L"extern"}, {L"final"}, {L"for"},
    {L"friend"}, {L"goto"}, {L"if"}, {L"import"}, {L"inline"}, {L"module"}, {L"mutable"}, {L"namespace"},
    {L"new"}, {L"noexcept"}, {L"not"}, {L"operator"}, {L"or"}, {L"override"}, {L"private"}, {L"protected"},
    {L"public"}, {L"register"}, {L"reinterpret_cast"}, {L"requires"}, {L"return"}, {L"sizeof"}, {L"static"},
    {L"static_assert"}, {L"static_cast"}, {L"struct"}, {L"switch"}, {L"template"}, {L"this"},
    {L"thread_local"}, {L"throw"}, {L"try"}, {L"typedef"}, {L"typeid"}, {L"typename"}, {L"union"}, {L"using"},
    {L"virtual"}, {L"volatile"}, {L"while"}, {L"bool", type}, {L"char", type}, {L"char8_t", type},
    {L"char16_t", type}, {L"char32_t", type}, {L"double", type}, {L"float", type}, {L"int", type},
    {L"long", type}, {L"short", type}, {L"signed", type}, {L"unsigned", type}, {L"void", type},
    {L"wchar_t", type}, {L"size_t", type}, {L"ptrdiff_t", type}, {L"int8_t", type}, {L"int16_t", type},
    {L"int32_t", type}, {L"int64_t", type}, {L"uint8_t", type}, {L"uint16_t", type}, {L"uint32_t", type},
    {L"uint64_t", type}, {L"intptr_t", type}, {L"uintptr_t", type}, {L"string", type}, {L"string_view", type},
    {L"wstring", type}, {L"wstring_view", type}, {L"vector", type}, {L"array", type}, {L"span", type},
    {L"optional", type}, {L"unique_ptr", type}, {L"shared_ptr", type}, {L"NULL", constant}, {L"true", constant},
    {L"false", constant}, {L"nullptr", constant},
}));

constexpr auto rust_words = sorted(std::to_array<Word>({
    {L"as"}, {L"async"}, {L"await"}, {L"break"}, {L"const"}, {L"continue"}, {L"crate"}, {L"dyn"}, {L"else"},
    {L"enum"}, {L"extern"}, {L"fn"}, {L"for"}, {L"if"}, {L"impl"}, {L"in"}, {L"let"}, {L"loop"}, {L"match"},
    {L"mod"}, {L"move"}, {L"mut"}, {L"pub"}, {L"ref"}, {L"return"}, {L"self"}, {L"static"}, {L"struct"},
    {L"super"}, {L"trait"}, {L"type"}, {L"union"}, {L"unsafe"}, {L"use"}, {L"where"}, {L"while"}, {L"yield"},
    {L"Self", type}, {L"bool", type}, {L"char", type}, {L"f32", type}, {L"f64", type}, {L"i8", type},
    {L"i16", type}, {L"i32", type}, {L"i64", type}, {L"i128", type}, {L"isize", type}, {L"str", type},
    {L"u8", type}, {L"u16", type}, {L"u32", type}, {L"u64", type}, {L"u128", type}, {L"usize", type},
    {L"true", constant}, {L"false", constant},
}));

constexpr auto js_words = sorted(std::to_array<Word>({
    {L"async"}, {L"await"}, {L"break"}, {L"case"}, {L"catch"}, {L"class"}, {L"const"}, {L"continue"},
    {L"debugger"}, {L"default"}, {L"delete"}, {L"do"}, {L"else"}, {L"export"}, {L"extends"}, {L"finally"},
    {L"for"}, {L"from"}, {L"function"}, {L"get"}, {L"if"}, {L"import"}, {L"in"}, {L"instanceof"}, {L"let"},
    {L"new"}, {L"of"}, {L"return"}, {L"set"}, {L"static"}, {L"super"}, {L"switch"}, {L"this"}, {L"throw"},
    {L"try"}, {L"typeof"}, {L"var"}, {L"void"}, {L"while"}, {L"with"}, {L"yield"}, {L"true", constant},
    {L"false", constant}, {L"null", constant}, {L"undefined", constant}, {L"NaN", constant},
    {L"Infinity", constant},
}));

constexpr auto ts_words = sorted(std::to_array<Word>({
    {L"abstract"}, {L"as"}, {L"asserts"}, {L"async"}, {L"await"}, {L"break"}, {L"case"}, {L"catch"},
    {L"class"}, {L"const"}, {L"continue"}, {L"debugger"}, {L"declare"}, {L"default"}, {L"delete"}, {L"do"},
    {L"else"}, {L"enum"}, {L"export"}, {L"extends"}, {L"finally"}, {L"for"}, {L"from"}, {L"function"},
    {L"get"}, {L"if"}, {L"implements"}, {L"import"}, {L"in"}, {L"infer"}, {L"instanceof"}, {L"interface"},
    {L"is"}, {L"keyof"}, {L"let"}, {L"namespace"}, {L"new"}, {L"of"}, {L"override"}, {L"private"},
    {L"protected"}, {L"public"}, {L"readonly"}, {L"return"}, {L"satisfies"}, {L"set"}, {L"static"},
    {L"super"}, {L"switch"}, {L"this"}, {L"throw"}, {L"try"}, {L"type"}, {L"typeof"}, {L"var"}, {L"while"},
    {L"with"}, {L"yield"}, {L"any", type}, {L"bigint", type}, {L"boolean", type}, {L"never", type},
    {L"number", type}, {L"object", type}, {L"string", type}, {L"symbol", type}, {L"unknown", type},
    {L"void", type}, {L"true", constant}, {L"false", constant}, {L"null", constant}, {L"undefined", constant},
    {L"NaN", constant}, {L"Infinity", constant},
}));

constexpr auto csharp_words = sorted(std::to_array<Word>({
    {L"abstract"}, {L"as"}, {L"async"}, {L"await"}, {L"base"}, {L"break"}, {L"case"}, {L"catch"}, {L"checked"},
    {L"class"}, {L"const"}, {L"continue"}, {L"default"}, {L"delegate"}, {L"do"}, {L"else"}, {L"enum"}, {L"event"},
    {L"explicit"}, {L"extern"}, {L"finally"}, {L"fixed"}, {L"for"}, {L"foreach"}, {L"from"}, {L"get"},
    {L"global"}, {L"goto"}, {L"if"}, {L"implicit"}, {L"in"}, {L"init"}, {L"interface"}, {L"internal"}, {L"is"},
    {L"let"}, {L"lock"}, {L"nameof"}, {L"namespace"}, {L"new"}, {L"operator"}, {L"orderby"}, {L"out"},
    {L"override"}, {L"params"}, {L"partial"}, {L"private"}, {L"protected"}, {L"public"}, {L"readonly"},
    {L"record"}, {L"ref"}, {L"required"}, {L"return"}, {L"sealed"}, {L"select"}, {L"set"}, {L"sizeof"},
    {L"stackalloc"}, {L"static"}, {L"struct"}, {L"switch"}, {L"this"}, {L"throw"}, {L"try"}, {L"typeof"},
    {L"unchecked"}, {L"unsafe"}, {L"using"}, {L"var"}, {L"virtual"}, {L"volatile"}, {L"when"}, {L"where"},
    {L"while"}, {L"with"}, {L"yield"}, {L"bool", type}, {L"byte", type}, {L"char", type}, {L"decimal", type},
    {L"double", type}, {L"dynamic", type}, {L"float", type}, {L"int", type}, {L"long", type}, {L"nint", type},
    {L"nuint", type}, {L"object", type}, {L"sbyte", type}, {L"short", type}, {L"string", type}, {L"uint", type},
    {L"ulong", type}, {L"ushort", type}, {L"void", type}, {L"true", constant}, {L"false", constant},
    {L"null", constant},
}));

constexpr auto java_words = sorted(std::to_array<Word>({
    {L"abstract"}, {L"assert"}, {L"break"}, {L"case"}, {L"catch"}, {L"class"}, {L"continue"}, {L"default"},
    {L"do"}, {L"else"}, {L"enum"}, {L"extends"}, {L"final"}, {L"finally"}, {L"for"}, {L"if"}, {L"implements"},
    {L"import"}, {L"instanceof"}, {L"interface"}, {L"native"}, {L"new"}, {L"package"}, {L"permits"},
    {L"private"}, {L"protected"}, {L"public"}, {L"record"}, {L"return"}, {L"sealed"}, {L"static"},
    {L"strictfp"}, {L"super"}, {L"switch"}, {L"synchronized"}, {L"this"}, {L"throw"}, {L"throws"},
    {L"transient"}, {L"try"}, {L"var"}, {L"volatile"}, {L"while"}, {L"yield"}, {L"boolean", type},
    {L"byte", type}, {L"char", type}, {L"double", type}, {L"float", type}, {L"int", type}, {L"long", type},
    {L"short", type}, {L"void", type}, {L"true", constant}, {L"false", constant}, {L"null", constant},
}));

constexpr auto go_words = sorted(std::to_array<Word>({
    {L"break"}, {L"case"}, {L"chan"}, {L"const"}, {L"continue"}, {L"default"}, {L"defer"}, {L"else"},
    {L"fallthrough"}, {L"for"}, {L"func"}, {L"go"}, {L"goto"}, {L"if"}, {L"import"}, {L"interface"}, {L"map"},
    {L"package"}, {L"range"}, {L"return"}, {L"select"}, {L"struct"}, {L"switch"}, {L"type"}, {L"var"},
    {L"any", type}, {L"bool", type}, {L"byte", type}, {L"comparable", type}, {L"complex128", type},
    {L"complex64", type}, {L"error", type}, {L"float32", type}, {L"float64", type}, {L"int", type},
    {L"int16", type}, {L"int32", type}, {L"int64", type}, {L"int8", type}, {L"rune", type}, {L"string", type},
    {L"uint", type}, {L"uint16", type}, {L"uint32", type}, {L"uint64", type}, {L"uint8", type},
    {L"uintptr", type}, {L"true", constant}, {L"false", constant}, {L"nil", constant}, {L"iota", constant},
}));

[[nodiscard]] std::span<const Word> words_of(Language language) noexcept
{
    switch (language) {
    case Language::c: return c_words;
    case Language::rust: return rust_words;
    case Language::javascript: return js_words;
    case Language::typescript: return ts_words;
    case Language::csharp: return csharp_words;
    case Language::java: return java_words;
    case Language::go: return go_words;
    default: return cpp_words;
    }
}

class CLikeLexer {
public:
    CLikeLexer(Language language, LineScanner scanner, LexState state) noexcept
        : scanner_{scanner}, state_{state}, words_{words_of(language)},
          is_rust_{language == Language::rust},
          is_script_{language == Language::javascript || language == Language::typescript},
          is_cpp_{language == Language::cpp},
          is_c_family_{is_cpp_ || language == Language::c},
          is_csharp_{language == Language::csharp},
          is_java_{language == Language::java},
          is_go_{language == Language::go}
    {
    }

    [[nodiscard]] LexState run()
    {
        if (state_.mode == code && (is_c_family_ || is_csharp_)) {
            lex_directive();
        }
        while (!scanner_.done()) {
            switch (state_.mode) {
            case block_comment: continue_comment(scanner_.position()); break;
            case raw_string: continue_raw_string(scanner_.position()); break;
            case quoted: continue_quoted(scanner_.position()); break;
            case verbatim: continue_verbatim(scanner_.position()); break;
            case multi_quote: continue_multi_quote(scanner_.position()); break;
            case backtick: continue_backtick(scanner_.position()); break;
            case template_text: continue_template(scanner_.position()); break;
            default: lex_code(); break;
            }
        }
        if (state_.mode == quoted && !quote_continues()) {
            state_.mode = code;  // unterminated string
            state_.outer = 0;
        }
        return state_;
    }

private:
    void lex_directive()
    {
        scanner_.skip_while(is_space);
        if (scanner_.peek() != L'#') {
            return;
        }
        const std::size_t start = scanner_.position();
        scanner_.advance();
        scanner_.skip_while(is_space);
        const std::size_t name = scanner_.position();
        scanner_.skip_while(is_word);
        const auto directive = scanner_.text().substr(name, scanner_.position() - name);
        if (directive == L"error" || directive == L"warning" || directive == L"region" ||
            directive == L"endregion") {
            scanner_.move_to_end();  // free text
        }
        scanner_.emit(start, preprocessor);
        if (directive == L"include") {
            scanner_.skip_while(is_space);
            if (scanner_.peek() == L'<') {
                const std::size_t header = scanner_.position();
                scanner_.skip_past(L">");
                scanner_.emit(header, string);
            }
        }
    }

    void lex_code()
    {
        const std::size_t start = scanner_.position();
        const wchar_t ch = scanner_.peek();
        const wchar_t next = scanner_.peek(1);

        if (is_space(ch)) {
            scanner_.skip_while(is_space);
            return;
        }
        if (ch == L'/' && next == L'/') {
            scanner_.move_to_end();
            scanner_.emit(start, comment);
        } else if (ch == L'/' && next == L'*') {
            scanner_.advance(2);
            state_.mode = block_comment;
            state_.outer = 1;
            continue_comment(start);
        } else if (is_digit(ch) || (ch == L'.' && is_digit(next))) {
            lex_number();
            after_value_ = true;
        } else if (is_csharp_ && lex_csharp_string()) {
            return;
        } else if (is_java_ && scanner_.looking_at(LR"(""")")) {
            scanner_.advance(3);
            state_ = LexState{.count = 3, .mode = multi_quote, .outer = 1};
            continue_multi_quote(start);
        } else if (ch == L'`' && is_go_) {
            scanner_.advance();
            state_.mode = backtick;
            continue_backtick(start);
        } else if (is_word_start(ch)) {
            lex_word();
        } else if (ch == L'"' || ch == L'\'') {
            lex_quote(start, ch);
        } else if (ch == L'`' && is_script_) {
            scanner_.advance();
            state_.mode = template_text;
            continue_template(start);
        } else if (ch == L'/' && is_script_ && !after_value_ && lex_regex()) {
            after_value_ = true;
        } else if (is_rust_ && ch == L'#' && (next == L'[' || (next == L'!' && scanner_.peek(2) == L'['))) {
            scanner_.skip_past(L"]");
            scanner_.emit(start, preprocessor);
        } else if ((is_script_ || is_java_) && ch == L'@' && is_word_start(next)) {
            scanner_.advance();
            scanner_.skip_while(is_word);
            scanner_.emit(start, preprocessor);
        } else {
            lex_punctuation(ch);
        }
    }

    void lex_punctuation(wchar_t ch) noexcept
    {
        scanner_.advance();
        // '<' counts as a value so that the '/' of a JSX closing tag is not a regex.
        after_value_ = ch == L')' || ch == L']' || ch == L'}' || ch == L'<';
        if (!is_script_ || state_.count == 0) {
            return;
        }
        const unsigned shift = (state_.count - 1U) * 8U;
        const std::uint32_t open = (state_.data >> shift) & 0xFFU;
        if (ch == L'{' && open < 0xFFU) {
            state_.data += 1U << shift;
        } else if (ch == L'}') {
            if (open > 0) {
                state_.data -= 1U << shift;
            } else {
                --state_.count;
                state_.mode = template_text;
            }
        }
    }

    void lex_number()
    {
        const std::size_t start = scanner_.position();
        const bool hex = scanner_.peek() == L'0' && (scanner_.peek(1) == L'x' || scanner_.peek(1) == L'X');
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            const wchar_t next = scanner_.peek(1);
            const bool exponent = (!hex && (ch == L'e' || ch == L'E')) || ch == L'p' || ch == L'P';
            if (exponent && (next == L'+' || next == L'-')) {
                scanner_.advance(2);
            } else if (ch == L'.' ? !(is_rust_ && !is_digit(next)) && next != L'.'
                                  : is_word(ch) || (ch == L'\'' && is_word(next) && is_c_family_)) {
                scanner_.advance();
            } else {
                break;
            }
        }
        scanner_.emit(start, number);
    }

    void lex_word()
    {
        const std::size_t start = scanner_.position();
        scanner_.skip_while(is_word);
        const auto word = scanner_.text().substr(start, scanner_.position() - start);
        const wchar_t next = scanner_.peek();

        if (lex_prefixed_string(start, word, next)) {
            return;
        }
        if (is_rust_ && next == L'!' && scanner_.peek(1) != L'=') {
            scanner_.advance();
            scanner_.emit(start, function);
            return;
        }
        after_value_ = true;
        const bool is_member = start > 0 && scanner_.text()[start - 1] == L'.' && !(start > 1 && scanner_.text()[start - 2] == L'.');
        if (const auto kind = find_word(words_, word); kind && !(is_script_ && is_member)) {
            scanner_.emit(start, *kind);
            after_value_ = *kind != keyword || word == L"this" || word == L"super";
        } else if (is_call()) {
            scanner_.emit(start, function);
        } else if (const auto guess = guess_from_case(word)) {
            scanner_.emit(start, *guess);
        }
    }

    [[nodiscard]] bool is_call() const noexcept
    {
        const auto rest = scanner_.rest();
        const auto found = std::ranges::find_if_not(rest, is_space);
        return found != rest.end() && *found == L'(';
    }

    // L"..", u8R"x(..)x", b'..', r#".."# and similar. The prefix is already consumed.
    [[nodiscard]] bool lex_prefixed_string(std::size_t start, std::wstring_view prefix, wchar_t next)
    {
        if (is_script_ || prefix.size() > 3) {
            return false;
        }
        if (is_rust_) {
            const bool raw = prefix == L"r" || prefix == L"br" || prefix == L"cr";
            if (raw && (next == L'"' || next == L'#')) {
                const auto hashes = scanner_.rest().find_first_not_of(L'#');
                if (hashes == std::wstring_view::npos || scanner_.rest()[hashes] != L'"') {
                    return false;  // raw identifier such as r#type
                }
                scanner_.advance(hashes + 1);
                state_ = LexState{.count = static_cast<std::uint16_t>(hashes), .mode = raw_string};
                continue_raw_string(start);
                return true;
            }
            if ((prefix == L"b" && (next == L'"' || next == L'\'')) || (prefix == L"c" && next == L'"')) {
                lex_quote(start, next);
                return true;
            }
            return false;
        }
        if (!is_c_family_ || (next != L'"' && next != L'\'')) {
            return false;
        }
        const bool raw = is_cpp_ && prefix.ends_with(L'R');
        const auto encoding = raw ? prefix.substr(0, prefix.size() - 1) : prefix;
        if (!(encoding == L"L" || encoding == L"u" || encoding == L"U" || encoding == L"u8" ||
              (raw && encoding.empty()))) {
            return false;
        }
        if (!raw || next != L'"') {
            lex_quote(start, next);
            return true;
        }
        constexpr std::size_t max_delimiter = 16;
        const auto length = scanner_.rest().substr(1, max_delimiter + 1).find(L'(');
        if (length == std::wstring_view::npos) {
            lex_quote(start, next);
            return true;
        }
        state_ = LexState{.data = static_cast<std::uint32_t>(scanner_.position() + 1),
                          .count = static_cast<std::uint16_t>(length),
                          .mode = raw_string};
        scanner_.advance(length + 2);
        continue_raw_string(start);
        return true;
    }

    // @"..", $"..", $@".." and """..""". Leaves ordinary strings to lex_quote().
    [[nodiscard]] bool lex_csharp_string()
    {
        const std::size_t start = scanner_.position();
        const auto rest = scanner_.rest();
        const auto open = rest.find_first_not_of(L"$@");
        if (open == std::wstring_view::npos || rest[open] != L'"') {
            // No string starts at the other signs either; a '$' can begin a name.
            const auto at = rest.substr(0, open).rfind(L'@');
            scanner_.advance(at == std::wstring_view::npos ? 0 : at + 1);
            return at != std::wstring_view::npos;
        }
        const auto after = rest.find_first_not_of(L'"', open);
        const std::size_t quotes = (after == std::wstring_view::npos ? rest.size() : after) - open;
        if (rest.substr(0, open).find(L'@') != std::wstring_view::npos) {
            scanner_.advance(open + 1);
            state_.mode = verbatim;
            continue_verbatim(start);
        } else if (quotes >= 3) {
            scanner_.advance(open + quotes);
            state_ = LexState{.count = static_cast<std::uint16_t>(std::min<std::size_t>(quotes, 0xFFFF)),
                              .mode = multi_quote};
            continue_multi_quote(start);
        } else {
            scanner_.advance(open);
            lex_quote(start, L'"');
        }
        return true;
    }

    // C# verbatim string: only "" is special.
    void continue_verbatim(std::size_t start)
    {
        while (scanner_.skip_past(L"\"")) {
            if (scanner_.peek() != L'"') {
                state_ = LexState{};
                break;
            }
            scanner_.advance();
        }
        scanner_.emit(start, string);
    }

    // Ends at `count` quotes in a row; `outer` says if backslashes escape.
    void continue_multi_quote(std::size_t start)
    {
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            if (ch != L'"') {
                scanner_.advance(ch == L'\\' && state_.outer != 0 ? 2 : 1);
                continue;
            }
            const std::size_t quotes = scanner_.position();
            scanner_.skip_while([](wchar_t c) { return c == L'"'; });
            if (scanner_.position() - quotes >= state_.count) {
                state_ = LexState{};
                break;
            }
        }
        scanner_.emit(start, string);
    }

    void continue_backtick(std::size_t start)
    {
        if (scanner_.skip_past(L"`")) {
            state_ = LexState{};
        }
        scanner_.emit(start, string);
    }

    void lex_quote(std::size_t start, wchar_t quote)
    {
        if (is_rust_ && quote == L'\'' && !is_rust_char()) {
            scanner_.advance();  // lifetime
            scanner_.skip_while(is_word);
            scanner_.emit(start, constant);
            return;
        }
        scanner_.advance();
        state_.mode = quoted;
        state_.outer = static_cast<std::uint8_t>(quote);
        continue_quoted(start);
    }

    [[nodiscard]] bool is_rust_char() const noexcept
    {
        return scanner_.peek(1) == L'\\' || scanner_.peek(2) == L'\'' || scanner_.peek(3) == L'\'';
    }

    void continue_quoted(std::size_t start)
    {
        const auto quote = static_cast<wchar_t>(state_.outer);
        if (scanner_.skip_quoted(quote)) {
            state_.mode = code;
            state_.outer = 0;
            after_value_ = true;
        }
        scanner_.emit(start, string);
    }

    // Rust strings span lines; elsewhere a backslash must end the line.
    [[nodiscard]] bool quote_continues() const noexcept
    {
        if (is_rust_ && state_.outer == L'"') {
            return true;
        }
        const std::size_t end = scanner_.end();
        std::size_t count = 0;
        while (count < end && scanner_.text()[end - 1 - count] == L'\\') {
            ++count;
        }
        return count % 2 == 1;
    }

    // While in a comment, `outer` is the nesting depth; count and data keep the template state.
    void continue_comment(std::size_t start)
    {
        while (!scanner_.done()) {
            if (scanner_.looking_at(L"*/")) {
                scanner_.advance(2);
                if (--state_.outer == 0) {
                    state_.mode = code;
                    break;
                }
            } else if (is_rust_ && scanner_.looking_at(L"/*") && state_.outer < 0xFF) {
                scanner_.advance(2);
                ++state_.outer;
            } else {
                scanner_.advance();
            }
        }
        scanner_.emit(start, comment);
    }

    void continue_raw_string(std::size_t start)
    {
        const std::size_t length = state_.count;
        const auto delimiter = is_rust_ ? std::wstring_view{} : scanner_.text().substr(state_.data, length);
        const wchar_t opener = is_rust_ ? L'"' : L')';
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            scanner_.advance();
            if (ch != opener) {
                continue;
            }
            const auto rest = scanner_.rest();
            const bool closed = is_rust_ ? rest.size() >= length && rest.substr(0, length).find_first_not_of(L'#') ==
                                                                       std::wstring_view::npos
                                         : rest.starts_with(delimiter) && scanner_.peek(length) == L'"';
            if (closed) {
                scanner_.advance(is_rust_ ? length : length + 1);
                state_ = LexState{};
                break;
            }
        }
        scanner_.emit(start, string);
    }

    void continue_template(std::size_t start)
    {
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            if (ch == L'$' && scanner_.peek(1) == L'{' && state_.count < max_template_depth) {
                scanner_.emit(start, string);
                scanner_.advance(2);
                const unsigned shift = state_.count * 8U;
                state_.data &= ~(0xFFU << shift);
                ++state_.count;
                state_.mode = code;
                after_value_ = false;
                return;
            }
            scanner_.advance(ch == L'\\' ? 2 : 1);
            if (ch == L'`') {
                state_.mode = code;
                after_value_ = true;
                break;
            }
        }
        scanner_.emit(start, string);
    }

    // Consumes a regular expression literal; leaves the scanner alone if it is a division.
    [[nodiscard]] bool lex_regex()
    {
        if (!scanner_.may_search()) {
            return false;
        }
        const std::size_t start = scanner_.position();
        bool in_class = false;
        scanner_.advance();
        while (!scanner_.done()) {
            const wchar_t ch = scanner_.peek();
            scanner_.advance(ch == L'\\' ? 2 : 1);
            if (ch == L'[') {
                in_class = true;
            } else if (ch == L']') {
                in_class = false;
            } else if (ch == L'/' && !in_class) {
                scanner_.skip_while(is_lower);
                scanner_.emit(start, string);
                return true;
            }
        }
        scanner_.move_to(start);
        scanner_.search_failed();
        return false;
    }

    LineScanner scanner_;
    LexState state_;
    std::span<const Word> words_;
    bool is_rust_;
    bool is_script_;
    bool is_cpp_;
    bool is_c_family_;
    bool is_csharp_;
    bool is_java_;
    bool is_go_;
    bool after_value_ = false;  // a '/' here divides instead of starting a regex
};

}  // namespace

LexState lex_clike(Language language, std::wstring_view text, LineRange line, LexState state,
                   std::vector<Token>& tokens)
{
    return CLikeLexer{language, LineScanner{text, line, tokens}, state}.run();
}

}  // namespace previewer::detail
