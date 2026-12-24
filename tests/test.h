#pragma once
// Unit and robustness tests. No framework: CHECK records a failure and goes on,
// REQUIRE stops.
// To add an area, write its file and its line in main.cpp and CMakeLists.txt.

#include "core/document_view.h"
#include "highlight/language.h"
#include "highlight/lexer.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                     \
            ::previewer::tests::report_failure(__FILE__, __LINE__, #condition); \
        }                                                                       \
    } while (false)

// For what the checks after it rely on: a failure ends the tests of this area.
#define REQUIRE(condition)                                                      \
    do {                                                                        \
        if (!(condition)) {                                                     \
            ::previewer::tests::report_failure(__FILE__, __LINE__, #condition); \
            throw ::previewer::tests::RequirementFailed{};                      \
        }                                                                       \
    } while (false)

namespace previewer::tests {

struct RequirementFailed {};

using namespace std::string_literals;

void report_failure(const char* file, int line, const char* condition);

[[nodiscard]] std::vector<std::byte> bytes_of(std::string_view text);

// Lexes a whole text and checks what every lexer promises.
[[nodiscard]] std::vector<Token> lex(Language language, std::wstring_view text);

// True if `part`, at its first occurrence, is exactly one token of this kind.
[[nodiscard]] bool has(Language language, std::wstring_view text, std::wstring_view part, TokenKind kind);

// The outline as "0 title, 1 title inside of it".
[[nodiscard]] std::wstring outline_of(Language language, std::wstring_view text);

[[nodiscard]] std::string little(std::uint32_t value, int bytes = 4);

[[nodiscard]] std::string wide(std::wstring_view text);

// A console program with one section, at address 0x1000 in memory and 0x400 in the file.
[[nodiscard]] std::string program_bytes(bool is_64_bit, bool reproducible = false);

[[nodiscard]] Preview preview_of(std::wstring_view name, std::string_view text);

}  // namespace previewer::tests
