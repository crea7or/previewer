// Unit and robustness tests. No framework: CHECK records a failure and goes on.

#include "core/error.h"
#include "core/file_type.h"
#include "core/text_decode.h"
#include "highlight/lexer.h"
#include "shell/registration.h"
#include "views/markdown_document.h"
#include "views/svg_guard.h"
#include "views/views.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace previewer;
using namespace std::string_literals;

int failures = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            ++failures;                                                         \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                       \
    } while (false)

[[nodiscard]] std::vector<std::byte> bytes_of(std::string_view text)
{
    std::vector<std::byte> bytes(text.size());
    std::ranges::transform(text, bytes.begin(), [](char ch) { return static_cast<std::byte>(ch); });
    return bytes;
}

// Lexes a whole text and checks what every lexer promises.
[[nodiscard]] std::vector<Token> lex(Language language, std::wstring_view text)
{
    std::vector<Token> all;
    LexState state;
    for (std::size_t begin = 0; begin <= text.size();) {
        const std::size_t end = std::min(text.find(L'\n', begin), text.size());
        std::vector<Token> tokens;
        state = lex_line(language, text, LineRange{begin, end}, state, tokens);
        std::size_t position = begin;
        for (const Token& token : tokens) {
            CHECK(token.length > 0);
            CHECK(token.start >= position);
            position = token.start + token.length;
            CHECK(position <= end);
        }
        all.insert(all.end(), tokens.begin(), tokens.end());
        begin = end + 1;
    }
    return all;
}

// True if `part`, at its first occurrence, is exactly one token of this kind.
[[nodiscard]] bool has(Language language, std::wstring_view text, std::wstring_view part, TokenKind kind)
{
    const auto start = text.find(part);
    return std::ranges::any_of(lex(language, text), [&](const Token& token) {
        return token.start == start && token.length == part.size() && token.kind == kind;
    });
}

void test_decoding()
{
    CHECK(decode_text(bytes_of("a\r\nb\rc\n")) == L"a\nb\nc\n");
    CHECK(decode_text(bytes_of("\xEF\xBB\xBF\xD0\x9F")) == L"\x041F");
    CHECK(decode_text(bytes_of("\xFF\xFEh\0i\0"s)) == L"hi");
    CHECK(decode_text(bytes_of("\xFE\xFF\0h\0i"s)) == L"hi");
    CHECK(decode_text(bytes_of("h\0e\0l\0l\0o\0"s)) == L"hello");
    CHECK(decode_text(bytes_of("ok\xD0")) == L"ok");  // cut in the middle of a character
    CHECK(!decode_text(bytes_of("\x7F""ELF\0\0\0\1\2\0\0\0\0"s)));
    CHECK(decode_text({}) == L"");
}

void test_file_types()
{
    CHECK(find_file_type(L"C:\\x\\README.MD")->kind == DocumentKind::markdown);
    CHECK(find_file_type(L"a.b.tsx")->language == Language::typescript);
    CHECK(!find_file_type(L"C:\\dir.cpp\\file"));
    CHECK(!find_file_type(L"file.xyz"));
    CHECK(language_from_fence(L"C++") == Language::cpp);
    CHECK(language_from_fence(L"rs") == Language::rust);
    CHECK(language_from_fence(L"nonsense") == Language::plain);
    CHECK(language_from_fence(L"") == Language::plain);
}

