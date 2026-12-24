// Unit and robustness tests. No framework: CHECK records a failure and goes on.

#include "core/error.h"
#include "core/preview_window.h"
#include "core/stream_source.h"
#include "core/text_decode.h"
#include "core/text_search.h"
#include "formats/format.h"
#include "formats/open_content.h"
#include "highlight/css_color.h"
#include "highlight/lexer.h"
#include "highlight/outline.h"
#include "shell/registration.h"
#include "shell/thumbnail_provider.h"
#include "views/json_format.h"
#include "views/markdown_document.h"
#include "views/program_file.h"
#include "views/table_document.h"
#include "worker/image_scaler.h"
#include "worker/svg_guard.h"
#include "views/picture_process.h"
#include "views/thumbnail.h"
#include "views/views.h"

#include <shlwapi.h>
#include <wrl/implements.h>

#include <algorithm>
#include <crtdbg.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <thread>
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

// Fails or gives little at a time, as streams of other programs may do.
class DifficultStream final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IStream> {
public:
    DifficultStream(std::string content, bool can_seek) : content_{std::move(content)}, can_seek_{can_seek} {}

    IFACEMETHODIMP Read(void* target, ULONG size, ULONG* received) noexcept override
    {
        const auto part = std::string_view{content_}.substr(std::min(position_, content_.size()), std::min<std::size_t>(size, 1000));
        std::ranges::copy(part, static_cast<char*>(target));
        position_ += part.size();
        *received = static_cast<ULONG>(part.size());
        return S_OK;
    }
    IFACEMETHODIMP Seek(LARGE_INTEGER offset, DWORD, ULARGE_INTEGER*) noexcept override
    {
        position_ = can_seek_ ? static_cast<std::size_t>(offset.QuadPart) : position_;
        return can_seek_ ? S_OK : E_NOTIMPL;
    }
    IFACEMETHODIMP Stat(STATSTG* stat, DWORD) noexcept override
    {
        *stat = STATSTG{};
        stat->cbSize.QuadPart = 5;  // wrong
        return S_OK;
    }
    IFACEMETHODIMP Write(const void*, ULONG, ULONG*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP SetSize(ULARGE_INTEGER) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Commit(DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Revert() noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override { return E_NOTIMPL; }
    IFACEMETHODIMP Clone(IStream**) noexcept override { return E_NOTIMPL; }

private:
    std::string content_;
    std::size_t position_ = 0;
    bool can_seek_;
};

void test_streams()
{
    std::string content(600'000, 'x');
    content += "end";
    for (const bool can_seek : {true, false}) {
        const auto stream = Microsoft::WRL::Make<DifficultStream>(content, can_seek);
        StreamSource file{*stream.Get()};
        const FileContent whole = read_start(file, 1'000'000);
        CHECK(whole.bytes == bytes_of(content) && !whole.truncated);
        const FileContent start = read_start(file, 300'000);
        CHECK(start.bytes.size() == 300'000 && start.truncated);
        CHECK(!read_start(file, content.size()).truncated);
        std::array<std::byte, 8> end{};
        CHECK(file.read(600'000, end) == 3 && end[0] == std::byte{'e'});
        CHECK(file.read(700'000, end) == 0);
        CHECK(file.read(0, end) == 8 && end[7] == std::byte{'x'});
    }
}

void test_file_types()
{
    CHECK(find_file_type(L"C:\\x\\README.MD")->format == &markdown_format);
    CHECK(find_file_type(L"a.b.tsx")->language == Language::typescript);
    CHECK(!find_file_type(L"C:\\dir.cpp\\file"));
    CHECK(!find_file_type(L"file.xyz"));
    CHECK(language_from_fence(L"C++") == Language::cpp);
    CHECK(language_from_fence(L"rs") == Language::rust);
    CHECK(language_from_fence(L"nonsense") == Language::plain);
    CHECK(language_from_fence(L"") == Language::plain);
    CHECK(language_from_fence(L"C#") == Language::csharp);
    CHECK(language_from_fence(L"yml") == Language::yaml);
    CHECK(language_from_fence(L"svg") == Language::html);
    CHECK(find_file_type(L"C:\\a\\cmakelists.TXT")->language == Language::cmake);
    CHECK(find_file_type(L"CMakeLists.txt")->language == Language::cmake);
    CHECK(find_file_type(L"notes.txt")->language == Language::plain);
    CHECK(find_file_type(L".editorconfig")->language == Language::ini);
    CHECK(find_file_type(L"SETUP.EXE")->format == &program_format);
    CHECK(!find_file_type(L"C:\\makelists.txt.zip"));
    CHECK(language_from_fence(L"mdown") == Language::markdown);
    for (const Format* const format : all_formats()) {
        for (const FileName& file : format->file_names) {
            CHECK(find_file_type(L"C:\\folder\\x" + std::wstring{file.is_extension() ? file.name : L".txt"}).has_value());
            CHECK(find_file_type(file.name)->format == format);  // no two formats share a name
        }
    }
    CHECK(find_file_type(L"a.dll")->format == &program_format);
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

void test_csharp_java_go()
{
    using enum TokenKind;
    constexpr auto cs = Language::csharp;
    CHECK(has(cs, L"#region it's here\nif", L"#region it's here", preprocessor));
    CHECK(has(cs, L"var a = @\"c:\\\"\"x\"; if", L"@\"c:\\\"\"x\"", string));
    CHECK(has(cs, L"@\"a\nb\\\" if", L"b\\\"", string));
    CHECK(has(cs, L"@\"a\nb\\\" if", L"if", keyword));
    CHECK(has(cs, L"$\"{x} y\" if", L"$\"{x} y\"", string));
    CHECK(has(cs, L"\"\"\"\"a\n\"\"\" b\n\"\"\"\" if", L"\"\"\" b", string));
    CHECK(has(cs, L"\"\"\"\"a\n\"\"\" b\n\"\"\"\" if", L"if", keyword));
    CHECK(has(cs, L"\"\" + x if", L"if", keyword));
    constexpr auto java = Language::java;
    CHECK(has(java, L"@Override public", L"@Override", preprocessor));
    CHECK(has(java, L"\"\"\"\n a \\\"\"\" b\n\"\"\"; if", L" a \\\"\"\" b", string));
    CHECK(has(java, L"\"\"\"\n a\n\"\"\"; if", L"if", keyword));
    constexpr auto go = Language::go;
    CHECK(has(go, L"a := `x\\\ny` + if", L"y`", string));
    CHECK(has(go, L"a := `x\\\ny` + if", L"if", keyword));
    CHECK(has(go, L"func main() {}", L"main", function));
    CHECK(has(go, L"r := 'x'; if", L"'x'", string));
}

void test_script_languages()
{
    using enum TokenKind;
    constexpr auto python = Language::python;
    CHECK(has(python, L"@app.route('/')\ndef f(): pass", L"@app.route", preprocessor));
    CHECK(has(python, L"def go(self):", L"go", function));
    CHECK(has(python, L"class A(B):", L"A", type));
    CHECK(has(python, L"x = rb'\\'' if", L"rb'\\''", string));
    CHECK(has(python, L"'''a\n'b'\n''' if", L"'b'", string));
    CHECK(has(python, L"'''a\n'b'\n''' if", L"if", keyword));
    CHECK(has(python, L"'open\nif", L"if", keyword));
    CHECK(has(python, L"match x:\n", L"match", keyword));
    CHECK(!has(python, L"match = 1", L"match", keyword));
    CHECK(has(python, L"x: int = 0x1F  # n", L"0x1F", number));

    constexpr auto sql = Language::sql;
    CHECK(has(sql, L"SELECT * from t", L"SELECT", keyword));
    CHECK(has(sql, L"SELECT * from t", L"from", keyword));
    CHECK(has(sql, L"x 'it''s\nok' and", L"'it''s", string));
    CHECK(has(sql, L"x 'it''s\nok' and", L"and", keyword));
    CHECK(has(sql, L"set @x = count(1) -- n", L"@x", attribute));
    CHECK(has(sql, L"set @x = count(1) -- n", L"count", function));
    CHECK(has(sql, L"set @x = count(1) -- n", L"-- n", comment));
    CHECK(has(sql, L"x::INT", L"INT", type));

    constexpr auto shell = Language::shell;
    CHECK(has(shell, L"if [ $# -gt 0 ]; then echo hi; fi # x", L"$#", attribute));
    CHECK(has(shell, L"if [ $# -gt 0 ]; then echo hi; fi # x", L"echo", function));
    CHECK(has(shell, L"if [ $# -gt 0 ]; then echo hi; fi # x", L"fi", keyword));
    CHECK(has(shell, L"if [ $# -gt 0 ]; then echo hi; fi # x", L"# x", comment));
    CHECK(has(shell, L"a=\"x $(b \"c\") ${d}\" fi", L"$(b \"c\")", attribute));
    CHECK(has(shell, L"a=\"x $(b \"c\") ${d}\" fi", L"${d}", attribute));
    CHECK(!has(shell, L"ls if", L"if", keyword));
    CHECK(has(shell, L"cat <<EOF\nit's\nEOF\nif", L"if", keyword));
    CHECK(has(shell, L"cat <<-'E'\nit's\n\tE\nif", L"if", keyword));
    CHECK(has(shell, L"x=$((1 << y))\nif", L"if", keyword));
    CHECK(has(shell, L"'a\nb' ; if", L"b'", string));

    constexpr auto ps = Language::powershell;
    CHECK(has(ps, L"Get-Item -Path $env:TEMP", L"Get-Item", function));
    CHECK(has(ps, L"Get-Item -Path $env:TEMP", L"-Path", preprocessor));
    CHECK(has(ps, L"Get-Item -Path $env:TEMP", L"$env:TEMP", attribute));
    CHECK(has(ps, L"IF ($a -EQ $True)", L"IF", keyword));
    CHECK(has(ps, L"IF ($a -EQ $True)", L"-EQ", keyword));
    CHECK(has(ps, L"IF ($a -EQ $True)", L"$True", constant));
    CHECK(has(ps, L"[string]$x", L"string", type));
    CHECK(has(ps, L"@\"\nit's \"q\"\n\"@\nif", L"if", keyword));
    CHECK(has(ps, L"\"a `\" $b\" if", L"$b", attribute));
    CHECK(has(ps, L"\"a `\" $b\" if", L"if", keyword));
    CHECK(has(ps, L"<# a\nb #> if", L"b #>", comment));

    constexpr auto batch = Language::batch;
    CHECK(has(batch, L"@echo off", L"echo", function));
    CHECK(has(batch, L"REM it's", L"REM it's", comment));
    CHECK(has(batch, L":: note", L":: note", comment));
    CHECK(has(batch, L":end", L":end", function));
    CHECK(has(batch, L"if exist \"%A%\\x\" goto end", L"%A%", attribute));
    CHECK(has(batch, L"if exist \"%A%\\x\" goto end", L"goto", keyword));
    CHECK(!has(batch, L"echo if", L"if", keyword));
    CHECK(has(batch, L"for %%i in (*) do call x", L"%%i", attribute));

    constexpr auto cmake = Language::cmake;
    CHECK(has(cmake, L"if(A)\nadd_library(x STATIC a.cpp)", L"if", keyword));
    CHECK(has(cmake, L"if(A)\nadd_library(x STATIC a.cpp)", L"add_library", function));
    CHECK(has(cmake, L"if(A)\nadd_library(x STATIC a.cpp)", L"STATIC", constant));
    CHECK(has(cmake, L"set(a \"${b}/c\")", L"${b}", attribute));
    CHECK(has(cmake, L"#[=[ a\n]] b\n]=] if(x)", L"]] b", comment));
    CHECK(has(cmake, L"#[=[ a\n]] b\n]=] if(x)", L"if", keyword));
    CHECK(has(cmake, L"f($<$<CONFIG:Debug>:x>)", L"$<$<CONFIG:Debug>:x>", attribute));
}

void test_data_languages()
{
    using enum TokenKind;
    constexpr auto json = Language::json;
    CHECK(has(json, L"{\"a\" : \"b\"}", L"\"a\"", attribute));
    CHECK(has(json, L"{\"a\" : \"b\"}", L"\"b\"", string));
    CHECK(has(json, L"[-1.5e+3, true]", L"-1.5e+3", number));
    CHECK(has(json, L"[-1.5e+3, true]", L"true", constant));
    CHECK(has(json, L"/* a\nb */ null", L"null", constant));

    constexpr auto yaml = Language::yaml;
    CHECK(has(yaml, L"a b: 12 # c", L"a b", attribute));
    CHECK(has(yaml, L"a b: 12 # c", L"12", number));
    CHECK(has(yaml, L"a b: 12 # c", L"# c", comment));
    CHECK(has(yaml, L"url: http://x#y", L"url", attribute));
    CHECK(has(yaml, L"- k: |\n    it's: x\n\n    y\n  z: No", L"it's: x", string));
    CHECK(has(yaml, L"- k: |\n    it's: x\n\n    y\n  z: No", L"z", attribute));
    CHECK(has(yaml, L"- k: |\n    it's: x\n\n    y\n  z: No", L"No", constant));
    CHECK(has(yaml, L"a: {b: 1, c: [x,\n 2]}\nd: 3", L"2", number));
    CHECK(has(yaml, L"a: \"x\n y\"\nd: 3", L"d", attribute));
    CHECK(has(yaml, L"---\na: &x !!int 3", L"---", preprocessor));
    CHECK(has(yaml, L"---\na: &x !!int 3", L"&x", preprocessor));
    CHECK(has(yaml, L"---\na: &x !!int 3", L"!!int", type));

    constexpr auto toml = Language::toml;
    CHECK(has(toml, L"[a.\"b\"] # c", L"[a.\"b\"]", type));
    CHECK(has(toml, L"d = 1979-05-27T07:32:00Z", L"1979-05-27T07:32:00Z", number));
    CHECK(has(toml, L"a = [\n  [1, 2],\n]\n[t]", L"1", number));
    CHECK(has(toml, L"a = [\n  [1, 2],\n]\n[t]", L"[t]", type));
    CHECK(has(toml, L"a = \"\"\"x\n\"y\" \"\"\"\nb = true", L"b", attribute));
    CHECK(has(toml, L"a = \"\"\"x\n\"y\" \"\"\"\nb = true", L"true", constant));

    constexpr auto ini = Language::ini;
    CHECK(has(ini, L"[a b]", L"[a b]", type));
    CHECK(has(ini, L"; x", L"; x", comment));
    CHECK(has(ini, L"my key = 12", L"my key", attribute));
    CHECK(has(ini, L"my key = 12", L"12", number));
    CHECK(has(ini, L"k=\"v\"", L"\"v\"", string));
    CHECK(has(ini, L"scale: 1.25", L"1.25", number));
    CHECK(has(ini, L"scale = 1.25", L"1.25", number));

    constexpr auto xml = Language::xml;
    CHECK(has(xml, L"<script>if</script>", L"</script", tag));
    CHECK(!has(xml, L"<script>if</script>", L"if", keyword));
    CHECK(has(xml, L"<![CDATA[ a\n<b> ]]><c/>", L"<b> ]]>", string));
    CHECK(has(xml, L"<![CDATA[ a\n<b> ]]><c/>", L"<c", tag));

    constexpr auto md = Language::markdown;
    CHECK(has(md, L"# T `x`", L"# T `x`", type));
    CHECK(has(md, L"> - a `b` [c](d)", L"-", keyword));
    CHECK(has(md, L"> - a `b` [c](d)", L"`b`", string));
    CHECK(has(md, L"> - a `b` [c](d)", L"d", constant));
    CHECK(has(md, L"```c\n# x\n```\n# y", L"# x", string));
    CHECK(has(md, L"```c\n# x\n```\n# y", L"# y", type));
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

void test_markdown_autolinks()
{
    const MarkdownDocument document = parse_markdown(L"See https://example.com/a. Or http://localhost:80/b!\n");
    CHECK(document.links == std::vector<std::wstring>({L"https://example.com/a", L"http://localhost:80/b"}));

    // This took time proportional to the square of the length.
    std::wstring text = L"http://a.b/";
    for (int i = 0; i < 1'000'000; ++i) {
        text += L"a&b;)";
    }
    const auto start = std::chrono::steady_clock::now();
    CHECK(!parse_markdown(text).blocks.empty());
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{2});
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

[[nodiscard]] std::string svg_file(const std::string& content)
{
    return "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100' width='100' height='100'>" + content +
           "</svg>";
}

// Many lines that all cross each other: slow to draw, small to load.
[[nodiscard]] std::string slow_svg()
{
    std::string path = "<path fill='none' stroke='red' d='M0 0";
    for (int i = 0; i < 200'000; ++i) {
        path += 'L' + std::to_string(i * 37 % 100) + ' ' + std::to_string(i * 61 % 100);
    }
    return svg_file(path + "'/>");
}

void test_svg_process()
{
    using State = PictureProcess::State;
    using std::chrono::seconds;
    constexpr PictureFrame frame{.width = 200, .height = 100, .scale = 1.0F, .x = 0.0F, .y = 0.0F};
    {
        PictureProcess process{svg_file("<rect width='100' height='100' fill='#ff0000'/>")};
        CHECK(process.wait(seconds{5}) == State::idle);
        CHECK(process.image_size() && process.image_size()->width == 100.0F);
        for (int round = 0; round < 3; ++round) {
            process.render(frame);
            CHECK(process.wait(seconds{5}) == State::idle);
            const auto* pixels = static_cast<const std::uint32_t*>(process.pixels());
            CHECK(pixels != nullptr && pixels[0] == 0xFFFF0000U && pixels[150] == 0);
        }
    }
    CHECK(PictureProcess{"no svg"}.wait(seconds{5}) == State::failed);
    {
        PictureProcess process{slow_svg(), PictureLimits{.time = std::chrono::milliseconds{1000}}};
        CHECK(process.wait(seconds{5}) == State::idle);
        process.render(frame);
        CHECK(process.wait(std::chrono::milliseconds{10}) == State::working);
        const auto start = std::chrono::steady_clock::now();
        CHECK(process.wait(seconds{5}) == State::working || process.wait(seconds{5}) == State::failed);
        CHECK(process.wait(seconds{5}) == State::failed);
        CHECK(std::chrono::steady_clock::now() - start < seconds{3});
    }
    {
        // Loading needs far more than the process may have.
        PictureProcess process{svg_file("<text>" + std::string(8 << 20, 'x') + "</text>"),
                           PictureLimits{.memory = std::size_t{12} << 20U}};
        CHECK(process.wait(seconds{5}) == State::failed);
    }
}

// Small files that hung or crashed older versions of lunasvg and plutovg.
void test_hostile_svg()
{
    const auto renders = [](const std::string& content) {
        PictureProcess process{svg_file(content)};
        if (process.wait(std::chrono::seconds{5}) != PictureProcess::State::idle) {
            return false;
        }
        process.render(PictureFrame{.width = 640, .height = 480, .scale = 4.0F, .x = 0.0F, .y = 0.0F});
        return process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle;
    };
    CHECK(renders("<style>rect:first-of-type{fill:red}</style><g/><circle r='5'/><rect width='9' height='9'/>"));
    CHECK(renders("<style>rect:last-of-type{fill:red}</style><rect width='9' height='9'/><circle r='5'/><g/>"));
    CHECK(renders("<mask id='m'><rect width='6000' height='6000' fill='white'/></mask>"
                  "<rect width='6000' height='6000' mask='url(#m)'/>"));
    CHECK(renders("<path d='M-1000000 50H1000000' stroke='red' stroke-dasharray='0.05'/>"));
    CHECK(renders("<path d='M-1e38 -1e38L1e38 50 50 1e38z' fill='red' stroke='blue'/>"));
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
using Pixels = std::vector<std::uint32_t>;  // premultiplied ARGB

[[nodiscard]] Pixels pixels_of(const std::string& file)
{
    return decode_image(bytes_of(file)).pixels;
}

[[nodiscard]] std::string little(std::uint32_t value, int bytes = 4)
{
    std::string text;
    for (int i = 0; i < bytes; ++i) {
        text += static_cast<char>(value >> (8 * i));
    }
    return text;
}

[[nodiscard]] std::string dds_file(std::uint32_t width, std::uint32_t height, const std::string& format,
                                   const std::string& data)
{
    return "DDS "s + little(124) + little(0) + little(height) + little(width) + std::string(56, '\0') + little(32) + format +
           std::string(20, '\0') + data;
}

void test_images()
{
    // QOI: full colour, a run, a difference of (-1, 0, +1), transparent.
    const std::string qoi = "qoif\0\0\0\2\0\0\0\3\4\0"s + "\xFE\x10\x20\x30" + "\xC0" + "\x5B" + "\xFF\xFF\xFF\xFF\x80" + "\xC1" +
                            std::string(7, '\0') + "\1";
    CHECK(pixels_of(qoi) == (Pixels{0xFF102030, 0xFF102030, 0xFF0F2031, 0x80808080, 0x80808080, 0x80808080}));
    CHECK(pixels_of(qoi.substr(0, 20)).empty());
    CHECK(pixels_of("qoif\0\1\0\0\0\1\0\0\4\0\xC0"s).empty());  // 65536 pixels a side in one byte

    // TGA: stored from the bottom, plain and packed.
    const std::string tga_size = "\2\0\2\0"s;
    CHECK(pixels_of("\0\0\2\0\0\0\0\0\0\0\0\0"s + tga_size + "\x18\0"s + "\1\2\3\4\5\6\7\x8\x9\xA\xB\xC") ==
          (Pixels{0xFF090807, 0xFF0C0B0A, 0xFF030201, 0xFF060504}));
    CHECK(pixels_of("\0\0\xB\0\0\0\0\0\0\0\0\0"s + tga_size + "\x8\x20" + "\x82\x40" + "\0\x50"s) ==
          (Pixels{0xFF404040, 0xFF404040, 0xFF404040, 0xFF505050}));
    CHECK(pixels_of("This is only text, which has no signature of any image.").empty());

    // PSD: the picture is mixed with white where it is transparent.
    const std::string psd = "8BPS\0\1\0\0\0\0\0\0\0\4\0\0\0\1\0\0\0\2\0\x8\0\3\0\0\0\0\0\0\0\0\0\0\0\6\0\0\0\2\xFF\xFF\0\0"s;
    CHECK(pixels_of(psd + "\x10\xFF\x20\xFF\x30\xFF\xFF\0"s) == (Pixels{0xFF102030, 0}));
    CHECK(pixels_of(psd + "\x10\xFF\x20"s).empty());

    // DDS: channels as bits, and one block of BC1 that is larger than the image.
    CHECK(pixels_of(dds_file(1, 2, little(0x40) + little(0) + little(16) + little(0xF800) + little(0x7E0) + little(0x1F) + little(0),
                             little(0xF800, 2) + little(0x1F, 2))) == (Pixels{0xFFFF0000, 0xFF0000FF}));
    const std::string bc1 = little(4) + "DXT1" + std::string(20, '\0');
    CHECK(pixels_of(dds_file(3, 1, bc1, little(0xF800, 2) + little(0x1F, 2) + little(4))) ==
          (Pixels{0xFFFF0000, 0xFF0000FF, 0xFFFF0000}));
    CHECK(pixels_of(dds_file(5, 1, bc1, little(0) + little(0))).empty());  // needs two blocks
    CHECK(pixels_of(dds_file(60'000, 60'000, bc1, little(0) + little(0))).empty());

    // Drawing at any size and place.
    const ImageScaler scaler{RasterImage{.width = 2, .height = 1, .pixels = {0xFFFF0000, 0xFF0000FF}}};
    const auto draw = [&scaler](float scale, float x) {
        Pixels target(4);
        scaler.draw(target, 4, 1, scale, x, 0.0F);
        return target;
    };
    CHECK(draw(2.0F, 0.0F) == (Pixels{0xFFFF0000, 0xFFFF0000, 0xFF0000FF, 0xFF0000FF}));
    CHECK(draw(1.0F, 1.0F) == (Pixels{0, 0xFFFF0000, 0xFF0000FF, 0}));
    CHECK(draw(1.0F, -1.0F) == (Pixels{0xFF0000FF, 0, 0, 0}));
    CHECK(draw(1.0e9F, 0.0F).front() == 0xFFFF0000);
    CHECK(draw(std::numeric_limits<float>::quiet_NaN(), 0.0F).front() == 0);

    // Through the worker process.
    PictureProcess process{qoi, {}, PictureKind::image};
    CHECK(process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle);
    CHECK(process.image_size().has_value() && process.image_size()->width == 2.0F);
    process.render(PictureFrame{.width = 2, .height = 3});
    CHECK(process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle);
    CHECK(static_cast<const std::uint32_t*>(process.pixels())[2] == 0xFF0F2031);
    PictureProcess broken{"no image", {}, PictureKind::image};
    CHECK(broken.wait(std::chrono::seconds{5}) == PictureProcess::State::failed);
}

void test_thumbnails()
{
    const auto open = [](const std::string& content) {
        auto provider = Microsoft::WRL::Make<ThumbnailProvider>();
        ComPtr<IStream> stream;
        stream.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(content.data()), static_cast<UINT>(content.size())));
        CHECK(provider->Initialize(stream.Get(), STGM_READ) == S_OK);
        return provider;
    };
    struct Result {
        HRESULT status = S_OK;
        LONG width = 0;
        LONG height = 0;
        Pixels pixels;
    };
    const auto draw = [&open](const std::string& content, UINT side) {
        HBITMAP handle = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        Result result{.status = open(content)->GetThumbnail(side, &handle, &alpha)};
        const UniqueBitmap bitmap{handle};
        CHECK(SUCCEEDED(result.status) == (handle != nullptr));
        DIBSECTION section{};
        if (handle != nullptr && ::GetObjectW(handle, sizeof(section), &section) == sizeof(section)) {
            CHECK(alpha == WTSAT_ARGB);
            result.width = section.dsBm.bmWidth;
            result.height = section.dsBm.bmHeight;
            const auto* bits = static_cast<const std::uint32_t*>(section.dsBm.bmBits);
            result.pixels.assign(bits, bits + result.width * result.height);
        }
        return result;
    };
    // A stream without a name: the content tells what it is.
    const Result svg = draw("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='5'><rect width='5' height='5' fill='red'/></svg>", 64);
    CHECK(svg.width == 64 && svg.height == 32);
    CHECK(!svg.pixels.empty() && svg.pixels.front() == 0xFFFF0000 && svg.pixels.back() == 0);

    const std::string blue = "\0\0\2\0\0\0\0\0\0\0\0\0"s;
    const Result tiny = draw(blue + "\2\0\1\0\x18\0"s + "\xFF\0\0\xFF\0\0"s, 64);
    CHECK(tiny.width == 2 && tiny.height == 1);  // not enlarged
    CHECK(tiny.pixels == (Pixels{0xFF0000FF, 0xFF0000FF}));
    const Result wide = draw(blue + "\xE8\3\1\0\x18\0"s + std::string(3000, '\x40'), 100);
    CHECK(wide.width == 100 && wide.height == 1);

    CHECK(FAILED(draw("no image at all", 64).status));
    CHECK(FAILED(draw("", 64).status));
    CHECK(FAILED(draw("<html></html>", 64).status));
    const auto provider = open("x");
    CHECK(provider->GetThumbnail(64, nullptr, nullptr) == E_POINTER);
    CHECK(FAILED(provider->Initialize(nullptr, STGM_READ)));
}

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

    const std::wstring ours = L"{5062ED87-D1C5-4F45-B795-8E567A217584}";  // left by an earlier version
    ::RegSetKeyValueW(root, category(L".html").c_str(), nullptr, REG_SZ, ours.c_str(),
                      static_cast<DWORD>((ours.size() + 1) * sizeof(wchar_t)));

    const auto thumbnail = [](const std::wstring& extension) {
        return L"Software\\Classes\\" + extension + L"\\ShellEx\\{E357FCCD-A995-4576-B01F-234630154E96}";
    };
    ::RegSetKeyValueW(root, thumbnail(L".psd").c_str(), nullptr, REG_SZ, other.c_str(),
                      static_cast<DWORD>((other.size() + 1) * sizeof(wchar_t)));

    CHECK(::RegOverridePredefKey(HKEY_CURRENT_USER, root) == ERROR_SUCCESS);
    register_handlers(L"C:\\x\\previewer.dll");
    register_handlers(L"C:\\x\\previewer.dll");  // twice: must not take itself for a previous handler
    const std::wstring markdown = read(category(L".md"));
    CHECK(markdown == L"{6619F149-D8D9-4E09-9899-7A28512330A7}");
    CHECK(read(category(L".rs")) == L"{5062ED87-D1C5-4F45-B795-8E567A217584}");
    CHECK(!exists(L"Software\\Classes\\.html"));
    CHECK(!exists(L"Software\\Classes\\.htm"));
    CHECK(read(category(L".exe")) == read(category(L".rs")));
    CHECK(read(L"Software\\Classes\\.exe").empty());  // Windows must still know how to start programs
    CHECK(read(category(L"batfile")) == read(category(L".rs")));
    CHECK(read(category(L"cmdfile")) == read(category(L".rs")));
    CHECK(read(L"Software\\Classes\\CLSID\\" + markdown + L"\\InprocServer32") == L"C:\\x\\previewer.dll");
    const std::wstring thumbnails = read(thumbnail(L".svg"));
    CHECK(thumbnails == L"{55DE9D06-312F-4E36-A36E-3E960DE3F7C3}");
    CHECK(read(thumbnail(L".psd")) == thumbnails);
    CHECK(!exists(thumbnail(L".md")));
    CHECK(read(L"Software\\Classes\\CLSID\\" + thumbnails + L"\\InprocServer32") == L"C:\\x\\previewer.dll");
    unregister_handlers();
    ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);

    CHECK(read(category(L".md")) == other);
    CHECK(read(thumbnail(L".psd")) == other);
    CHECK(!exists(L"Software\\Classes\\.svg"));
    CHECK(!exists(L"Software\\Classes\\CLSID\\" + thumbnails));
    CHECK(!exists(L"Software\\Classes\\.rs"));
    CHECK(!exists(L"Software\\Classes\\.exe"));
    CHECK(!exists(L"Software\\Classes\\batfile"));
    CHECK(!exists(L"Software\\Classes\\CLSID\\" + markdown));
    ::RegCloseKey(root);
    ::RegDeleteTreeW(HKEY_CURRENT_USER, scratch.c_str());
}

[[nodiscard]] std::vector<std::vector<std::wstring>> cells_of(const TableDocument& table)
{
    std::vector<std::vector<std::wstring>> rows;
    for (std::size_t row = 0; row < table.row_count(); ++row) {
        rows.emplace_back();
        for (std::uint32_t i = 0; i < table.cell_count(row); ++i) {
            rows.back().emplace_back(table.cell(table.rows[row] + i));
        }
    }
    return rows;
}

void test_tables()
{
    using Rows = std::vector<std::vector<std::wstring>>;
    const auto parse = [](std::wstring_view text, std::optional<wchar_t> separator = std::nullopt) {
        return cells_of(parse_table(text, separator));
    };
    CHECK(parse(L"a,b\n1,2\n") == (Rows{{L"a", L"b"}, {L"1", L"2"}}));
    CHECK(parse(L"a,b\n\n,\n1") == (Rows{{L"a", L"b"}, {L""}, {L"", L""}, {L"1"}}));
    CHECK(parse(L"\"a,\"\"b\"\"\",\"x\ny\"\n\"\",z") == (Rows{{L"a,\"b\"", L"x y"}, {L"", L"z"}}));
    CHECK(parse(L"a;b\n1,5;2,5\n") == (Rows{{L"a", L"b"}, {L"1,5", L"2,5"}}));
    CHECK(parse(L"sep=|\na,b|c") == (Rows{{L"a,b", L"c"}}));
    CHECK(parse(L"a,b\tc", L'\t') == (Rows{{L"a,b", L"c"}}));
    CHECK(parse(L"\"open,b\nc,d") == (Rows{{L"\"open", L"b"}, {L"c", L"d"}}));  // the quotation mark is not closed
    CHECK(parse(L"").empty());
    CHECK(parse_table(L"a,b\n1,2\n", {}).text == L"a\tb\n1\t2");
    CHECK(parse_table(L"a,b\n1,2", {}).has_header);
    CHECK(!parse_table(L"a,3\n1,2", {}).has_header);
    CHECK(!parse_table(L"a,b", {}).has_header);
    for (const wchar_t* number : {L"1", L"-1.5e-3", L"57,789", L"12 %", L".5", L"1 000,50"}) {
        CHECK(is_number(number));
    }
    for (const wchar_t* text : {L"", L"-", L"2024-01-02", L"e5", L"1a", L"10:30"}) {
        CHECK(!is_number(text));
    }
}

void test_json_format()
{
    CHECK(format_json(LR"({"a":[1, 2,"x, \"]"],"b":{},"c":{"d":[[1],[]]},"e":[ ], "f" : "012345678901234567890123456"})") ==
          std::wstring{LR"({
  "a": [1, 2, "x, \"]"],
  "b": {},
  "c": {
    "d": [
      [1],
      []
    ]
  },
  "e": [],
  "f": "012345678901234567890123456"
})"});
    const std::wstring text = L"\"" + std::wstring(100, L'x') + L"\"";
    CHECK(format_json(text) == text);
    CHECK(format_json(text + L" 1  2 ,3") == text + L" 1 2,\n3");
    CHECK(!format_json(L"{\"a\":1}"));
    CHECK(!format_json(L"{\"a\":" + text + L"\n}"));
    CHECK(!format_json(L"{\"a\":" + text));
    CHECK(!format_json(L"{\"a\":" + text + L"]"));
    CHECK(!format_json(L"{\"a\":" + text + L"/**/}"));
    CHECK(!format_json(std::wstring(1'000'000, L'[')));  // would need terabytes
}

void test_hex_dump()
{
    CHECK(make_hex_dump({}).empty());
    const std::wstring dump = make_hex_dump(bytes_of("\x7F" "ELF\0abcdefghijkl\xFF"s));
    CHECK(dump == L"7F 45 4C 46 00 61 62 63  64 65 66 67 68 69 6A 6B  .ELF.abcdefghijk\n"s
                  L"6C FF" + std::wstring(45, L' ') + L"l.");
    CHECK(has(Language::hex_dump, dump, L"00", TokenKind::comment));
    CHECK(has(Language::hex_dump, dump, L".ELF.abcdefghijk", TokenKind::string));
}

// The outline as "0 title, 1 title inside of it".
[[nodiscard]] std::wstring outline_of(Language language, std::wstring_view text)
{
    std::wstring result;
    for (const Symbol& symbol : find_symbols(language, text)) {
        CHECK(symbol.position < text.size());
        result += (result.empty() ? L"" : L", ") + std::to_wstring(symbol.level) + L' ' + symbol.title;
    }
    return result;
}

void test_contrast_theme()
{
    const auto black = D2D1::ColorF(0x000000);
    const auto white = D2D1::ColorF(0xFFFFFF);
    CHECK(contrast(black, white) > 20.9F && contrast(black, white) < 21.1F);
    // Like "Aquatic", "Desert" and "Night sky" of Windows 11, and the old yellow on black.
    for (const ContrastColors& colors :
         {ContrastColors{0x202020, 0xFFFFFF, 0xA6A6A6, 0xFFE975, 0xEFB38E}, ContrastColors{0xEFFAFF, 0x3D3D3D, 0x676767, 0x5E5E1C, 0x575390},
          ContrastColors{0x000000, 0xFFFFFF, 0xA6A6A6, 0x3B6FFF, 0xB46FD6}, ContrastColors{0x000000, 0x00FFFF, 0x00FF00, 0xFFFF00, 0xFF0000}}) {
        const Theme theme = make_contrast_theme(colors);
        for (const ThemeColor back : {ThemeColor::background, ThemeColor::code_background, ThemeColor::table_header,
                                      ThemeColor::selection, ThemeColor::match, ThemeColor::current_match}) {
            CHECK(contrast(theme[ThemeColor::text], theme[back]) >= 4.5F);
            CHECK(contrast(theme[ThemeColor::comment], theme[back]) >= 4.5F);
        }
        CHECK(contrast(theme[ThemeColor::selection], theme[ThemeColor::background]) > 1.2F);
    }
}

void test_css_colors()
{
    const auto hex_of = [](std::wstring_view text) {
        const auto color = parse_css_color(text);
        return color ? static_cast<int>(color->r << 16U | color->g << 8U | color->b) : -1;
    };
    CHECK(hex_of(L"#F80") == 0xFF8800);
    CHECK(hex_of(L"#12ab9F") == 0x12AB9F);
    CHECK(hex_of(L"#12345") == -1);
    CHECK(hex_of(L"RebeccaPurple") == 0x663399);
    CHECK(hex_of(L"aliceblue") == 0xF0F8FF);
    CHECK(hex_of(L"yellowgreen") == 0x9ACD32);
    CHECK(hex_of(L"slategrey") == 0x708090);
    CHECK(hex_of(L"inherit") == -1);
    CHECK(hex_of(L"rgb(255, 128, 0)") == 0xFF8000);
    CHECK(hex_of(L"rgba(100% 0% 300 / 50%)") == 0xFF00FF);
    CHECK(hex_of(L"hsl(120, 100%, 25%)") == 0x008000);
    CHECK(hex_of(L"hsl(-60deg 100% 50%)") == 0xFF00FF);
    CHECK(hex_of(L"rgb(var(--x))") == -1);
    CHECK(hex_of(L"rgb(1,2)") == -1);
    CHECK(hex_of(L"rgb(" + std::wstring(60, L'9') + L",0,0)") == 0xFF0000);
    CHECK(hex_of(L"hsl(" + std::wstring(60, L'9') + L",0%,100%)") == 0xFFFFFF);
    CHECK(parse_css_color(L"#0008")->alpha > 0.53F && parse_css_color(L"#0008")->alpha < 0.54F);
    const std::wstring css = L"#fff { color: #fff; border: 1px solid rgb(1,2,3) red }";
    std::vector<Token> tokens;
    static_cast<void>(lex_line(Language::css, css, LineRange{0, css.size()}, {}, tokens));
    CHECK(find_css_colors(css, LineRange{0, css.size()}, tokens).size() == 3);  // the selector is no colour
}

void test_brackets()
{
    const std::wstring code = L"int f(int a[2]) {\n  g(\")\"); // }\n}\n)";
    const auto view = make_text_view(code, Language::cpp, false, Graphics::shared());
    const auto pair_at = [&](std::size_t position) { return view->brackets_at(position).value_or(BracketPair{0, 0}); };
    const std::size_t end = code.size();
    CHECK(pair_at(5) == (BracketPair{5, 14}));
    CHECK(pair_at(6) == (BracketPair{5, 14}));  // also right after it
    CHECK(pair_at(15) == (BracketPair{14, 5}));
    CHECK(pair_at(16) == (BracketPair{16, end - 3}));
    CHECK(pair_at(end - 3) == (BracketPair{end - 3, 16}));
    CHECK(pair_at(21) == (BracketPair{21, 25}));  // not the one in the string
    CHECK(!view->brackets_at(23));
    CHECK(!view->brackets_at(1));
    CHECK(!view->brackets_at(end));  // has no partner
}

void test_outline()
{
    const auto is = [](Language language, std::wstring_view text, std::wstring_view expected) {
        const std::wstring found = outline_of(language, text);
        if (found != expected) {
            ++failures;
            std::printf("outline: %ls\n  instead of %ls\n", found.c_str(), std::wstring{expected}.c_str());
        }
    };
    is(Language::cpp, LR"(
#include <map>
#define TWICE(x) do { \
    x; } while (0)
namespace a::b {
namespace {
class Foo; // class Bar {
template <class T, typename U = int> struct Pair final : Base<T> { T first; };
class alignas(16) Foo : public Bar {
public:
    Foo(int a) : a_{a}, b_(b) { if (a) { call(a); } }
    ~Foo() = default;
    explicit(false) Foo(const char* text = "}");
    [[nodiscard]] bool operator==(const Foo&) const = default;
    Foo& operator=(const Foo&) = delete;
    void operator()(int x) const noexcept(true) { x; }
    static constexpr int values[] = {1, 2};
private:
    enum class Kind : int { one, two };
    int a_{3};
};
}
Foo::Foo(std::vector<int> v) : a_(std::move(v)) {}
auto Foo::run() -> int { auto f = [](int a) { return a; }; return f({1}); }
std::map<int, int> table{{1, 2}};
static struct Foo* make(int a)
{
}
extern "C" { int c_function(void); }
using X = int;
}
int main() { for (;;) { } }
)", L"0 struct Pair, 0 class Foo, 1 Foo, 1 ~Foo, 1 Foo, 1 operator==, 1 operator=, 1 operator(), 1 enum Kind, "
    L"0 Foo::Foo, 0 Foo::run, 0 make, 0 c_function, 0 main");
    is(Language::rust, LR"(
#[derive(Debug)]
pub struct Point { x: i32 }
struct Unit(i32);
impl<T> Shape for Point where T: Copy {
    pub(crate) fn area<'a>(&'a self) -> f64 { match self { _ => {} } }
}
trait Shape { fn area(&self) -> f64; }
mod tests { fn inner() {} }
fn main() { let f: fn(i32) = g; struct Local {} }
)", L"0 struct Point, 0 struct Unit, 0 impl<T> Shape for Point, 1 area, 0 trait Shape, 1 area, 0 mod tests, 1 inner, 0 main");
    is(Language::go, LR"(package main
import "fmt"
type Point struct {
	x int
}
type Name string
func (p *Point) Move(dx int) (int, error) {
	if dx > 0 { return 1, nil }
}
var f = func() { }
func main() {}
)", L"0 Point, 0 Name, 0 Move, 0 main");
    is(Language::typescript, LR"(import { a } from 'b'
export default class Foo<T> extends Bar {
  count = 1
  handler = (e: Event) => { }
  constructor(a: string) { super(a) }
  async load<K>(id: K): Promise<void> { if (x) { y() } }
}
export const add = (a: number, b: number): number => a + b
const later: Handler = async (x) => { }
const old = function (x) { return x }
export function named<T>(x: T) { }
start(1)
if (window) { start() }
app.get('/', (req, res) => { res.send() })
interface Shape { area(): number }
module.exports.run = function () { }
)", L"0 class Foo, 1 handler, 1 constructor, 1 load, 0 add, 0 later, 0 old, 0 named, 0 interface Shape, 0 run");
    is(Language::csharp, LR"(namespace A.B {
    [Serializable]
    public sealed class Foo<T> : Base where T : class {
        public Foo(int a) : base(a) { }
        public int Size { get; set; }
        public int Twice() => 2 * Size;
        abstract void Later();
    }
    public record Point(int X, int Y);
})", L"0 class Foo, 1 Foo, 1 Twice, 1 Later, 0 Point");
    is(Language::java, LR"(package x;
@Deprecated
public class Foo extends Bar implements Baz {
    @Test(timeout = 5) public void run() throws Exception { new Thread(() -> { go(); }).start(); }
    int size = compute(1);
    interface Inner { void call(); }
})", L"0 class Foo, 1 run, 1 interface Inner, 2 call");
    is(Language::python, LR"(import x
class Foo:
    """
    def not_this(): pass
    """
    def run(self):
        def helper(): pass
    async def later(self): pass
def main(): pass
# def comment(): pass
)", L"0 class Foo, 1 run, 2 helper, 1 later, 0 main");
    is(Language::shell, L"build() {\n}\nfunction clean-up {\n}\necho build\n", L"0 build, 0 clean-up");
    is(Language::powershell, L"function Get-Thing($x) { }\nclass Foo { }\n$function = 1", L"0 Get-Thing, 0 class Foo");
    is(Language::batch, L":start\n:: comment\ngoto start\n:end", L"0 start, 0 end");
    is(Language::cmake, L"add_library(core STATIC)\n# add_library(x)\nfunction(go)\n", L"0 add_library core, 0 function go");
    is(Language::sql, L"CREATE TABLE IF NOT EXISTS users (id int);\ncreate or replace view v as select 1;",
       L"0 table users, 0 view v");
    is(Language::toml, L"a = 1\n[server]\nb = [1]\n[[item]]\n", L"0 server, 0 item");
    is(Language::yaml, L"a: 1\nb:\n  c: 2\n- d: 3\n# e: 4\n", L"0 a, 0 b");
    is(Language::json, L"{\"a\": {\"b\": 1}, // \"x\": 1\n\"c\\\"\": [\"d\"]}", L"0 a, 0 c\\\"");
    is(Language::markdown, L"# One\n```\n# not this\n```\n### Three ###\n#none", L"0 One, 2 Three");
    CHECK(!has_symbols(Language::plain));
}

void test_search()
{
    using Matches = std::vector<std::uint32_t>;
    CHECK(find_all(L"abcABCabd", L"abc") == (Matches{0, 3}));
    CHECK(find_all(L"aaaa", L"AA") == (Matches{0, 2}));
    CHECK(find_all(L"x \x041F\x0420", L"\x043F\x0440") == (Matches{2}));
    CHECK(find_all(L"abc", L"").empty());
    CHECK(find_all(L"ab", L"abc").empty());

    TextSearch search;
    CHECK(search.status({}).empty());
    search.find(L"one two One", L"one");
    CHECK(search.from(0) == (TextRange{0, 3}) && search.from(1) == (TextRange{8, 11}));
    CHECK(search.from(9) == (TextRange{0, 3}));  // starts again
    CHECK(search.before(8) == (TextRange{0, 3}) && search.before(0) == (TextRange{8, 11}));
    CHECK(search.status({8, 11}) == L"2 of 2" && search.status({8, 10}) == L"2 found");
    search.find(L"text", L"none");
    CHECK(search.status({}) == L"No results");
}

void test_commands()
{
    CHECK(command_for({.key = L'C', .control = true}) == Command::copy);
    CHECK(command_for({.key = L'C'}) == Command::none);
    CHECK(command_for({.key = L'S'}) == Command::source);
    CHECK(command_for({.key = L'S', .control = true}) == Command::none);
    CHECK(command_for({.key = VK_F3}) == Command::next_match);
    CHECK(command_for({.key = VK_F3, .shift = true}) == Command::previous_match);
    CHECK(command_for({.key = VK_HOME, .control = true}) == command_for({.key = VK_HOME}));
}

// 1000 lines of 10 characters, each 10 x 20 DIPs.
class GridView final : public DocumentView {
public:
    GridView()
    {
        for (int line = 0; line < 1000; ++line) {
            text_ += L"two words\n";
        }
    }
    void attach_device(ID2D1RenderTarget&, const BrushSet&, const Theme&) override {}
    void detach_device() noexcept override {}
    double layout(float, float, double y) override { return y; }
    [[nodiscard]] DocumentSize size() const noexcept override { return {100.0, 20'000.0}; }
    void prepare(const Viewport&) override {}
    void paint(ID2D1RenderTarget&, const Viewport&, const Highlights&) const override {}
    [[nodiscard]] std::wstring_view text() override { return text_; }
    [[nodiscard]] std::size_t position_at(double x, double y) override
    {
        return static_cast<std::size_t>(y / 20.0) * 10 + static_cast<std::size_t>(x / 10.0);
    }
    [[nodiscard]] DocumentRect locate(std::size_t position) override
    {
        return {static_cast<double>(position % 10) * 10.0, static_cast<double>(position / 10) * 20.0, 10.0F, 20.0F};
    }

private:
    std::wstring text_;
};

void test_page()
{
    const Surface surface{.size = {200, 100}, .dpi_scale = 2.0F};  // 100 x 50 DIPs
    Page page{std::make_unique<GridView>(), 1.0F};
    page.lay_out(surface);
    page.scroll_to(surface, -5.0, 1.0e9);
    CHECK(page.x() == 0.0 && page.y() == 19'950.0);
    page.scroll_to(surface, 50.0, 100.3);
    CHECK(page.x() == 0.0 && page.y() == 100.5);  // whole pixels

    page.scroll_to(surface, 0.0, 100.0);
    CHECK(page.position_under(surface, {20, 0}) == 51);
    CHECK(page.set_zoom(surface, 2.0F, {20, 40}));
    CHECK(page.position_under(surface, {20, 40}) == 61);  // still the same place
    CHECK(page.set_zoom(surface, 100.0F, {}) && page.zoom() == Page::max_zoom);
    CHECK(!page.set_zoom(surface, 200.0F, {}));
    page.set_zoom(surface, 1.0F, {});

    page.select(29, 14);
    CHECK(page.selection() == (TextRange{14, 29}) && page.caret() == 14);
    CHECK(page.selected_text() == L"words\r\ntwo words");
    CHECK(page.word_at(16) == (TextRange{14, 19}) && page.word_at(0) == (TextRange{0, 3}));

    page.scroll_to(surface, 0.0, 0.0);
    page.reveal(surface, {5000, 5003}, 0.0F);
    const double y = page.y();
    CHECK(y < 10'000.0 && y + 50.0 >= 10'020.0);
    page.reveal(surface, {5000, 5003}, 0.0F);
    CHECK(page.y() == y);  // already there

    const Page empty;
    CHECK(!empty.has_text() && empty.selected_text().empty() && !empty.link_under(surface, {}));
}

[[nodiscard]] Preview preview_of(std::wstring_view name, std::string_view text)
{
    MemorySource file{std::as_bytes(std::span{text})};
    return open_file(find_file_type(name).value(), file).make_preview(Graphics::shared());
}

// All other keys count as released, whatever the user is typing meanwhile.
void hold_key(int key, bool down)
{
    std::array<BYTE, 256> keys{};
    keys[static_cast<std::size_t>(key)] = down ? 0x80 : 0;
    ::SetKeyboardState(keys.data());
}

bool press(PreviewWindow& window, UINT key, int modifier = 0)
{
    if (modifier != 0) {
        hold_key(modifier, true);
    }
    const bool handled = window.handle_key(key);
    if (modifier != 0) {
        hold_key(modifier, false);
    }
    return handled;
}

[[nodiscard]] std::wstring clipboard_text()
{
    std::wstring text;
    if (::OpenClipboard(nullptr) != FALSE) {
        if (const HANDLE data = ::GetClipboardData(CF_UNICODETEXT); data != nullptr) {
            text = static_cast<const wchar_t*>(::GlobalLock(data));
            ::GlobalUnlock(data);
        }
        ::CloseClipboard();
    }
    return text;
}

[[nodiscard]] HWND search_edit(const PreviewWindow& window) noexcept
{
    const HWND bar = ::FindWindowExW(window.handle(), nullptr, L"PreviewerSearchBar", nullptr);
    return bar != nullptr ? ::FindWindowExW(bar, nullptr, L"EDIT", nullptr) : nullptr;
}

void test_selection(PreviewWindow& window)
{
    const auto mouse = [&window](UINT message, int x, int y, WPARAM keys = MK_LBUTTON) {
        ::SendMessageW(window.handle(), message, keys, MAKELPARAM(x, y));
    };
    const std::string source = "alpha beta\r\n\tgamma\r\n\r\n" + std::string(2500, 'x') + "\r\nend";
    const std::wstring wide{source.begin(), source.end()};
    window.show(preview_of(L"a.cpp", source));
    CHECK(window.selected_text().empty());
    CHECK(!press(window, 'C', VK_CONTROL));
    CHECK(press(window, 'A', VK_CONTROL));
    CHECK(window.selected_text() == wide);  // no line numbers, no breaks inside the long line
    CHECK(press(window, 'C', VK_CONTROL));
    CHECK(clipboard_text() == wide);
    CHECK(press(window, VK_ESCAPE));
    CHECK(window.selected_text().empty());
    CHECK(!press(window, VK_ESCAPE));

    mouse(WM_LBUTTONDBLCLK, 60, 15);
    mouse(WM_LBUTTONUP, 60, 15);
    CHECK(window.selected_text() == L"alpha");
    mouse(WM_LBUTTONDOWN, 1, 15);
    mouse(WM_MOUSEMOVE, 590, 32);
    CHECK(window.selected_text() == L"alpha beta\r\n\tgamma");
    mouse(WM_LBUTTONUP, 590, 32);
    mouse(WM_MOUSEMOVE, 1, 15);
    CHECK(window.selected_text() == L"alpha beta\r\n\tgamma");
    mouse(WM_LBUTTONDOWN, 590, 15, MK_LBUTTON | MK_SHIFT);
    mouse(WM_LBUTTONUP, 590, 15, MK_SHIFT);
    CHECK(window.selected_text() == L"alpha beta");
    mouse(WM_LBUTTONDOWN, 60, 15);
    mouse(WM_LBUTTONUP, 60, 15);
    CHECK(window.selected_text().empty());
    CHECK(!press(window, 'C', VK_CONTROL));
    CHECK(clipboard_text() == wide);

    const auto as_source = [](const std::wstring&, bool, const std::shared_ptr<Graphics>&) { return nullptr; };
    window.show(open_text(Language::cpp, FileContent{bytes_of("cut"), true}, as_source)(Graphics::shared()));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"cut");

    window.show(preview_of(L"a.md", "# T *i*\n\n- a\n- b\n\n|x|y|\n|-|-|\n|1|2|\n\n---\n\n```c\nint a;\nb\n```\n"));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"T i\r\na\r\nb\r\nx\ty\r\n1\t2\r\nint a;\r\nb");
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    mouse(WM_LBUTTONDOWN, 1, 1);
    mouse(WM_MOUSEMOVE, 590, 390);
    CHECK(window.selected_text() == L"T i\r\na\r\nb\r\nx\ty\r\n1\t2\r\nint a;\r\nb");
    mouse(WM_LBUTTONUP, 590, 390);
}

void test_search_box(PreviewWindow& window)
{
    window.show(preview_of(L"a.cpp", "one two\nTwo\nthree TWO x"));
    ::SendMessageW(window.handle(), WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(85, 15));
    ::SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(85, 15));
    CHECK(window.selected_text() == L"two");
    CHECK(press(window, 'F', VK_CONTROL));
    const HWND edit = search_edit(window);
    CHECK(edit != nullptr);
    std::array<wchar_t, 16> query{};
    ::GetWindowTextW(edit, query.data(), static_cast<int>(query.size()));
    CHECK(std::wstring{query.data()} == L"two");
    CHECK(::GetFocus() == edit);
    CHECK(window.selected_text() == L"two");
    ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(window.selected_text() == L"Two");
    ::SendMessageW(edit, WM_KEYDOWN, VK_F3, 0);
    CHECK(window.selected_text() == L"TWO");
    ::SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
    CHECK(window.selected_text() == L"two");  // starts again
    press(window, VK_F3, VK_SHIFT);
    CHECK(window.selected_text() == L"TWO");

    ::SetWindowTextW(edit, L"nothing");
    CHECK(window.selected_text().empty());
    ::SetWindowTextW(edit, L"THREE");
    CHECK(window.selected_text() == L"three");
    CHECK(press(window, VK_ESCAPE));
    CHECK(search_edit(window) == nullptr);
    CHECK(::GetFocus() == window.handle());
    CHECK(window.selected_text() == L"three");
    CHECK(press(window, VK_F3));  // searches for the last text again
    CHECK(search_edit(window) != nullptr);
    CHECK(window.selected_text() == L"three");
    press(window, VK_ESCAPE);
}

void repaint(const PreviewWindow& window)
{
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
}

void test_table_view(PreviewWindow& window)
{
    std::string csv = "name,\"long name, quoted\",number\n";
    for (int i = 1; i <= 2000; ++i) {
        csv += "row " + std::to_string(i) + ",x," + std::to_string(i) + "\n";
    }
    window.show(preview_of(L"a.csv", csv));
    repaint(window);
    const auto click = [&window](int x, int y) {
        ::SendMessageW(window.handle(), WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(x, y));
        ::SendMessageW(window.handle(), WM_LBUTTONUP, 0, MAKELPARAM(x, y));
        return window.selected_text();
    };
    CHECK(click(70, 10) == L"name");
    CHECK(click(60, 35) == L"row");
    press(window, VK_NEXT);
    press(window, VK_NEXT);
    repaint(window);
    CHECK(click(70, 10) == L"name");  // stays in place
    CHECK(press(window, 'F', VK_CONTROL));
    ::SetWindowTextW(search_edit(window), L"row 1999");
    repaint(window);
    CHECK(window.selected_text() == L"row 1999");
    CHECK(::GetScrollPos(window.handle(), SB_VERT) > 10'000);
    press(window, VK_ESCAPE);
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"name\tlong name, quoted\tnumber\r\nrow 1\tx\t1\r\n"));
    CHECK(press(window, 'S'));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"name,\"long name"));
}

