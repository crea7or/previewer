#include "highlight/outline.h"

#include "highlight/lexer.h"

#include <algorithm>
#include <array>
#include <optional>

namespace previewer {
namespace {

using Words = std::wstring_view;  // separated and surrounded by spaces

constexpr std::size_t max_text = std::size_t{8} << 20U;
constexpr std::size_t max_symbols = 10'000;
constexpr std::size_t max_nesting = 5'000;
constexpr std::size_t max_title = 120;

[[nodiscard]] constexpr bool is_space(wchar_t ch) noexcept { return ch == L' ' || ch == L'\t' || ch == L'\n'; }
[[nodiscard]] constexpr bool is_digit(wchar_t ch) noexcept { return ch >= L'0' && ch <= L'9'; }
[[nodiscard]] constexpr bool is_word(wchar_t ch) noexcept
{
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') || is_digit(ch) || ch == L'_' || ch == L'$' ||
           ch >= 0x80;
}

[[nodiscard]] bool is_one_of(std::wstring_view word, Words words) noexcept
{
    for (auto place = words.find(word); !word.empty() && place != Words::npos; place = words.find(word, place + 1)) {
        if (words[place - 1] == L' ' && words[place + word.size()] == L' ') {
            return true;
        }
    }
    return false;
}

[[nodiscard]] std::wstring_view trimmed(std::wstring_view text) noexcept
{
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

// On one line, with single spaces.
[[nodiscard]] std::wstring to_title(std::wstring_view text)
{
    std::wstring title;
    for (const wchar_t ch : trimmed(text)) {
        if (title.size() >= max_title) {
            break;
        }
        if (!is_space(ch)) {
            title += ch;
        } else if (!title.empty() && title.back() != L' ') {
            title += L' ';
        }
    }
    return title;
}

// The text with blanks in place of comments, strings and preprocessor lines, so that offsets stay the same.
[[nodiscard]] std::wstring code_of(Language language, std::wstring_view text)
{
    const bool has_directives = language == Language::c || language == Language::cpp || language == Language::csharp;
    std::wstring code{text};
    std::vector<Token> tokens;
    LexState state;
    bool in_directive = false;
    for (std::size_t begin = 0; begin < text.size();) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        tokens.clear();
        state = lex_line(language, text, LineRange{begin, end}, state, tokens);
        const auto blank = [&code](std::size_t from, std::size_t to) {
            std::fill(code.begin() + static_cast<std::ptrdiff_t>(from), code.begin() + static_cast<std::ptrdiff_t>(to),
                      L' ');
        };
        const auto line = trimmed(text.substr(begin, end - begin));
        if (has_directives && (in_directive || line.starts_with(L'#'))) {
            in_directive = line.ends_with(L'\\');
            blank(begin, end);
        }
        for (const Token& token : tokens) {
            if (token.kind == TokenKind::comment || token.kind == TokenKind::string) {
                blank(token.start, std::size_t{token.start} + token.length);
            }
        }
        begin = end + 1;
    }
    return code;
}

// How a language with braces writes its definitions.
struct Grammar {
    Words containers;        // class and the like
    Words functions;         // the keyword before a function's name
    Words transparent;       // blocks whose content counts as being outside of them
    bool plain_functions;    // functions without a keyword: name(...) {
    bool declarations;       // also name(...); without a body
    bool lines_end;          // a line break ends a statement
};

[[nodiscard]] std::optional<Grammar> grammar_of(Language language) noexcept
{
    switch (language) {
    case Language::c: return Grammar{L" struct union enum ", L" ", L" extern ", true, true, false};
    case Language::cpp: return Grammar{L" class struct union enum ", L" ", L" namespace extern ", true, true, false};
    case Language::csharp:
        return Grammar{L" class struct interface enum record ", L" ", L" namespace ", true, true, false};
    case Language::java: return Grammar{L" class interface enum record ", L" ", L" ", true, true, false};
    case Language::rust: return Grammar{L" struct enum union trait impl mod ", L" fn ", L" extern ", false, true, false};
    case Language::go: return Grammar{L" type ", L" func ", L" ", false, false, true};
    case Language::javascript:
    case Language::typescript:
        return Grammar{L" class interface enum ", L" function ", L" namespace module ", true, false, false};
    default: return std::nullopt;
    }
}

class BraceScanner {
public:
    BraceScanner(Language language, const Grammar& grammar, std::wstring_view code) noexcept
        : language_{language}, grammar_{grammar}, code_{code}
    {
    }