void test_cpp()
{
    using enum TokenKind;
    constexpr auto cpp = Language::cpp;
    CHECK(has(cpp, L"return 1;", L"return", keyword));
    CHECK(has(cpp, L"#include <map>", L"#include", preprocessor));
    CHECK(has(cpp, L"#include <map>", L"<map>", string));
    CHECK(has(cpp, L"int x = 1'000'000;", L"1'000'000", number));
    CHECK(has(cpp, L"double x = 1.5e-3f;", L"1.5e-3f", number));
    CHECK(has(cpp, L"foo(1)", L"foo", function));
    CHECK(has(cpp, L"a /* x\ny */ b(1)", L"/* x", comment));
    CHECK(has(cpp, L"a /* x\ny */ b(1)", L"y */", comment));
    CHECK(has(cpp, L"a /* x\ny */ b(1)", L"b", function));
    CHECK(has(cpp, L"R\"x(a)\" \n)x\" if", L"R\"x(a)\" ", string));
    CHECK(has(cpp, L"R\"x(a)\" \n)x\" if", L")x\"", string));
    CHECK(has(cpp, L"R\"x(a)\" \n)x\" if", L"if", keyword));
    CHECK(has(cpp, L"L\"a\\\"b\" if", L"L\"a\\\"b\"", string));
    CHECK(has(cpp, L"\"open\nif", L"if", keyword));
    CHECK(has(cpp, L"\"open\\\nif\" x", L"if\"", string));
}

void test_rust()
{
    using enum TokenKind;
    constexpr auto rust = Language::rust;
    CHECK(has(rust, L"/* a /* b */ c */ fn", L"/* a /* b */ c */", comment));
    CHECK(has(rust, L"fn f<'a>(x: &'a str)", L"'a", constant));
    CHECK(has(rust, L"let c = 'x';", L"'x'", string));
    CHECK(has(rust, L"r#\"a\"b\"# fn", L"r#\"a\"b\"#", string));
    CHECK(has(rust, L"println!(\"x\")", L"println!", function));
    CHECK(has(rust, L"0..10", L"0", number));
    CHECK(has(rust, L"#[derive(Debug)] struct", L"#[derive(Debug)]", preprocessor));
    CHECK(has(rust, L"\"a\n\nb\" fn", L"b\"", string));
    CHECK(has(rust, L"\"a\n\nb\" fn", L"fn", keyword));
}

void test_scripts()
{
    using enum TokenKind;
    constexpr auto js = Language::javascript;
    CHECK(has(js, L"x = /a[/]b/gi.test(y)", L"/a[/]b/gi", string));
    CHECK(has(js, L"x = a / b / if", L"if", keyword));
    CHECK(has(js, L"`a${ {b:1} }c` if", L"}c`", string) == false);
    CHECK(has(js, L"`a${ {b:1} }c` if", L"c`", string));
    CHECK(has(js, L"`a${ {b:1} }c` if", L"if", keyword));
    CHECK(has(js, L"`a\n${`in${1}`}\nb` if", L"if", keyword));
    CHECK(has(js, L"`a${/* { */ 1}b` if", L"if", keyword));
    CHECK(has(js, L"`a${\"}\"}b` if", L"if", keyword));
    CHECK(has(js, L"map.get(x)", L"get", function));
    CHECK(has(js, L"<b>x</b> if (y / 2)", L"if", keyword));
    CHECK(has(Language::typescript, L"interface A {}", L"interface", keyword));
    CHECK(has(Language::typescript, L"@Component class", L"@Component", preprocessor));
}

void test_css()
{
    using enum TokenKind;
    constexpr auto css = Language::css;
    CHECK(has(css, L".box:hover { color: red; }", L".box", type));
    CHECK(has(css, L".box:hover { color: red; }", L"color", attribute));
    CHECK(has(css, L".box:hover { color: red; }", L"red", constant));
    CHECK(has(css, L"a { color:\n#fff; margin: -1.5em }", L"#fff", number));
    CHECK(has(css, L"a { color:\n#fff; margin: -1.5em }", L"-1.5em", number));
    CHECK(has(css, L"@media print {\na:hover { b: c }}", L"a", tag) == false);  // "a" first occurs in @media
    CHECK(has(css, L"@media print {\nli:hover { b: c }}", L"li", tag));
    CHECK(has(css, L"a{b:url(data:x;y)} p{}", L"data:x;y", string));
}

