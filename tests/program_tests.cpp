// Tests of programs and the recognition of files by content.

#include "tests/test.h"
#include "core/stream_source.h"
#include "formats/format.h"
#include "views/program_file.h"
#include "views/views.h"

#include <shlwapi.h>

#include <algorithm>
#include <array>
#include <random>
#include <string>
#include <vector>

namespace previewer::tests {
namespace {

[[nodiscard]] std::wstring property_of(const std::vector<ProgramProperty>& properties, std::wstring_view name)
{
    const auto found = std::ranges::find(properties, name, &ProgramProperty::name);
    return found == properties.end() ? L"" : found->value;
}

[[nodiscard]] std::optional<ProgramFile> program_of(const std::string& bytes)
{
    MemorySource source{std::as_bytes(std::span{bytes})};
    return read_program(source);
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
        REQUIRE(program->exports.size() == 2);
        CHECK(program->exports[0].number == 5 && program->exports[0].name == L"run" && program->exports[0].forwarded.empty());
        CHECK(program->exports[1].number == 7 && program->exports[1].name.empty() && program->exports[1].forwarded == L"OTHER.go");
        REQUIRE(program->resources.size() == 2);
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

// The names of the imported functions are so far apart that not all of them may be read.
void test_scattered_program()
{
    std::string bytes = program_bytes(true);
    const auto number_at = [&bytes](std::size_t offset) {
        DWORD value = 0;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    };
    const auto put = [&bytes](std::size_t offset, std::uint64_t value, std::size_t size) {
        std::memcpy(bytes.data() + offset, &value, size);
    };
    constexpr std::size_t count = 300;
    constexpr std::size_t distance = 64 * 1024;
    const std::size_t section = bytes.find(".all");
    REQUIRE(section != std::string::npos);
    const DWORD address = number_at(section + 12);
    const DWORD place = number_at(section + 20);
    const std::size_t directory = number_at(0x3C) + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) +
                                  offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory) + sizeof(IMAGE_DATA_DIRECTORY);
    const std::size_t library = number_at(directory) - address + place;
    const std::size_t list = bytes.size();
    bytes.resize(list + (count + 1) * distance);
    put(section + 8, bytes.size() - place, sizeof(DWORD));
    put(section + 16, bytes.size() - place, sizeof(DWORD));
    put(library, list - place + address, sizeof(DWORD));
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t name = list + (i + 1) * distance;
        put(list + i * sizeof(std::uint64_t), name - place + address, sizeof(std::uint64_t));
        bytes.replace(name + sizeof(WORD), 3, "run");
    }
    const auto program = program_of(bytes);
    REQUIRE(program.has_value() && !program->imports.empty());
    CHECK(program->imports[0].functions.size() == count);
    CHECK(program->imports[0].functions.front() == L"run" && program->imports[0].functions.back().empty());
    CHECK(program->is_incomplete);
    CHECK(preview_of(L"a.exe", bytes).view->text().find(L"too large") != std::wstring::npos);
    CHECK(!program_of(program_bytes(true))->is_incomplete);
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
    CHECK(format_of(L"a.dat", "\0\0\2 pixels of an older TGA"s) != &image_format);  // looks like anything else
    CHECK(format_of(L"a.tga", "\0\0\2 pixels of an older TGA"s) == &image_format);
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

}  // namespace

void run_program_tests()
{
    test_programs();
    test_scattered_program();
    test_recognition();
    test_damaged_programs();
}

}  // namespace previewer::tests