void test_outline_panel(PreviewWindow& window)
{
    const auto list = [&window] {
        const HWND panel = ::FindWindowExW(window.handle(), nullptr, L"PreviewerOutline", nullptr);
        return panel != nullptr ? ::FindWindowExW(panel, nullptr, L"LISTBOX", nullptr) : nullptr;
    };
    const auto choose = [&list](WPARAM index) {
        ::SendMessageW(list(), LB_SETCURSEL, index, 0);
        ::SendMessageW(::GetParent(list()), WM_COMMAND, MAKEWPARAM(0, LBN_SELCHANGE), 0);
    };
    std::string markdown = "## One\n";
    for (int i = 0; i < 200; ++i) {
        markdown += "\ntext\n";
    }
    markdown += "\n### Two\n" + markdown;
    window.show(preview_of(L"a.md", markdown));
    CHECK(press(window, 'O'));
    CHECK(list() != nullptr);
    CHECK(::GetFocus() == list());
    CHECK(::SendMessageW(list(), LB_GETCOUNT, 0, 0) == 3);
    CHECK(::SendMessageW(list(), LB_GETITEMDATA, 1, 0) == 1);
    choose(1);
    const int two = ::GetScrollPos(window.handle(), SB_VERT);
    CHECK(two > 1000);
    CHECK(press(window, 'S'));  // the source has the same headings
    CHECK(::SendMessageW(list(), LB_GETCOUNT, 0, 0) == 3);
    choose(2);
    CHECK(::GetScrollPos(window.handle(), SB_VERT) > 1000);
    CHECK(press(window, VK_ESCAPE));
    CHECK(list() == nullptr);
    CHECK(::GetFocus() == window.handle());
    window.show(preview_of(L"a.cpp", "int a;"));
    CHECK(press(window, 'O'));
    choose(0);  // "(nothing found)"
    window.show(preview_of(L"a.txt", "text"));
    CHECK(list() == nullptr);
    CHECK(!press(window, 'O'));
}

