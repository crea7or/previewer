#pragma once
// What the fuzzers share. libFuzzer calls LLVMFuzzerTestOneInput() with one input after the other.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace previewer::fuzz {

// Bytes as text. The highest ones become surrogates, whole and broken, and other rare characters.
[[nodiscard]] inline std::wstring text_of(const std::uint8_t* data, std::size_t size)
{
    std::wstring text;
    text.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        text.push_back(static_cast<wchar_t>(data[i] < 0xF0 ? data[i] : 0xD7F0 + data[i] * 8));
    }
    return text;
}

// Ends the program, so that the fuzzer keeps the input.
inline void require(bool condition)
{
    if (!condition) {
        std::abort();
    }
}

}  // namespace previewer::fuzz