    [[nodiscard]] std::vector<Symbol> run()
    {
        while (position_ < code_.size() && symbols_.size() < max_symbols && scopes_.size() < max_nesting) {
            const wchar_t ch = code_[position_];
            if (is_word(ch)) {
                read_word();
                continue;
            }
            if (statement_.nesting == 0) {
                read_symbol(ch);
            } else if (ch == L'{') {
                open_brace();
            } else if (ch == L'}') {
                close_brace();
            } else if (ch == L'(' || ch == L'[') {
                ++statement_.nesting;
            } else if (ch == L')' || ch == L']') {
                --statement_.nesting;
            }
            ++position_;
        }
        if (position_ >= code_.size() && statement_.nesting == 0 && (is_script() || grammar_.lines_end)) {
            end_statement();  // the last line may have no line break
        }
        return std::move(symbols_);
    }

private:
    // What is known about the statement that is being read.
    struct Statement {
        std::size_t start = 0;
        std::uint32_t nesting = 0;  // open ( and [
        std::uint32_t words = 0;
        std::wstring_view container;  // the keyword
        std::wstring_view container_name;
        std::wstring_view function;
        std::wstring_view assigned_name;
        std::wstring_view last_word;
        bool name_done = false;      // of the container
        bool is_transparent = false;
        bool wants_function = false;  // after a function keyword
        bool is_assigned = false;
        bool has_colon = false;  // after a function: what follows starts its members
        bool has_arrow = false;
        bool is_declaration = false;  // words before the function's name
    };
    struct Scope {
        enum class Kind { transparent, container, body };
        Kind kind = Kind::body;
        std::wstring_view name;
        std::optional<Statement> interrupted;  // goes on after the closing brace
    };

    [[nodiscard]] bool is_script() const noexcept
    {
        return language_ == Language::javascript || language_ == Language::typescript;
    }
    [[nodiscard]] bool is_c() const noexcept { return language_ == Language::c || language_ == Language::cpp; }

    [[nodiscard]] bool in_body() const noexcept
    {
        return !scopes_.empty() && scopes_.back().kind == Scope::Kind::body;
    }

    void next_statement() noexcept { statement_ = Statement{.start = position_ + 1}; }

    // The last visible character before a position. Positions only grow, so each character is looked at once.
    [[nodiscard]] wchar_t previous_character(std::size_t position) noexcept
    {
        for (std::size_t i = position; i > visible_checked_; --i) {
            if (!is_space(code_[i - 1])) {
                last_visible_ = code_[i - 1];
                break;
            }
        }
        visible_checked_ = position;
        return last_visible_;
    }

    void read_word()
    {
        const std::size_t start = position_;
        const auto is_scope = [this] {
            return is_c() && code_.substr(position_, 2) == L"::" && position_ + 2 < code_.size() &&
                   (is_word(code_[position_ + 2]) || code_[position_ + 2] == L'~');
        };
        while (position_ < code_.size() && (is_word(code_[position_]) || is_scope())) {
            position_ += is_word(code_[position_]) ? 1U : 3U;
        }
        const auto word = code_.substr(start, position_ - start);
        if (statement_.nesting > 0 || in_body()) {
            return;
        }
        if (is_script() && is_one_of(word, L" const let var function class export import interface enum type async ") &&
            starts_line(start)) {
            end_statement();
            statement_ = Statement{.start = start};  // scripts often have no semicolons
        }
        note_word(word);
        statement_.last_word = word;
        ++statement_.words;
    }

