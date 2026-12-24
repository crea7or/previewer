#pragma once
// Reads the properties of a Windows program (PE file). The program is only data here: it is
// never loaded or run.

#include "core/byte_source.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace previewer {

struct ProgramProperty {
    std::wstring name;
    std::wstring value;
};

struct ProgramSection {
    std::wstring name;
    std::uint32_t address = 0;
    std::uint32_t memory_size = 0;
    std::uint32_t file_size = 0;
    bool readable = false;
    bool writable = false;
    bool executable = false;
};

struct ImportedLibrary {
    std::wstring name;
    bool delayed = false;                 // loaded when a function is first called
    std::vector<std::wstring> functions;  // "#12" for one without a name
};

struct ExportedFunction {
    std::uint32_t number = 0;
    std::wstring name;       // may be empty
    std::wstring forwarded;  // the function of another library that is used instead
};

struct ProgramResource {
    std::wstring type;
    std::uint32_t count = 0;
};

struct ProgramFile {
    static constexpr std::size_t max_entries = 10'000;  // functions in each of the two lists
    static constexpr std::size_t max_read = std::size_t{16} << 20U;

    std::wstring title;  // the description, if there is one
    std::vector<ProgramProperty> properties;
    std::vector<ProgramProperty> protection;
    std::vector<ProgramSection> sections;
    std::vector<ImportedLibrary> imports;
    std::vector<ExportedFunction> exports;
    std::vector<ProgramResource> resources;
    bool more_imports = false;  // than are listed
    bool more_exports = false;
    bool is_incomplete = false;  // max_read was reached, so names and entries can be missing anywhere
};

// Looks only at the start of the headers.
[[nodiscard]] bool is_program(ByteSource& source);

// Returns nothing if this is not a PE file. What is damaged or missing is left out.
[[nodiscard]] std::optional<ProgramFile> read_program(ByteSource& source);

}  // namespace previewer