void test_source_view(PreviewWindow& window)
{
    const auto scroll_position = [&window] { return ::GetScrollPos(window.handle(), SB_VERT); };
    std::string markdown = "# Title\n";
    for (int i = 0; i < 300; ++i) {
        markdown += "\nline *" + std::to_string(i) + "*\n";
    }
    window.show(preview_of(L"a.md", markdown));
    press(window, VK_NEXT);
    press(window, VK_NEXT);
    const int formatted = scroll_position();
    CHECK(formatted > 0);
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == 0);
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"# Title\r\n"));
    press(window, VK_NEXT);
    const int source = scroll_position();
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == formatted);
    CHECK(window.selected_text().empty());
    CHECK(press(window, 'S'));
    CHECK(scroll_position() == source);

    window.show(preview_of(L"a.svg", "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'><rect/></svg>"));
    CHECK(!press(window, 'F', VK_CONTROL));
    CHECK(!press(window, 'A', VK_CONTROL));
    CHECK(press(window, 'S'));
    CHECK(press(window, 'F', VK_CONTROL));
    CHECK(press(window, 'S'));  // no text to search in: closes the search box
    CHECK(search_edit(window) == nullptr);
    window.show(preview_of(L"a.json", "[{\"a\":\"" + std::string(100, 'x') + "\"}]"));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"[\r\n  {\r\n    \"a\": \"xx"));
    CHECK(press(window, 'S'));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"[{\"a\":\"xx"));
    window.show(preview_of(L"a.bin", "MZ\0\1\2\3\4\5\6"s));
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"4D 5A 00 01 02 03 04 05  06 "));
    CHECK(!press(window, 'S'));
    window.show(preview_of(L"a.psd", "not an image"));  // shows the bytes
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text().starts_with(L"6E 6F 74"));
    for (const auto* name : {L"a.qoi", L"a.bin", L"a.svg", L"a.csv", L"a.c"}) {
        const auto empty = preview_of(name, "");  // a message, not a dump without bytes
        CHECK(empty.view && empty.view->text().empty());
        CHECK(!empty.make_source);
    }
    window.show(preview_of(L"a.c", "int a;"));
    CHECK(!press(window, 'S'));
}