    [[nodiscard]] bool starts_line(std::size_t position) const noexcept
    {
        while (position > 0 && (code_[position - 1] == L' ' || code_[position - 1] == L'\t')) {
            --position;
        }
        return position == 0 || code_[position - 1] == L'\n';
    }

    void note_word(std::wstring_view word)
    {
        Statement& now = statement_;
        if (is_one_of(now.last_word, L" const let var ") && is_script()) {
            now.assigned_name = word;
        }
        if (language_ == Language::cpp && word == L"template") {
            skip_template_parameters();
            return;
        }
        if (is_one_of(word, grammar_.transparent)) {
            now.is_transparent = true;
        }
        if (now.is_assigned && !is_script()) {
            return;
        }
        if (is_one_of(word, grammar_.functions)) {
            now.wants_function = true;
            now.name_done = true;
        } else if (now.wants_function) {
            now.function = word;
            now.is_declaration = true;
            now.wants_function = false;
        } else if (now.container.empty()) {
            if (is_one_of(word, grammar_.containers) && now.function.empty()) {
                now.container = word;
            }
        } else if (is_one_of(word, L" extends implements where permits is ")) {
            now.name_done = true;
        } else if (!now.name_done && !is_one_of(word, L" class struct final sealed alignas __declspec __attribute__ ")) {
            now.container_name = word;
            now.name_done = language_ == Language::go;  // its type follows
        }
    }

    // template <class T> would look like a class.
    void skip_template_parameters() noexcept
    {
        if (wasted_ > 16 * code_.size()) {
            return;  // a file made of templates that do not end
        }
        std::size_t position = position_;
        while (position < code_.size() && is_space(code_[position])) {
            ++position;
        }
        if (position >= code_.size() || code_[position] != L'<') {
            return;
        }
        std::size_t depth = 0;
        for (; position < code_.size() && code_[position] != L';' && code_[position] != L'{'; ++position) {
            if (code_[position] == L'<') {
                ++depth;
            } else if (code_[position] == L'>' && --depth == 0) {
                position_ = position + 1;
                return;
            }
        }
        wasted_ += position - position_;
    }

    // Outside of parentheses.
    void read_symbol(wchar_t ch)
    {
        Statement& now = statement_;
        const wchar_t next = position_ + 1 < code_.size() ? code_[position_ + 1] : L'\0';
        switch (ch) {
        case L'(':
            note_parenthesis();
            [[fallthrough]];
        case L'[': ++now.nesting; break;
        case L'{': open_brace(); break;
        case L'}': close_brace(); break;
        case L';': end_statement(); break;
        case L'<': now.name_done = now.name_done || !now.container_name.empty(); break;
        case L':':
            if (next == L':') {
                ++position_;
                break;
            }
            if (is_script()) {
                now.assigned_name = now.assigned_name.empty() ? now.last_word : now.assigned_name;
            } else if (now.container.empty() && now.function.empty() && !now.is_assigned) {
                next_statement();  // a label, or "public:"
            }
            now.name_done = !now.container.empty();
            now.has_colon = !now.function.empty();
            break;
        case L'=':
            if (next == L'>') {
                now.has_arrow = true;
                ++position_;
            } else if (next == L'=') {
                ++position_;
            } else if (!now.last_word.ends_with(L"operator") && !now.is_assigned) {
                now.is_assigned = true;
                if (now.assigned_name.empty()) {
                    now.assigned_name = now.last_word;
                }
            }
            break;
        case L'\n':
            if (ends_with_line()) {
                end_statement();
            }
            break;
        default: break;
        }
    }

    [[nodiscard]] bool ends_with_line() noexcept
    {
        if (grammar_.lines_end) {
            return true;
        }
        // Members of a class in a script, where semicolons are optional.
        const bool in_class = !scopes_.empty() && scopes_.back().kind == Scope::Kind::container;
        return is_script() && in_class && statement_.is_assigned &&
               std::wstring_view{L"=,.+-*/&|?:<>"}.find(previous_character(position_)) == std::wstring_view::npos;
    }