void test_html()
{
    using enum TokenKind;
    constexpr auto html = Language::html;
    CHECK(has(html, L"<p class=\"a\">x &amp; y</p>", L"<p", tag));
    CHECK(has(html, L"<p class=\"a\">x &amp; y</p>", L"class", attribute));
    CHECK(has(html, L"<p class=\"a\">x &amp; y</p>", L"\"a\"", string));
    CHECK(has(html, L"<p class=\"a\">x &amp; y</p>", L"&amp;", constant));
    CHECK(has(html, L"<script>\nlet a = `x\n`;\n</script>\n<b>", L"let", keyword));
    CHECK(has(html, L"<script>\nlet a = `x\n`;\n</script>\n<b>", L"</script", tag));
    CHECK(has(html, L"<script>\nlet a = `x\n`;\n</script>\n<b>", L"<b", tag));
    CHECK(has(html, L"<script>/* x\ny */ if</SCRIPT>", L"if", keyword));
    CHECK(has(html, L"<style>a { color: red }</style>", L"color", attribute));
    CHECK(has(html, L"<!-- a\nb --><i>", L"b -->", comment));
}

void test_markdown()
{
    const auto text = [](const Block& block) { return block.cells.at(0).text; };

    auto document = parse_markdown(L"# Hi *there*\n\nA **b** `c` [d](https://e) &amp; &#x41;");
    CHECK(document.blocks.size() == 2);
    CHECK(document.blocks[0].kind == BlockKind::heading && document.blocks[0].level == 1);
    CHECK(text(document.blocks[0]) == L"Hi there");
    CHECK(text(document.blocks[1]) == L"A b c d & A");
    CHECK(document.blocks[1].cells[0].spans.size() == 3);
    CHECK(document.links.at(0) == L"https://e");
    CHECK(document.anchors.at(0).name == L"hi-there");

    document = parse_markdown(L"3. a\n4. b\n   - c\n\n- [x] d\n- [ ] e\n-");
    CHECK(document.blocks.size() == 6);
    CHECK(document.blocks[0].marker.number == 3);
    CHECK(document.blocks[1].marker.number == 4);
    CHECK(document.blocks[2].marker.kind == ListMarker::Kind::bullet);
    CHECK(document.blocks[2].indent > document.blocks[1].indent);
    CHECK(document.blocks[3].marker.kind == ListMarker::Kind::checked);
    CHECK(document.blocks[4].marker.kind == ListMarker::Kind::unchecked);
    CHECK(document.blocks[5].marker.kind == ListMarker::Kind::bullet);

    document = parse_markdown(L"| a | b |\n|---|--:|\n| 1 | 2 |\n");
    CHECK(document.tables.size() == 1);
    CHECK(document.blocks.size() == 2 && document.blocks[0].header && !document.blocks[1].header);
    CHECK(document.blocks[1].cells.at(1).alignment == Alignment::right);

    document = parse_markdown(L"```cpp\nint a;\n\nreturn;\n```");
    CHECK(document.blocks.size() == 1);
    CHECK(text(document.blocks[0]) == L"int a;\n\nreturn;");
    CHECK(document.blocks[0].tokens.size() == 2);

    std::wstring long_code = L"```\n";
    for (int i = 0; i < 200; ++i) {
        long_code += L"x\n";
    }
    document = parse_markdown(long_code + L"```");
    CHECK(document.blocks.size() == 4);
    CHECK(!document.blocks[0].continues && document.blocks[1].continues);

    document = parse_markdown(L"> [!WARNING]\n> careful\n\n> plain\n> > nested");
    CHECK(document.blocks.size() == 4);
    CHECK(text(document.blocks[0]) == L"Warning");
    CHECK(document.blocks[0].quotes.at(0).color == ThemeColor::warning);
    CHECK(document.blocks[3].quotes.size() == 2);

    document = parse_markdown(L"a ![alt](x.png) b\n\n![p](data:image/png;base64,AAAA)");
    CHECK(text(document.blocks.at(0)) == L"a alt b");
    CHECK(document.blocks.size() == 2 && document.blocks[1].kind == BlockKind::image);
    CHECK(document.images.at(0) == L"AAAA");

    document = parse_markdown(L"![p](data:image/png;base64,AAAA) after");
    CHECK(document.blocks.size() == 2 && text(document.blocks[1]) == L"after");

    document = parse_markdown(L"<div>\n<b>bold</b> text\n</div>\n\n<!-- hidden -->\n\nx<br>y");
    CHECK(text(document.blocks.at(0)) == L"bold text");
    CHECK(text(document.blocks.at(1)) == L"x\ny");

    CHECK(parse_markdown(L"").blocks.empty());
    CHECK(parse_markdown(std::wstring(5000, L'>') + L"x").blocks.size() == 1);
}