// Opens the menu and presses the letter of a command. A timer closes a menu that stays open.
void choose_in_menu(PreviewWindow& window, wchar_t letter)
{
    const auto timer = ::SetTimer(nullptr, 0, 2000, [](HWND, UINT, UINT_PTR, DWORD) { ::EndMenu(); });
    ::PostMessageW(window.handle(), WM_CHAR, static_cast<WPARAM>(letter), 0);
    ::SendMessageW(window.handle(), WM_CONTEXTMENU, 0, MAKELPARAM(-1, -1));
    ::KillTimer(nullptr, timer);
    ::EndMenu();
}

// Draws in the background and fails after a while.
class FailingView final : public DocumentView {
public:
    void attach_device(ID2D1RenderTarget&, const BrushSet&, const Theme&) override {}
    void detach_device() noexcept override {}
    double layout(float, float, double y) override { return y; }
    [[nodiscard]] DocumentSize size() const noexcept override { return {}; }
    void prepare(const Viewport&) override {}
    void paint(ID2D1RenderTarget&, const Viewport&, const Highlights&) const override {}
    [[nodiscard]] bool is_busy() const noexcept override { return true; }
    Progress poll() override { return ++polls_ < 5 ? Progress::none : Progress::failed; }

private:
    int polls_ = 0;
};