    // The word before a parenthesis may name a function.
    void note_parenthesis()
    {
        Statement& now = statement_;
        if (in_body()) {
            return;
        }
        now.name_done = now.name_done || !now.container_name.empty();
        if (now.wants_function) {
            if (is_script()) {  // function (...) without a name; Go has the receiver here
                now.function = now.assigned_name;
                now.wants_function = false;
            }
            return;
        }
        constexpr Words not_functions =
            L" if for while switch catch return sizeof alignas alignof decltype noexcept throw requires static_assert "
            L"__declspec __attribute__ typeof using lock foreach fixed when assert synchronized try new await delete "
            L"explicit constexpr defined base this super else ";
        if (!grammar_.plain_functions || now.is_assigned || now.has_colon || now.has_arrow) {
            return;
        }
        const std::wstring_view name = name_before(position_);
        const auto last_part = name.substr(name.rfind(L':') + 1);  // npos + 1 is 0
        if (is_one_of(last_part, L" if for while switch catch ")) {
            now.function = {};  // the statement before it had no semicolon
            return;
        }
        if (name.empty() || is_digit(name.front()) || is_one_of(last_part, not_functions)) {
            return;
        }
        now.function = name;
        skip_leading_spaces();
        now.is_declaration = static_cast<std::size_t>(name.data() - code_.data()) > now.start;
    }

    void skip_leading_spaces() noexcept
    {
        while (statement_.start < code_.size() && is_space(code_[statement_.start])) {
            ++statement_.start;
        }
    }

    [[nodiscard]] std::wstring_view name_before(std::size_t end) const noexcept
    {
        const auto skip_spaces = [this, &end] {
            while (end > 0 && is_space(code_[end - 1])) {
                --end;
            }
        };
        skip_spaces();
        if (end > 0 && code_[end - 1] == L'>' && !is_c()) {
            skip_type_arguments(end);
            skip_spaces();
        }
        std::size_t start = end;
        if (language_ == Language::cpp && start > 0 && !is_word(code_[start - 1])) {
            // operator==(
            constexpr std::wstring_view keyword = L"operator";
            std::size_t symbol = start;
            while (symbol > 0 && start - symbol < 4 && !is_word(code_[symbol - 1])) {
                --symbol;
            }
            if (symbol < keyword.size() || code_.substr(symbol - keyword.size(), keyword.size()) != keyword) {
                return {};
            }
            start = symbol;
        }
        const auto is_part = [this](std::size_t index) {
            return is_word(code_[index]) || (is_c() && (code_[index] == L'~' || code_[index] == L':'));
        };
        while (start > 0 && is_part(start - 1)) {
            --start;
        }
        while (start < end && code_[start] == L':') {
            ++start;
        }
        return code_.substr(start, end - start);
    }

    // Goes back from > to before the matching <.
    void skip_type_arguments(std::size_t& end) const noexcept
    {
        constexpr std::size_t longest = 200;
        std::size_t depth = 0;
        for (std::size_t i = end; i > 0 && end - i < longest; --i) {
            if (code_[i - 1] == L'>') {
                ++depth;
            } else if (code_[i - 1] == L'<' && --depth == 0) {
                end = i - 1;
                return;
            }
        }
    }

    void add(std::wstring title, std::size_t position)
    {
        const auto level = std::ranges::count(scopes_, Scope::Kind::container, &Scope::kind);
        symbols_.push_back(Symbol{std::move(title), static_cast<int>(level), position});
    }

    void add_function()
    {
        const auto name = statement_.function;
        add(to_title(name), static_cast<std::size_t>(name.data() - code_.data()));
    }

