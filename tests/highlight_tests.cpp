// Tests of lexers, outlines and brackets of the languages.

#include "tests/test.h"
#include "core/graphics.h"
#include "core/theme.h"
#include "highlight/css_color.h"
#include "highlight/lexer.h"
#include "highlight/outline.h"
#include "views/views.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

namespace previewer::tests {
namespace {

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

void test_build_files()
{
    using enum TokenKind;
    constexpr auto make = Language::makefile;
    CHECK(has(make, L"CC ?= gcc", L"CC", attribute));
    CHECK(has(make, L"A := b:c", L"A", attribute));
    CHECK(has(make, L"all: $(A) b # c", L"all", function));
    CHECK(has(make, L"all: $(A) b # c", L"$(A)", attribute));
    CHECK(has(make, L"all: $(A) b # c", L"# c", comment));
    CHECK(has(make, L"$(call f,$(x:y=z)): b", L"$(call f,$(x:y=z))", attribute));
    CHECK(has(make, L".PHONY: x", L".PHONY", constant));
    CHECK(has(make, L"  ifeq ($(A),b)", L"ifeq", keyword));
    CHECK(has(make, L"export A = 1", L"export", keyword) && has(make, L"export A = 1", L"A", attribute));
    CHECK(has(make, L"define: x", L"define", function));  // a target
    CHECK(has(make, L"\t@echo \"a $@ b\" $$x", L"$@", attribute));
    CHECK(has(make, L"\t@echo \"a $@ b\" $$x", L"$$x", attribute));
    CHECK(has(make, L"\techo a#b # c", L"# c", comment));
    CHECK(has(make, L"# a \\\nb: c", L"b: c", comment));
    CHECK(has(make, L"A = b \\\n c: d\ne: f", L"e", function));
    CHECK(!has(make, L"A = b \\\nc: d\ne: f", L"c", function));
    CHECK(has(make, L"A = $(b", L"$(b", attribute) && !has(make, L"\tif x: y", L"if", keyword));

    constexpr auto docker = Language::dockerfile;
    CHECK(has(docker, L"FROM a AS b", L"FROM", keyword) && has(docker, L"from a as b", L"as", keyword));
    CHECK(has(docker, L"ONBUILD RUN x", L"RUN", keyword) && !has(docker, L"RUN run", L"run", keyword));
    CHECK(has(docker, L"COPY --from=a b c", L"--from", attribute));
    CHECK(has(docker, L"ENV A=\"b $C\" 80", L"$C", attribute) && has(docker, L"EXPOSE 80", L"80", number));
    CHECK(has(docker, L"RUN a \\\n # b\n && env\nUSER c", L"# b", comment));
    CHECK(!has(docker, L"RUN a \\\nenv b\nUSER c", L"env", keyword));
    CHECK(has(docker, L"RUN a \\\n # b\n && env\nUSER c", L"USER", keyword));

    constexpr auto patterns = Language::patterns;
    CHECK(has(patterns, L"# a\n!b", L"# a", comment) && has(patterns, L"# a\n!b", L"!", keyword));
    CHECK(!has(patterns, L"a #b", L"#b", comment));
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

    // Names in quotes are coloured differently from strings, but are text as well.
    const auto json = make_text_view(L"{\n\"}\": 1,\n'[': [2]\n}", Language::json, false, Graphics::shared());
    CHECK(json->brackets_at(0) == (BracketPair{0, 19}));
    CHECK(!json->brackets_at(3));
    CHECK(json->brackets_at(15) == (BracketPair{15, 17}));
    const auto script = make_text_view(L"{\ncat <<X\n}\nX\n}", Language::shell, false, Graphics::shared());
    CHECK(script->brackets_at(0) == (BracketPair{0, 14}));
}

void test_outline()
{
    const auto is = [](Language language, std::wstring_view text, std::wstring_view expected) {
        const std::wstring found = outline_of(language, text);
        if (found != expected) {
            report_failure(__FILE__, __LINE__, "outline");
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
    is(Language::markdown, L"# C#\n````text\n```\n# not this\n````\n   # F# #\n    # code\n<!--\n# hidden\n-->\n# #\n# Last", L"0 C#, 0 F#, 0 Last");
    is(Language::json, L"{\n/* \"old\": 1, } */\n'one': 1, two: {x: 2}, \"three\"\n: [], true: 1, 'a\"}': \"b\", // four: 4\nfive : 5}",
       L"0 one, 0 two, 0 three, 0 true, 0 a\"}, 0 five");
    is(Language::toml, L"a = [\n  [1, 2],\n  [\"x\"],\n[3],\n]\n[server]\n  [server.b] # c\n[[item]]", L"0 server, 0 server.b, 0 item");
    is(Language::shell, L"cat <<EOF\nfake() {\nEOF\nreal() { echo; }\ncat <<-'X'\n\tfake2() {\n\tX\nlast() { :; }", L"0 real, 0 last");
    is(Language::javascript, L"export const twice = x => x * 2", L"0 twice");
    is(Language::typescript, L"const a = 1\nconst twice = (x: number) => x * 2\n", L"0 twice");
    is(Language::go, L"package main\ntype Name string", L"0 Name");
    CHECK(!has_symbols(Language::plain));
}

// Lines and files made of one piece that looks like the start of something. Each of them took time
// proportional to the square of its length.
void test_hostile_repetition()
{
    struct Case {
        Language language;
        std::wstring_view start;
        std::wstring_view piece;
        std::wstring_view end = {};
    };
    constexpr std::size_t length = 200'000;
    const auto check = [](const Case& hostile, auto action) {
        std::wstring text{hostile.start};
        while (text.size() < length) {
            text += hostile.piece;
        }
        text += hostile.end;
        const auto start = std::chrono::steady_clock::now();
        action(text);
        const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
        CHECK(time.count() < 2.0);
        if (time.count() >= 2.0) {
            std::printf("Slow: language %d, \"%ls\"\n", static_cast<int>(hostile.language),
                        std::wstring{hostile.piece}.c_str());
        }
    };
    using enum Language;
    for (const Case& hostile : {Case{csharp, L"", L"@"}, Case{csharp, L"", L"$@"}, Case{cpp, L"", L"R\"\""},
                                Case{javascript, L"", L"/["}, Case{css, L"a{--x:", L":", L";}"},
                                Case{cmake, L"", L"$"}, Case{cmake, L"", L"$<"}, Case{shell, L"\"", L"$("},
                                Case{shell, L"", L"<< "}, Case{powershell, L"\"", L"$("}}) {
        check(hostile, [&](const std::wstring& text) { static_cast<void>(lex(hostile.language, text)); });
    }
    for (const Case& hostile : {Case{javascript, L"class A { x =", L"\n", L"1 }"}, Case{cpp, L"", L"template <"}}) {
        check(hostile, [&](const std::wstring& text) { static_cast<void>(find_symbols(hostile.language, text)); });
    }

    std::wstring ticks = L"x ";  // no two runs of the same length
    for (std::size_t run = 1; run <= 1000; ++run) {
        ticks += std::wstring(run, L'`') + L' ';
    }
    check(Case{markdown, ticks, L"y"}, [](const std::wstring& text) { static_cast<void>(lex(Language::markdown, text)); });

    // What stops such searches must not change ordinary code.
    CHECK(has(csharp, L"var @class = $@\"a\"\"b\";", L"$@\"a\"\"b\"", TokenKind::string));
    CHECK(has(cpp, L"R\"0123456789abcdef(x)0123456789abcdef\"", L"R\"0123456789abcdef(x)0123456789abcdef\"", TokenKind::string));
    CHECK(has(cmake, L"set(A $ENV{HOME}/x)", L"$ENV{HOME}", TokenKind::attribute));
    CHECK(!has(shell, L"echo $((1 << END))", L"END", TokenKind::string));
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

void run_highlight_tests()
{
    test_cpp();
    test_rust();
    test_scripts();
    test_css();
    test_html();
    test_csharp_java_go();
    test_script_languages();
    test_build_files();
    test_data_languages();
    test_outline();
    test_contrast_theme();
    test_css_colors();
    test_brackets();
    test_hostile_repetition();
    report_speed();
}

}  // namespace previewer::tests