// A view that fails gives way to the source.
void test_late_fonts(HWND parent)
{
    const auto graphics = std::make_shared<Graphics>();
    const auto wait = [](std::chrono::milliseconds time) {
        MSG message{};
        for (const auto stop = std::chrono::steady_clock::now() + time; std::chrono::steady_clock::now() < stop;) {
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
                ::DispatchMessageW(&message);
            }
            ::Sleep(1);
        }
    };
    int loads = 0;
    const auto load = [&loads] {
        ++loads;
        return preview_of(L"a.txt", "late text");
    };
    const auto open = [&] {
        auto window = std::make_unique<PreviewWindow>(parent, RECT{0, 0, 600, 400}, graphics,
                                                      make_theme(RGB(255, 255, 255)));
        window->show_later(load);
        return window;
    };
    const auto is_loaded = [](const PreviewWindow& window) {
        return ::SendMessageW(window.handle(), PreviewWindow::is_loaded, 0, 0) == 1;
    };
    const auto still_open = open();
    auto window = open();
    CHECK(!press(*window, VK_DOWN) && !press(*window, 'F', VK_CONTROL) && !press(*window, 'S'));
    window->set_theme(make_theme(RGB(0, 0, 0)));
    window->set_bounds(RECT{0, 0, 300, 200});
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 0 && !is_loaded(*window));
    window.reset();  // closed before anything was shown
    graphics->load_fonts();
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 1 && is_loaded(*still_open));
    window = open();
    window->show(preview_of(L"b.txt", "other"));  // replaces what was waiting
    wait(std::chrono::milliseconds{50});
    CHECK(loads == 1);
    press(*window, 'A', VK_CONTROL);
    CHECK(window->selected_text() == L"other");
}