    void add_container(std::size_t end)
    {
        const Statement& now = statement_;
        const auto start = static_cast<std::size_t>(now.container.data() - code_.data());
        if (now.container == L"impl") {
            const auto header = code_.substr(start, std::min(end - start, max_title * 2));
            add(to_title(header.substr(0, header.find(L" where "))), start);
        } else {
            const std::wstring prefix = now.container == L"type" ? L"" : std::wstring{now.container} + L' ';
            add(prefix + to_title(now.container_name), start);
        }
    }

    void open_brace()
    {
        Statement& now = statement_;
        Scope scope;
        if (in_body()) {
            scope.interrupted = now.nesting > 0 ? std::optional{now} : std::nullopt;
        } else if (now.nesting > 0) {
            scope.interrupted = now;
        } else if (is_script() && !now.function.empty()) {
            add_function();
        } else if (is_script() && now.has_arrow && !now.assigned_name.empty()) {
            now.function = now.assigned_name;
            add_function();
        } else if (now.is_assigned) {
            scope.interrupted = now;
        } else if (now.has_colon && is_member_initializer()) {
            scope.interrupted = now;
        } else if (!now.function.empty() && (is_c() || now.container.empty())) {
            add_function();
        } else if (is_named_container()) {
            add_container(position_);
            scope.kind = Scope::Kind::container;
            scope.name = now.container_name;
        } else if (now.is_transparent) {
            scope.kind = Scope::Kind::transparent;
        }
        scopes_.push_back(scope);
        next_statement();
    }

    [[nodiscard]] bool is_named_container() const noexcept
    {
        return !statement_.container.empty() && (!statement_.container_name.empty() || statement_.container == L"impl");
    }

    // Foo::Foo() : a_{1}, b_{2} { }  Only the last brace starts the body.
    [[nodiscard]] bool is_member_initializer() noexcept
    {
        const wchar_t previous = previous_character(position_);
        return language_ == Language::cpp && (is_word(previous) || previous == L'>');
    }

    void close_brace()
    {
        if (scopes_.empty()) {
            next_statement();
            return;
        }
        const auto interrupted = scopes_.back().interrupted;
        scopes_.pop_back();
        if (interrupted) {
            statement_ = *interrupted;
        } else {
            next_statement();
        }
    }

    void end_statement()
    {
        const Statement& now = statement_;
        if (in_body()) {
            next_statement();
            return;
        }
        if (grammar_.declarations && !now.function.empty()) {
            // Without a type before the name it is a call, or a constructor.
            const bool is_constructor = !scopes_.empty() && !scopes_.back().name.empty() &&
                                        now.function.ends_with(scopes_.back().name);
            if ((now.is_declaration || is_constructor) && !is_one_of(first_word(), L" return using typedef friend else ")) {
                add_function();
            }
        } else if (is_script() && now.has_arrow && !now.assigned_name.empty()) {
            const auto name = now.assigned_name;
            add(to_title(name), static_cast<std::size_t>(name.data() - code_.data()));
        } else if (is_named_container() && (language_ == Language::rust || language_ == Language::go)) {
            add_container(position_);
        }
        next_statement();
    }

    [[nodiscard]] std::wstring_view first_word() noexcept
    {
        skip_leading_spaces();
        const std::size_t start = statement_.start;
        std::size_t end = start;
        while (end < code_.size() && is_word(code_[end])) {
            ++end;
        }
        return code_.substr(start, end - start);
    }

    Language language_;
    Grammar grammar_;
    std::wstring_view code_;
    std::size_t position_ = 0;
    std::size_t visible_checked_ = 0;  // see previous_character()
    wchar_t last_visible_ = L'\0';
    std::size_t wasted_ = 0;  // characters read in vain
    Statement statement_;
    std::vector<Scope> scopes_;
    std::vector<Symbol> symbols_;
};

// --- languages that define one thing per line ------------------------------

// Reads one line from left to right.
class LineReader {
public:
    explicit LineReader(std::wstring_view line) noexcept : rest_{line} { skip_spaces(); }