void test_svg()
{
    CHECK(make_svg_view(L"<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'><rect/></svg>") != nullptr);
    CHECK(make_svg_view(L"not svg") == nullptr);
    CHECK(make_svg_view(L"") == nullptr);
    std::wstring deep = L"<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'>";
    for (int i = 0; i < 100'000; ++i) {
        deep += L"<g>";
    }
    CHECK(make_svg_view(deep) == nullptr);
}

void test_svg_guard()
{
    CHECK(is_svg_safe_to_render("<svg><defs><g id='a'><rect/></g></defs><use href='#a'/><use href='#a'/></svg>"));
    CHECK(is_svg_safe_to_render("<svg><rect fill='url(#missing)'/><a href='https://x/?a=1&amp;b'/></svg>"));
    CHECK(!is_svg_safe_to_render("<svg><g id='a'><use href='#a'/></g></svg>"));
    CHECK(!is_svg_safe_to_render("<svg><g id='a'><use href='#b'/></g><g id='b'><use href='#a'/></g></svg>"));

    // Every level uses the one below ten times.
    const auto nested = [](int levels, const std::string& before, const std::string& after) {
        std::string svg = "<svg><g id='a0'><rect/></g>";
        for (int level = 1; level <= levels; ++level) {
            svg += "<g id='a" + std::to_string(level) + "'>";
            for (int i = 0; i < 10; ++i) {
                svg += before + std::to_string(level - 1) + after;
            }
            svg += "</g>";
        }
        return svg + "</svg>";
    };
    CHECK(is_svg_safe_to_render(nested(3, "<use href='#a", "'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use href='#a", "'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use title='>' xlink:href = \" #a", "\"/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<rect fill='url(#a", ")'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use href='&#35;a", "'/>")));
}

// Registers into a scratch key that stands in for HKEY_CURRENT_USER.
void test_registration()
{
    const std::wstring scratch = L"Software\\PreviewerTest" + std::to_wstring(::GetCurrentProcessId());
    HKEY root = nullptr;
    CHECK(::RegCreateKeyExW(HKEY_CURRENT_USER, scratch.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                            &root, nullptr) == ERROR_SUCCESS);
    if (root == nullptr) {
        return;
    }
    const auto category = [](const std::wstring& extension) {
        return L"Software\\Classes\\" + extension + L"\\ShellEx\\{8895b1c6-b41f-4c1c-a562-0d564250836f}";
    };
    const auto read = [root](const std::wstring& path) {
        std::array<wchar_t, 128> text{};
        DWORD size = sizeof(text);
        ::RegGetValueW(root, path.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text.data(), &size);
        return std::wstring{text.data()};
    };
    const auto exists = [root](const std::wstring& path) {
        HKEY key = nullptr;
        const bool found = ::RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS;
        if (found) {
            ::RegCloseKey(key);
        }
        return found;
    };

    const std::wstring other = L"{11111111-2222-3333-4444-555555555555}";
    ::RegSetKeyValueW(root, category(L".md").c_str(), nullptr, REG_SZ, other.c_str(),
                      static_cast<DWORD>((other.size() + 1) * sizeof(wchar_t)));

    CHECK(::RegOverridePredefKey(HKEY_CURRENT_USER, root) == ERROR_SUCCESS);
    register_handlers(L"C:\\x\\previewer.dll");
    register_handlers(L"C:\\x\\previewer.dll");  // twice: must not take itself for a previous handler
    const std::wstring markdown = read(category(L".md"));
    CHECK(markdown == L"{6619F149-D8D9-4E09-9899-7A28512330A7}");
    CHECK(read(category(L".rs")) == L"{5062ED87-D1C5-4F45-B795-8E567A217584}");
    CHECK(read(L"Software\\Classes\\CLSID\\" + markdown + L"\\InprocServer32") == L"C:\\x\\previewer.dll");
    unregister_handlers();
    ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);

    CHECK(read(category(L".md")) == other);
    CHECK(!exists(L"Software\\Classes\\.rs"));
    CHECK(!exists(L"Software\\Classes\\CLSID\\" + markdown));
    ::RegCloseKey(root);
    ::RegDeleteTreeW(HKEY_CURRENT_USER, scratch.c_str());
}