void test_settings(HWND parent)
{
    constexpr wchar_t key[] = L"Software\\PreviewerTest-Settings";
    const auto open = [&] {
        return std::make_unique<PreviewWindow>(parent, RECT{0, 0, 600, 400}, Graphics::shared(),
                                               make_theme(RGB(255, 255, 255)), Settings{key});
    };
    CHECK(Settings{}.zoom() == 1.0F && !Settings{}.dark_canvas());
    auto window = open();
    window->show(preview_of(L"a.md", "# A"));
    CHECK(window->zoom() == 1.0F);
    press(*window, VK_ADD, VK_CONTROL);
    window = open();
    window->show(preview_of(L"b.txt", "text"));
    CHECK(window->zoom() > 1.09F && window->zoom() < 1.11F);
    // Pictures start as large as the window and do not change the zoom of text.
    window->show(preview_of(L"a.svg", "<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>"));
    CHECK(window->zoom() == 1.0F);
    press(*window, VK_ADD, VK_CONTROL);
    CHECK(press(*window, 'B'));
    CHECK(Settings{key}.dark_canvas());
    CHECK(press(*window, 'S'));
    CHECK(window->zoom() > 1.09F && window->zoom() < 1.11F);
    CHECK(!press(*window, 'B'));
    press(*window, '0', VK_CONTROL);
    CHECK(Settings{key}.zoom() == 1.0F);
    Settings{key}.set_zoom(5000.0F);
    window->show(preview_of(L"b.txt", "text"));
    CHECK(window->zoom() == 8.0F);
    window.reset();
    CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, key) == ERROR_SUCCESS);
}