    [[nodiscard]] std::wstring_view word(std::wstring_view more = {}) noexcept
    {
        std::size_t length = 0;
        while (length < rest_.size() && (is_word(rest_[length]) || more.find(rest_[length]) != std::wstring_view::npos)) {
            ++length;
        }
        const auto word = rest_.substr(0, length);
        rest_.remove_prefix(length);
        skip_spaces();
        return word;
    }
    [[nodiscard]] bool accept(wchar_t ch) noexcept
    {
        if (!rest_.starts_with(ch)) {
            return false;
        }
        rest_.remove_prefix(1);
        skip_spaces();
        return true;
    }
    [[nodiscard]] std::wstring_view rest() const noexcept { return rest_; }

private:
    void skip_spaces() noexcept
    {
        while (!rest_.empty() && is_space(rest_.front())) {
            rest_.remove_prefix(1);
        }
    }

    std::wstring_view rest_;
};

[[nodiscard]] std::wstring to_lower(std::wstring_view text)
{
    std::wstring lower{text};
    std::ranges::transform(lower, lower.begin(), [](wchar_t ch) {
        return ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;
    });
    return lower;
}

using LineRule = std::optional<Symbol> (*)(std::wstring_view line);

[[nodiscard]] std::optional<Symbol> make_symbol(std::wstring_view title, int level = 0)
{
    return trimmed(title).empty() ? std::nullopt : std::optional{Symbol{.title = to_title(title), .level = level}};
}

[[nodiscard]] std::optional<Symbol> python_symbol(std::wstring_view line)
{
    LineReader reader{line};
    auto word = reader.word();
    if (word == L"async") {
        word = reader.word();
    }
    if (word != L"def" && word != L"class") {
        return std::nullopt;
    }
    // The caller turns the indentation into a level.
    int indent = 0;
    for (const wchar_t ch : line) {
        if (!is_space(ch)) {
            break;
        }
        indent += ch == L'\t' ? 8 : 1;
    }
    const auto name = reader.word();
    return name.empty() ? std::nullopt
                        : make_symbol(word == L"class" ? L"class " + std::wstring{name} : std::wstring{name}, indent);
}

[[nodiscard]] std::optional<Symbol> shell_symbol(std::wstring_view line)
{
    LineReader reader{line};
    auto name = reader.word(L"-.:");
    if (name == L"function") {
        return make_symbol(reader.word(L"-.:"));
    }
    return !name.empty() && reader.accept(L'(') && reader.accept(L')') ? make_symbol(name) : std::nullopt;
}

[[nodiscard]] std::optional<Symbol> powershell_symbol(std::wstring_view line)
{
    LineReader reader{line};
    const std::wstring word = to_lower(reader.word());
    if (word == L"class" || word == L"enum") {
        const auto name = reader.word();
        return name.empty() ? std::nullopt : make_symbol(word + L' ' + std::wstring{name});
    }
    return word == L"function" || word == L"filter" ? make_symbol(reader.word(L"-:")) : std::nullopt;
}

[[nodiscard]] std::optional<Symbol> batch_symbol(std::wstring_view line)
{
    LineReader reader{line};
    return reader.accept(L':') && !reader.rest().starts_with(L':') ? make_symbol(reader.word(L"-.")) : std::nullopt;
}

[[nodiscard]] std::optional<Symbol> cmake_symbol(std::wstring_view line)
{
    LineReader reader{line};
    const std::wstring command = to_lower(reader.word());
    if (!is_one_of(command, L" function macro add_executable add_library add_custom_target ") || !reader.accept(L'(')) {
        return std::nullopt;
    }
    const auto name = reader.word(L"-.:{}");
    return name.empty() ? std::nullopt : make_symbol(command + L' ' + std::wstring{name});
}

[[nodiscard]] std::optional<Symbol> sql_symbol(std::wstring_view line)
{
    LineReader reader{line};
    if (to_lower(reader.word()) != L"create") {
        return std::nullopt;
    }
    std::wstring kind;
    for (int i = 0; i < 8; ++i) {
        const auto word = reader.word(L".[]`\"");
        const std::wstring lower = to_lower(word);
        if (word.empty()) {
            return std::nullopt;
        }
        if (is_one_of(lower, L" table view function procedure proc index trigger type schema sequence database ")) {
            kind = lower;
        } else if (!kind.empty() && !is_one_of(lower, L" if not exists concurrently ")) {
            return make_symbol(kind + L' ' + std::wstring{word});
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<Symbol> ini_symbol(std::wstring_view line)
{
    const auto text = trimmed(line);
    if (!text.starts_with(L'[')) {
        return std::nullopt;
    }
    const auto end = text.find(L']');
    if (end == std::wstring_view::npos) {
        return std::nullopt;
    }
    const bool is_list = text.starts_with(L"[[");  // of tables, in TOML
    return make_symbol(text.substr(is_list ? 2 : 1, end - (is_list ? 2 : 1)));
}

[[nodiscard]] std::optional<Symbol> yaml_symbol(std::wstring_view line)
{
    if (line.empty() || is_space(line.front()) || line.front() == L'-' || line.front() == L'#') {
        return std::nullopt;
    }
    const auto colon = line.find(L':');
    const bool is_key = colon != std::wstring_view::npos && (colon + 1 == line.size() || is_space(line[colon + 1]));
    return is_key ? make_symbol(line.substr(0, colon)) : std::nullopt;
}

struct LineLanguage {
    LineRule rule;
    bool keep_strings;  // names may be coloured as strings
};

[[nodiscard]] std::optional<LineLanguage> line_language(Language language) noexcept
{
    switch (language) {
    case Language::python: return LineLanguage{&python_symbol, false};
    case Language::shell: return LineLanguage{&shell_symbol, false};
    case Language::powershell: return LineLanguage{&powershell_symbol, false};
    case Language::batch: return LineLanguage{&batch_symbol, true};
    case Language::cmake: return LineLanguage{&cmake_symbol, false};
    case Language::sql: return LineLanguage{&sql_symbol, true};
    case Language::toml:
    case Language::ini: return LineLanguage{&ini_symbol, true};
    case Language::yaml: return LineLanguage{&yaml_symbol, true};
    default: return std::nullopt;
    }
}

// Turns indentation into levels.
class IndentLevels {
public:
    [[nodiscard]] int level_of(int indent)
    {
        while (!open_.empty() && open_.back() >= indent) {
            open_.pop_back();
        }
        open_.push_back(indent);
        return static_cast<int>(open_.size()) - 1;
    }

private:
    std::vector<int> open_;
};

[[nodiscard]] std::vector<Symbol> scan_lines(const LineLanguage& how, Language language, std::wstring_view text)
{
    std::vector<Symbol> symbols;
    std::vector<Token> tokens;
    LexState state;
    IndentLevels levels;
    for (std::size_t begin = 0; begin < text.size() && symbols.size() < max_symbols;) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        const auto line = text.substr(begin, end - begin);
        tokens.clear();
        const bool continues = state != LexState{};
        state = lex_line(language, text, LineRange{begin, end}, state, tokens);
        const std::size_t first = begin + static_cast<std::size_t>(std::ranges::find_if_not(line, is_space) - line.begin());
        // Lines inside a longer string or comment start with it.
        const bool hidden = !tokens.empty() && tokens.front().start <= first &&
                            (tokens.front().kind == TokenKind::comment ||
                             (tokens.front().kind == TokenKind::string && (continues || !how.keep_strings)));
        // An array of TOML can have lines that look like the header of a table.
        const bool is_array = language == Language::toml && (tokens.empty() || tokens.front().start != first ||
                                                             tokens.front().kind != TokenKind::type);
        if (!hidden && !is_array) {
            if (auto symbol = how.rule(line)) {
                symbol->position = begin;
                symbol->level = language == Language::python ? levels.level_of(symbol->level) : symbol->level;
                symbols.push_back(std::move(*symbol));
            }
        }
        begin = end + 1;
    }
    return symbols;
}

[[nodiscard]] std::vector<Symbol> scan_markdown(std::wstring_view text)
{
    std::vector<Symbol> symbols;
    std::vector<Token> tokens;
    LexState state;
    for (std::size_t begin = 0; begin < text.size() && symbols.size() < max_symbols;) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        tokens.clear();
        state = lex_line(Language::markdown, text, LineRange{begin, end}, state, tokens);
        const auto whole_line = text.substr(begin, end - begin);
        const auto line = trimmed(whole_line);
        // The lexer knows what is in code and comments. More than three spaces also mean code.
        const bool is_heading = !tokens.empty() && tokens.front().kind == TokenKind::type && line.starts_with(L'#') &&
                                whole_line.find_first_not_of(L' ') <= 3 &&
                                tokens.front().start == begin + whole_line.find(L'#');
        if (is_heading) {
            const std::size_t level = std::min(line.find_first_not_of(L'#'), line.size());
            auto title = trimmed(line.substr(level));
            // Marks at the end belong to the heading only after a space: "# C#".
            const std::size_t last = title.find_last_not_of(L'#');
            if (last == std::wstring_view::npos || is_space(title[last])) {
                title = title.substr(0, last + 1);  // npos + 1 is 0
            }
            if (auto symbol = make_symbol(title, static_cast<int>(level) - 1)) {
                symbol->position = begin;
                symbols.push_back(std::move(*symbol));
            }
        }
        begin = end + 1;
    }
    return symbols;
}

// The names in the outermost object.
[[nodiscard]] std::vector<Symbol> scan_json(std::wstring_view text)
{
    std::vector<Symbol> symbols;
    std::vector<Token> tokens;
    LexState state;
    std::size_t depth = 0;
    const auto count_brackets = [&](std::size_t from, std::size_t to) {
        for (const wchar_t ch : text.substr(from, to - from)) {
            if (ch == L'{' || ch == L'[') {
                ++depth;
            } else if (ch == L'}' || ch == L']') {
                depth -= depth > 0 ? 1U : 0U;
            }
        }
    };
    const auto is_name = [&text](const Token& token) {
        if (token.kind != TokenKind::string && token.kind != TokenKind::attribute) {
            return false;
        }
        std::size_t next = std::size_t{token.start} + token.length;
        while (next < text.size() && is_space(text[next])) {
            ++next;  // the colon can be on another line
        }
        return next < text.size() && text[next] == L':';
    };
    for (std::size_t begin = 0; begin < text.size() && symbols.size() < max_symbols;) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        tokens.clear();
        state = lex_line(Language::json, text, LineRange{begin, end}, state, tokens);
        std::size_t position = begin;
        for (const Token& token : tokens) {
            count_brackets(position, token.start);
            position = std::size_t{token.start} + token.length;
            if (depth != 1 || symbols.size() >= max_symbols || !is_name(token)) {
                continue;
            }
            auto name = text.substr(token.start, token.length);
            if (name.size() >= 2 && (name.front() == L'"' || name.front() == L'\'')) {
                name = name.substr(1, name.size() - 2);
            }
            if (auto symbol = make_symbol(name)) {
                symbol->position = token.start;
                symbols.push_back(std::move(*symbol));
            }
        }
        count_brackets(position, end);
        begin = end + 1;
    }
    return symbols;
}

}  // namespace

bool has_symbols(Language language) noexcept
{
    return grammar_of(language) || line_language(language) || language == Language::markdown ||
           language == Language::json;
}

std::vector<Symbol> find_symbols(Language language, std::wstring_view text)
{
    text = text.substr(0, max_text);
    if (const auto grammar = grammar_of(language)) {
        const std::wstring code = code_of(language, text);
        return BraceScanner{language, *grammar, code}.run();
    }
    if (const auto lines = line_language(language)) {
        return scan_lines(*lines, language, text);
    }
    switch (language) {
    case Language::markdown: return scan_markdown(text);
    case Language::json: return scan_json(text);
    default: return {};
    }
}

}  // namespace previewer