// Random input built from fragments that matter to the lexers and parsers.
void test_random_input()
{
    constexpr auto fragments = std::to_array<std::wstring_view>({
        L"\"", L"'", L"`", L"${", L"{", L"}", L"/*", L"*/", L"//", L"/", L"\\", L"\n", L"\n\n", L"R\"x(", L")x\"",
        L"r#\"", L"\"#", L"#", L"<", L">", L"<!--", L"-->", L"<script>", L"</script>", L"<style>", L"</style>",
        L"<a b=", L"&amp;", L"&#x110000;", L"(", L")", L"[", L"]", L"](", L"![", L"**", L"_", L"~~", L"|", L"|--|",
        L"- ", L"1. ", L"> ", L"> [!NOTE]\n", L"    ", L"\t", L"```", L"a", L"if", L"0x", L"1.", L"'a", L"@", L":",
        L";", L"url(", L"data:image/png;base64,", L"[^1]", L"[^1]: ", L"\xD83D\xDE00", L"\xD83D", L" ",
    });
    constexpr std::array languages{Language::c,          Language::cpp,  Language::rust, Language::javascript,
                                   Language::typescript, Language::html, Language::css};
    std::mt19937 random{12345};
    for (int round = 0; round < 20'000; ++round) {
        std::wstring text;
        for (auto length = random() % 40; length > 0; --length) {
            text += fragments[random() % fragments.size()];
        }
        static_cast<void>(lex(languages[random() % languages.size()], text));
        for (const Block& block : parse_markdown(text).blocks) {
            for (const RichText& cell : block.cells) {
                for (const TextSpan& span : cell.spans) {
                    CHECK(span.start + span.length <= cell.text.size());
                }
            }
            for (const Token& token : block.tokens) {
                CHECK(token.start + token.length <= block.cells.at(0).text.size());
            }
        }
    }
}

void report_speed()
{
    std::wstring source;
    while (source.size() < 10'000'000) {
        source += L"static const std::vector<int> values = compute(42, \"text\"); // note\n";
    }
    std::vector<Token> tokens;
    LexState state;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t begin = 0; begin < source.size();) {
        const std::size_t end = source.find(L'\n', begin);
        tokens.clear();
        state = lex_line(Language::cpp, source, LineRange{begin, end}, state, tokens);
        begin = end + 1;
    }
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    std::printf("C++ lexer: %.0f million characters per second\n",
                static_cast<double>(source.size()) / time.count() / 1e6);
}

}  // namespace

int main()
{
    test_decoding();
    test_file_types();
    test_cpp();
    test_rust();
    test_scripts();
    test_css();
    test_html();
    test_markdown();
    test_svg();
    test_svg_guard();
    test_registration();
    test_random_input();
    report_speed();
    std::printf(failures == 0 ? "All tests passed\n" : "%d checks failed\n", failures);
    return failures == 0 ? 0 : 1;
}