void test_failing_view(PreviewWindow& window)
{
    window.show(Preview{.view = std::make_unique<FailingView>(), .make_source = [] {
                            return make_text_view(L"source", Language::html, false, Graphics::shared());
                        }});
    const auto select_all = [&window] {
        hold_key(VK_CONTROL, true);
        window.handle_key(L'A');
        hold_key(VK_CONTROL, false);
        return window.selected_text();
    };
    CHECK(select_all().empty());
    const auto start = std::chrono::steady_clock::now();
    while (select_all().empty() && std::chrono::steady_clock::now() - start < std::chrono::seconds{5}) {
        MSG message{};
        while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
            ::DispatchMessageW(&message);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(select_all() == L"source");
    window.handle_key(L'S');  // there is nothing to go back to
    CHECK(select_all() == L"source");
}

void test_context_menu(PreviewWindow& window)
{
    window.show(preview_of(L"a.md", "# Title"));
    choose_in_menu(window, L'C');  // nothing is selected, so the command is disabled
    choose_in_menu(window, L'A');
    CHECK(window.selected_text() == L"Title");
    choose_in_menu(window, L'C');
    CHECK(clipboard_text() == L"Title");
    choose_in_menu(window, L'F');
    CHECK(search_edit(window) != nullptr);
    choose_in_menu(window, L'S');
    press(window, 'A', VK_CONTROL);
    CHECK(window.selected_text() == L"# Title");

    MSG key{.hwnd = window.handle(), .message = WM_KEYDOWN, .wParam = VK_APPS};
    CHECK(window.translate(key));
    MSG posted{};
    CHECK(::PeekMessageW(&posted, window.handle(), WM_CONTEXTMENU, WM_CONTEXTMENU, PM_REMOVE) == FALSE);
    key.message = WM_KEYUP;
    CHECK(window.translate(key));
    CHECK(::PeekMessageW(&posted, window.handle(), WM_CONTEXTMENU, WM_CONTEXTMENU, PM_REMOVE) != FALSE);
}

void report_search_speed(PreviewWindow& window)
{
    std::string source;
    while (source.size() < 10'000'000) {
        source += "static const std::vector<int> values = compute(42, \"text\"); // note\n";
    }
    window.show(preview_of(L"a.cpp", source + "unique_name"));
    ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    press(window, 'F', VK_CONTROL);
    for (const wchar_t* query : {L"s", L"unique_name"}) {
        const auto start = std::chrono::steady_clock::now();
        ::SetWindowTextW(search_edit(window), query);
        ::RedrawWindow(window.handle(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        const std::chrono::duration<double, std::milli> time = std::chrono::steady_clock::now() - start;
        std::printf("Search for \"%ls\" in 10 MB: %.0f ms\n", query, time.count());
        CHECK(window.selected_text() == query);
    }
}

// Runs on a window station of its own: the user's clipboard, focus and screen stay as they are.
void test_window()
{
    const HWINSTA original = ::GetProcessWindowStation();
    const HWINSTA station = ::CreateWindowStationW(nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(station != nullptr);
    if (station == nullptr) {
        return;
    }
    CHECK(::SetProcessWindowStation(station) != FALSE);
    const HDESK desktop = ::CreateDesktopW(L"tests", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(desktop != nullptr);
    std::thread{[desktop] {
        CHECK(::SetThreadDesktop(desktop) != FALSE);
        const HRESULT result = guarded([] {
            const HWND parent = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP | WS_VISIBLE, 0, 0, 600, 400, nullptr,
                                                  nullptr, nullptr, nullptr);
            CHECK(parent != nullptr);
            hold_key(VK_SHIFT, false);
            {
                PreviewWindow window{parent, RECT{0, 0, 600, 400}, Graphics::shared(), make_theme(RGB(255, 255, 255))};
                test_selection(window);
                test_search_box(window);
                test_source_view(window);
                test_table_view(window);
                test_outline_panel(window);
                test_failing_view(window);
                test_context_menu(window);
                report_search_speed(window);
            }
            test_settings(parent);
            test_late_fonts(parent);
            ::DestroyWindow(parent);
        });
        CHECK(SUCCEEDED(result));
    }}.join();
    Graphics::release_shared();
    ::SetProcessWindowStation(original);
    ::CloseDesktop(desktop);
    ::CloseWindowStation(station);
}

// Random input built from fragments that matter to the lexers and parsers.
// A block of VS_VERSIONINFO.
[[nodiscard]] std::string version_block(std::wstring_view name, std::string value, int type, const std::string& children = {})
{
    const auto align = [](std::string& bytes) { bytes.resize((bytes.size() + 3) / 4 * 4); };
    const auto length = static_cast<std::uint32_t>(type == 1 ? value.size() / 2 : value.size());
    std::string block = little(0, 2) + little(length, 2) + little(static_cast<std::uint32_t>(type), 2) +
                        std::string{reinterpret_cast<const char*>(name.data()), name.size() * 2} + "\0\0"s;
    align(block);
    block += value;
    align(block);
    block += children;
    block.replace(0, 2, little(static_cast<std::uint32_t>(block.size()), 2));
    align(block);
    return block;
}

[[nodiscard]] std::string wide(std::wstring_view text)
{
    return std::string{reinterpret_cast<const char*>(text.data()), text.size() * 2} + "\0\0"s;
}

// A console program with one section, at address 0x1000 in memory and 0x400 in the file.
[[nodiscard]] std::string program_bytes(bool is_64_bit, bool reproducible = false)
{
    std::string file(0x400 + 0x800, '\0');
    const auto put = [&file](std::size_t place, const std::string& bytes) { file.replace(place, bytes.size(), bytes); };
    const auto put_section = [&](std::size_t place, const std::string& bytes) { put(0x400 + place, bytes); };
    const std::uint32_t optional_size = is_64_bit ? 240 : 224;
    put(0, "MZ");
    put(0x3C, little(0x80));
    put(0x80, "PE\0\0"s + little(is_64_bit ? 0x8664 : 0x14C, 2) + little(1, 2) + little(1'000'000'000) + little(0) + little(0) +
                  little(optional_size, 2) + little(2, 2));
    constexpr std::size_t optional = 0x98;
    put(optional, little(is_64_bit ? 0x20B : 0x10B, 2) + "\x0E\x05"s);
    put(optional + 48, little(6, 2) + little(1, 2));
    put(optional + 60, little(0x400));
    put(optional + 68, little(3, 2) + little(0x4160, 2));
    const std::size_t directories = optional + (is_64_bit ? 112 : 96);
    put(directories - 4, little(16));
    put(directories, little(0x1180) + little(0x80));               // exports
    put(directories + 8, little(0x1000) + little(40));             // imports
    put(directories + 2 * 8, little(0x1200) + little(0x100));      // resources
    put(directories + 6 * 8, little(reproducible ? 0x12C0 : 0) + little(28));
    put(optional + optional_size, ".all\0\0\0\0"s + little(0x900) + little(0x1000) + little(0x800) + little(0x400) +
                                      std::string(12, '\0') + little(0x60000020));

    const auto address = [is_64_bit](std::uint32_t value, bool by_number = false) {
        return is_64_bit ? little(value) + little(by_number ? 0x80000000 : 0) : little(by_number ? value | 0x80000000 : value);
    };
    put_section(0, little(0x1100) + little(0) + little(0) + little(0x1140) + little(0x1100));
    put_section(0x100, address(0x1160) + address(12, true));
    put_section(0x140, "KERNEL32.dll");
    put_section(0x160, "\0\0ExitProcess"s);

    put_section(0x190, little(5) + little(3) + little(1) + little(0x11C0) + little(0x11D0) + little(0x11D4));
    put_section(0x1C0, little(0x1300) + little(0) + little(0x11E0));  // the second number is not used
    put_section(0x1D0, little(0x11D8));
    put_section(0x1D8, "run");
    put_section(0x1E0, "OTHER.go");

    const auto folder = [](std::uint32_t entries) { return std::string(14, '\0') + little(entries, 2); };
    put_section(0x200, folder(2) + little(3) + little(0x80000040) + little(16) + little(0x80000060));
    put_section(0x240, folder(7));
    put_section(0x260, folder(1) + little(1) + little(0x80000080));
    put_section(0x280, folder(1) + little(1033) + little(0xA0));
    put_section(0x2C0, std::string(12, '\0') + little(16));

    const std::string fixed = little(0xFEEF04BD) + little(0x10000) + little(0x10002) + little(0x30004) + std::string(36, '\0');
    const std::string texts = version_block(L"FileDescription", wide(L"Test \x202E program"), 1) +
                              version_block(L"CompanyName", wide(L"Someone"), 1);
    const std::string version = version_block(L"VS_VERSION_INFO", fixed, 0,
                                              version_block(L"StringFileInfo", {}, 1, version_block(L"040904b0", {}, 1, texts)));
    put_section(0x2A0, little(0x1300) + little(static_cast<std::uint32_t>(version.size())));
    put_section(0x300, version);
    return file;
}

[[nodiscard]] std::optional<ProgramFile> program_of(const std::string& bytes)
{
    MemorySource source{std::as_bytes(std::span{bytes})};
    return read_program(source);
}

[[nodiscard]] std::wstring property_of(const std::vector<ProgramProperty>& properties, std::wstring_view name)
{
    const auto found = std::ranges::find(properties, name, &ProgramProperty::name);
    return found == properties.end() ? L"" : found->value;
}

void test_programs()
{
    for (const bool is_64_bit : {true, false}) {
        const auto program = program_of(program_bytes(is_64_bit));
        CHECK(program.has_value());
        if (!program) {
            continue;
        }
        const auto general = [&program](std::wstring_view name) { return property_of(program->properties, name); };
        CHECK(program->title == L"Test   program");  // without the character that changes the direction
        CHECK(general(L"Type") == L"Console program");
        CHECK(general(L"Processor") == (is_64_bit ? L"x64 (64-bit)" : L"x86 (32-bit)"));
        CHECK(general(L"Company") == L"Someone");
        CHECK(general(L"File version") == L"1.2.3.4");
        CHECK(general(L"Size") == L"3,072 bytes");
        CHECK(general(L"Built") == L"2001-09-09 01:46 UTC");
        CHECK(general(L"Linker version") == L"14.05");
        CHECK(general(L"Needs at least") == L"Windows 7 (6.1)");
        CHECK(general(L"Digital signature") == L"None in the file");
        CHECK(program->protection.at(0).value == (is_64_bit ? L"Yes, 64-bit" : L"Yes"));
        CHECK(program->protection.at(1).value == L"Yes");
        CHECK(program->protection.at(2).value == L"Yes");
        CHECK(program->protection.at(3).value == L"No");

        CHECK(program->sections.size() == 1 && program->sections[0].name == L".all");
        CHECK(program->sections[0].memory_size == 0x900 && program->sections[0].file_size == 0x800);
        CHECK(program->sections[0].readable && program->sections[0].executable && !program->sections[0].writable);
        CHECK(program->imports.size() == 1 && program->imports[0].name == L"KERNEL32.dll");
        CHECK(program->imports[0].functions == (std::vector<std::wstring>{L"ExitProcess", L"#12"}));
        CHECK(program->exports.size() == 2);
        CHECK(program->exports[0].number == 5 && program->exports[0].name == L"run" && program->exports[0].forwarded.empty());
        CHECK(program->exports[1].number == 7 && program->exports[1].name.empty() && program->exports[1].forwarded == L"OTHER.go");
        CHECK(program->resources.size() == 2);
        CHECK(program->resources[0].type == L"Icon picture" && program->resources[0].count == 7);
        CHECK(program->resources[1].type == L"Version" && program->resources[1].count == 1);
    }
    const auto reproducible = program_of(program_bytes(true, true));
    CHECK(reproducible && property_of(reproducible->properties, L"Built") == L"Time not recorded");

    const Preview preview = preview_of(L"a.exe", program_bytes(true));
    CHECK(preview.view && preview.view->text().find(L"ExitProcess") != std::wstring::npos);
    CHECK(preview.make_source && preview.make_source()->text().starts_with(L"4D 5A"));
    CHECK(preview_of(L"a.exe", "not a program").view->text().starts_with(L"6E 6F"));  // shows the bytes
    CHECK(preview_of(L"a.dll", "MZ").view->text().starts_with(L"4D 5A"));

    // A real one: this program, read as Explorer gives it to the handler.
    std::array<wchar_t, 1024> path{};
    ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    ComPtr<IStream> stream;
    CHECK(SUCCEEDED(::SHCreateStreamOnFileEx(path.data(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &stream)));
    if (stream) {
        StreamSource source{*stream.Get()};
        const auto self = read_program(source);
        CHECK(self.has_value());
        CHECK(self && std::ranges::any_of(self->imports, [](const ImportedLibrary& library) {
            return ::_wcsicmp(library.name.c_str(), L"KERNEL32.dll") == 0 && library.functions.size() > 10;
        }));
    }
}

void test_recognition()
{
    const auto format_of = [](std::wstring_view name, const std::string& bytes) {
        MemorySource file{std::as_bytes(std::span{bytes})};
        return recognize_type(find_file_type(name).value(), file).format;
    };
    const std::string program = program_bytes(true);
    for (const auto* name : {L"a.dat", L"a.bin", L"a.txt", L"a.md", L"a.csv", L"a.svg", L"a.psd", L"a.exe"}) {
        CHECK(format_of(name, program) == &program_format);
    }
    for (const auto* name : {L"a.dat", L"a.cpp", L"a.exe", L"a.tga"}) {
        CHECK(format_of(name, "8BPS\0\1"s) == &image_format);
        CHECK(format_of(name, "qoif\0\0"s) == &image_format);
        CHECK(format_of(name, "DDS \x7C\0\0\0"s) == &image_format);
        CHECK(format_of(name, "\0\0\2 pixels TRUEVISION-XFILE.\0"s) == &image_format);
    }
    CHECK(format_of(L"a.dat", "MZ is how this text starts") == &source_format);
    CHECK(format_of(L"a.txt", "DDS is a format") == &source_format);
    CHECK(format_of(L"a.md", "8BPS and qoif are signatures") == &markdown_format);
    CHECK(format_of(L"a.dat", "MZ\0\1\2\3"s) == &source_format);  // not a whole header
    CHECK(format_of(L"a.dat", "\0\1\2\3"s) == &source_format);
    CHECK(format_of(L"a.dat", "") == &source_format);
    CHECK(format_of(L"a.exe", "plain text") == &program_format);  // open_file() shows the bytes
}

// Damage must neither break the reader nor make it slow.
void test_damaged_programs()
{
    const std::string whole = program_bytes(true);
    for (std::size_t length = 0; length < whole.size(); length += 7) {
        static_cast<void>(program_of(whole.substr(0, length)));
    }
    std::mt19937 random{4242};
    const std::array programs{whole, program_bytes(false), program_bytes(true, true), program_bytes(false, true)};
    constexpr std::array<unsigned char, 6> values{0, 1, 0x7F, 0x80, 0xFE, 0xFF};
    for (int round = 0; round < 10'000; ++round) {
        std::string damaged = programs[random() % programs.size()];
        for (auto count = 1 + random() % 8; count > 0; --count) {
            damaged[0x80 + random() % (damaged.size() - 0x80)] =
                static_cast<char>(random() % 2 == 0 ? values[random() % values.size()] : random());
        }
        const auto program = program_of(damaged);
        CHECK(!program || (program->exports.size() <= ProgramFile::max_entries && program->sections.size() <= 96));
        if (program && round % 200 == 0) {
            CHECK(!make_program_view(*program, Graphics::shared())->text().empty());
        }
    }

    // Lists without an end: each descriptor and each entry of the thunk is valid.
    std::string endless(std::size_t{1} << 20U, '\1');
    const std::string start = program_bytes(false);
    endless.replace(0, 0x400, start.substr(0, 0x400));
    endless.replace(0x98 + 224 + 8, 12, little(0x01010101) + little(0x1000) + little(0x01010101));
    const auto program = program_of(endless);
    CHECK(program && program->more_imports);
}

void test_random_input()
{
    constexpr auto fragments = std::to_array<std::wstring_view>({
        L"\"", L"'", L"`", L"${", L"{", L"}", L"/*", L"*/", L"//", L"/", L"\\", L"\n", L"\n\n", L"R\"x(", L")x\"",
        L"r#\"", L"\"#", L"#", L"<", L">", L"<!--", L"-->", L"<script>", L"</script>", L"<style>", L"</style>",
        L"<a b=", L"&amp;", L"&#x110000;", L"(", L")", L"[", L"]", L"](", L"![", L"**", L"_", L"~~", L"|", L"|--|",
        L"- ", L"1. ", L"> ", L"> [!NOTE]\n", L"    ", L"\t", L"```", L"a", L"if", L"0x", L"1.", L"'a", L"@", L":",
        L";", L"url(", L"data:image/png;base64,", L"[^1]", L"[^1]: ", L"\"\"\"", L"'''", L"@\"", L"\"@", L"$", L"$(", L"%", L"!", L"%~", L"<<", L"<<E\n", L"E\n",
        L"<#", L"#>", L"#[=[", L"]=]", L"--", L"-", L"=", L"---", L"  ", L": ", L": |\n", L"<![CDATA[", L"]]>",
        L"\xD83D\xDE00", L"\xD83D", L" ",
    });
    std::mt19937 random{12345};
    for (int round = 0; round < 20'000; ++round) {
        std::wstring text;
        for (auto length = random() % 40; length > 0; --length) {
            text += fragments[random() % fragments.size()];
        }
        static_cast<void>(lex(static_cast<Language>(random() % language_count), text));
        if (round % 20 == 0) {
            const auto view = make_text_view(text, static_cast<Language>(random() % language_count), false,
                                             Graphics::shared());
            for (std::size_t i = 0; i <= text.size(); ++i) {
                static_cast<void>(view->brackets_at(i));
            }
        }
        static_cast<void>(outline_of(static_cast<Language>(random() % language_count), text));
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
    // Assertions of the debug runtime must end the tests, not wait in a dialog.
    ::_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    for ([[maybe_unused]] const int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    test_decoding();
    test_streams();
    test_file_types();
    test_cpp();
    test_rust();
    test_scripts();
    test_css();
    test_html();
    test_csharp_java_go();
    test_script_languages();
    test_data_languages();
    test_markdown();
    test_svg();
    test_markdown_autolinks();
    test_svg_process();
    test_hostile_svg();
    test_svg_guard();
    test_images();
    test_thumbnails();
    test_registration();
    test_tables();
    test_json_format();
    test_hex_dump();
    test_outline();
    test_contrast_theme();
    test_css_colors();
    test_brackets();
    test_search();
    test_commands();
    test_page();
    test_window();
    test_programs();
    test_recognition();
    test_damaged_programs();
    test_random_input();
    report_speed();
    std::printf(failures == 0 ? "All tests passed\n" : "%d checks failed\n", failures);
    return failures == 0 ? 0 : 1;
}
