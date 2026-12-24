// Every number in the file may be wrong. All reading goes through FileReader, which checks the
// bounds and stops after ProgramFile::max_read bytes; every loop has a limit of its own.

#include "views/program_file.h"

#include "core/win.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <limits>
#include <map>
#include <span>
#include <string_view>
#include <type_traits>

namespace previewer {
namespace {

constexpr std::size_t max_sections = 96;  // what Windows accepts
constexpr std::size_t max_libraries = 2'000;
constexpr std::size_t max_name = 512;
constexpr std::size_t max_value = 1'024;
constexpr std::uint32_t max_names_by_number = 65'536;  // the numbers of exports have 16 bits
constexpr std::uint32_t max_resource_types = 256;
constexpr std::uint32_t max_debug_entries = 32;
constexpr std::uint32_t max_version_bytes = 64 * 1024;
constexpr std::uint32_t max_manifest_bytes = 256 * 1024;

// Characters that could hide or reorder the rest of a line.
[[nodiscard]] constexpr bool is_unwanted(wchar_t ch) noexcept
{
    return ch < L' ' || (ch >= 0x7F && ch <= 0x9F) || (ch >= 0x200B && ch <= 0x200F) || (ch >= 0x2028 && ch <= 0x202E) ||
           (ch >= 0x2060 && ch <= 0x206F) || ch == 0xFEFF;
}

[[nodiscard]] std::wstring clean(std::wstring_view text, std::size_t longest)
{
    const bool cut = text.size() > longest;
    std::wstring result{text.substr(0, longest)};
    std::ranges::replace_if(result, is_unwanted, L' ');
    const auto first = result.find_first_not_of(L' ');
    if (first == std::wstring::npos) {
        return {};
    }
    result = result.substr(first, result.find_last_not_of(L' ') - first + 1);
    return cut ? result + L'\x2026' : result;
}

[[nodiscard]] std::wstring from_utf8(std::string_view text)
{
    const int size = static_cast<int>(text.size());  // at most a few kilobytes
    std::wstring wide(static_cast<std::size_t>(::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), size, wide.data(), static_cast<int>(wide.size()));
    return wide;
}

[[nodiscard]] std::wstring two_digits(unsigned value)
{
    return (value < 10 ? L"0" : L"") + std::to_wstring(value);
}

[[nodiscard]] std::wstring grouped(std::uint64_t value)
{
    std::wstring text = std::to_wstring(value);
    for (std::size_t place = text.size(); place > 3;) {
        place -= 3;
        text.insert(place, 1, L',');
    }
    return text;
}

// Keeps what was read, since names lie close together and each request to Explorer takes time.
class FileReader {
public:
    explicit FileReader(ByteSource& source) noexcept : source_{&source} {}

    [[nodiscard]] std::optional<std::uint64_t> size() const noexcept { return source_->size(); }

    // Returns the number of bytes that are there.
    std::size_t copy(std::uint64_t offset, std::span<std::byte> target)
    {
        const std::uint64_t end = size().value_or(std::numeric_limits<std::uint64_t>::max());
        std::size_t done = 0;
        while (done < target.size() && offset + done < end) {
            const std::vector<std::byte>& page = page_at((offset + done) / page_size);
            const auto start = static_cast<std::size_t>((offset + done) % page_size);
            if (start >= page.size()) {
                break;
            }
            const std::size_t count = std::min(page.size() - start, target.size() - done);
            std::memcpy(target.data() + done, page.data() + start, count);
            done += count;
        }
        return done;
    }

    template <typename Value>
    [[nodiscard]] std::optional<Value> get(std::uint64_t offset)
    {
        static_assert(std::is_trivially_copyable_v<Value>);
        Value value{};
        const auto bytes = std::as_writable_bytes(std::span{&value, 1});
        return copy(offset, bytes) == bytes.size() ? std::optional{value} : std::nullopt;
    }

    [[nodiscard]] std::vector<std::byte> bytes(std::uint64_t offset, std::size_t count)
    {
        std::vector<std::byte> result(count);
        result.resize(copy(offset, result));
        return result;
    }

    // Text that ends with a zero, or after `longest` characters.
    [[nodiscard]] std::string text(std::uint64_t offset, std::size_t longest)
    {
        std::array<char, 64> part{};
        std::string result;
        while (result.size() < longest) {
            const std::size_t count = copy(offset + result.size(), std::as_writable_bytes(std::span{part}));
            const std::string_view found{part.data(), count};
            const auto end = found.find('\0');
            result += found.substr(0, end);
            if (end != std::string_view::npos || count < part.size()) {
                break;
            }
        }
        result.resize(std::min(result.size(), longest));
        return result;
    }

    // True if something was asked for after the last page that may be read.
    [[nodiscard]] bool is_exhausted() const noexcept { return is_exhausted_; }

private:
    static constexpr std::size_t page_size = 64 * 1024;

    [[nodiscard]] const std::vector<std::byte>& page_at(std::uint64_t index)
    {
        if (const auto found = pages_.find(index); found != pages_.end()) {
            return found->second;
        }
        if (pages_.size() >= ProgramFile::max_read / page_size) {
            is_exhausted_ = true;
            return nothing_;
        }
        std::vector<std::byte> page(page_size);
        page.resize(source_->read(index * page_size, page));
        return pages_.emplace(index, std::move(page)).first->second;
    }

    ByteSource* source_;
    bool is_exhausted_ = false;
    std::map<std::uint64_t, std::vector<std::byte>> pages_;
    const std::vector<std::byte> nothing_;
};

// --- version information ---------------------------------------------------

// A length, a name and a value, then more of the same: the format of VS_VERSIONINFO.
struct VersionBlock {
    std::wstring name;
    std::span<const std::byte> value;
    std::span<const std::byte> children;
};

[[nodiscard]] std::uint16_t word_at(std::span<const std::byte> bytes, std::size_t offset) noexcept
{
    return offset + 2 <= bytes.size() ? static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[offset]) |
                                                                   std::to_integer<unsigned>(bytes[offset + 1]) << 8U)
                                      : std::uint16_t{0};
}

[[nodiscard]] constexpr std::size_t aligned(std::size_t offset) noexcept { return (offset + 3) & ~std::size_t{3}; }

[[nodiscard]] std::wstring text_at(std::span<const std::byte> bytes, std::size_t offset)
{
    std::wstring text;
    for (; offset + 2 <= bytes.size(); offset += 2) {
        const wchar_t ch = word_at(bytes, offset);
        if (ch == L'\0') {
            break;
        }
        text += ch;
    }
    return text;
}

// Takes the first block off `bytes`.
[[nodiscard]] std::optional<VersionBlock> next_block(std::span<const std::byte>& bytes)
{
    constexpr std::size_t header = 6;
    const std::size_t length = std::min<std::size_t>(word_at(bytes, 0), bytes.size());
    if (length < header) {
        return std::nullopt;
    }
    const auto block = bytes.first(length);
    bytes = bytes.subspan(std::min(aligned(length), bytes.size()));

    VersionBlock result{.name = text_at(block, header)};
    const std::size_t value = std::min(aligned(header + (result.name.size() + 1) * 2), length);
    // The length counts characters for text, but some programs write bytes. Text ends with a zero anyway.
    const bool is_text = word_at(block, 4) == 1;
    const std::size_t value_length = is_text ? length - value : std::min<std::size_t>(word_at(block, 2), length - value);
    result.value = block.subspan(value, value_length);
    result.children = block.subspan(std::min(aligned(value + (is_text ? 0 : value_length)), length));
    return result;
}

struct VersionInfo {
    std::vector<ProgramProperty> texts;
    std::wstring number;

    [[nodiscard]] std::wstring text(std::wstring_view name) const
    {
        const auto found = std::ranges::find(texts, name, &ProgramProperty::name);
        return found == texts.end() ? std::wstring{} : found->value;
    }
};

[[nodiscard]] VersionInfo parse_version(std::span<const std::byte> bytes)
{
    VersionInfo info;
    const auto root = next_block(bytes);
    if (!root) {
        return info;
    }
    if (root->value.size() >= 16 && word_at(root->value, 0) == 0x04BD && word_at(root->value, 2) == 0xFEEF) {
        const auto part = [&root](std::size_t offset) { return std::to_wstring(word_at(root->value, offset)); };
        info.number = part(10) + L'.' + part(8) + L'.' + part(14) + L'.' + part(12);
    }
    auto groups = root->children;
    while (const auto group = next_block(groups)) {
        if (group->name != L"StringFileInfo") {
            continue;
        }
        auto tables = group->children;
        if (const auto table = next_block(tables)) {  // the first language
            auto texts = table->children;
            while (const auto text = next_block(texts)) {
                info.texts.push_back(ProgramProperty{text->name, clean(text_at(text->value, 0), max_value)});
            }
        }
        break;
    }
    return info;
}

// --- the file --------------------------------------------------------------

[[nodiscard]] std::wstring machine_name(std::uint16_t machine)
{
    switch (machine) {
    case IMAGE_FILE_MACHINE_I386: return L"x86 (32-bit)";
    case IMAGE_FILE_MACHINE_AMD64: return L"x64 (64-bit)";
    case IMAGE_FILE_MACHINE_ARM64: return L"ARM64 (64-bit)";
    case IMAGE_FILE_MACHINE_ARM:
    case IMAGE_FILE_MACHINE_THUMB:
    case IMAGE_FILE_MACHINE_ARMNT: return L"ARM (32-bit)";
    case IMAGE_FILE_MACHINE_IA64: return L"Itanium (64-bit)";
    case IMAGE_FILE_MACHINE_EBC: return L"EFI byte code";
    case 0x5064: return L"RISC-V (64-bit)";
    default: return L"Unknown (" + std::to_wstring(machine) + L")";
    }
}

[[nodiscard]] std::wstring windows_name(unsigned major, unsigned minor)
{
    struct Name {
        unsigned major;
        unsigned minor;
        const wchar_t* name;
    };
    constexpr std::array<Name, 7> names{{{5, 1, L"Windows XP"},
                                         {5, 2, L"Windows Server 2003"},
                                         {6, 0, L"Windows Vista"},
                                         {6, 1, L"Windows 7"},
                                         {6, 2, L"Windows 8"},
                                         {6, 3, L"Windows 8.1"},
                                         {10, 0, L"Windows 10"}}};
    const std::wstring number = std::to_wstring(major) + L'.' + std::to_wstring(minor);
    const auto found =
        std::ranges::find_if(names, [&](const Name& name) { return name.major == major && name.minor == minor; });
    return found == names.end() ? number : std::wstring{found->name} + L" (" + number + L")";
}

[[nodiscard]] std::wstring resource_name(std::uint32_t id)
{
    struct Name {
        std::uint32_t id;
        const wchar_t* name;
    };
    constexpr auto names = std::to_array<Name>({{1, L"Cursor picture"},
                                                {2, L"Bitmap"},
                                                {3, L"Icon picture"},
                                                {4, L"Menu"},
                                                {5, L"Dialog"},
                                                {6, L"String table"},
                                                {7, L"Font directory"},
                                                {8, L"Font"},
                                                {9, L"Keyboard shortcuts"},
                                                {10, L"Data"},
                                                {11, L"Message table"},
                                                {12, L"Cursor"},
                                                {14, L"Icon"},
                                                {16, L"Version"},
                                                {21, L"Animated cursor"},
                                                {22, L"Animated icon"},
                                                {23, L"HTML"},
                                                {24, L"Manifest"}});
    const auto found = std::ranges::find(names, id, &Name::id);
    return found == names.end() ? L"Type " + std::to_wstring(id) : found->name;
}

class ProgramReader {
public:
    explicit ProgramReader(ByteSource& source) noexcept : file_{source} {}

    [[nodiscard]] std::optional<ProgramFile> read()
    {
        if (!read_headers()) {
            return std::nullopt;
        }
        read_resources();
        read_debug_entries();
        describe();
        describe_protection();
        read_imports();
        read_delayed_imports();
        read_exports();
        program_.is_incomplete = file_.is_exhausted();
        return std::move(program_);
    }

    [[nodiscard]] bool read_headers()
    {
        const auto dos = file_.get<IMAGE_DOS_HEADER>(0);
        if (!dos || dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) {
            return false;
        }
        const auto start = static_cast<std::uint64_t>(dos->e_lfanew);
        const auto signature = file_.get<DWORD>(start);
        const auto header = file_.get<IMAGE_FILE_HEADER>(start + sizeof(DWORD));
        const std::uint64_t optional = start + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
        const auto magic = file_.get<WORD>(optional);
        if (!signature || *signature != IMAGE_NT_SIGNATURE || !header || !magic) {
            return false;
        }
        header_ = *header;
        const std::size_t size = header_.SizeOfOptionalHeader;
        if (*magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            is_64_bit_ = true;
            read_optional(file_.bytes(optional, std::min(size, sizeof(IMAGE_OPTIONAL_HEADER64))), optional_);
        } else if (*magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
            IMAGE_OPTIONAL_HEADER32 narrow{};
            read_optional(file_.bytes(optional, std::min(size, sizeof(narrow))), narrow);
            optional_.MajorLinkerVersion = narrow.MajorLinkerVersion;
            optional_.MinorLinkerVersion = narrow.MinorLinkerVersion;
            optional_.ImageBase = narrow.ImageBase;
            optional_.SizeOfHeaders = narrow.SizeOfHeaders;
            optional_.MajorSubsystemVersion = narrow.MajorSubsystemVersion;
            optional_.MinorSubsystemVersion = narrow.MinorSubsystemVersion;
            optional_.Subsystem = narrow.Subsystem;
            optional_.DllCharacteristics = narrow.DllCharacteristics;
            optional_.NumberOfRvaAndSizes = narrow.NumberOfRvaAndSizes;
            std::ranges::copy(narrow.DataDirectory, std::begin(optional_.DataDirectory));
        } else {
            return false;
        }
        for (std::size_t i = 0; i < std::min<std::size_t>(header_.NumberOfSections, max_sections); ++i) {
            const auto section = file_.get<IMAGE_SECTION_HEADER>(optional + size + i * sizeof(IMAGE_SECTION_HEADER));
            if (!section) {
                break;
            }
            sections_.push_back(*section);
            add_section(*section);
        }
        return true;
    }

private:
    // The header may be shorter than the structure; the rest stays zero.
    template <typename Header>
    static void read_optional(const std::vector<std::byte>& bytes, Header& header) noexcept
    {
        std::memcpy(&header, bytes.data(), std::min(bytes.size(), sizeof(header)));
    }

    void add_section(const IMAGE_SECTION_HEADER& section)
    {
        const std::string_view name{reinterpret_cast<const char*>(section.Name), sizeof(section.Name)};
        program_.sections.push_back(ProgramSection{.name = clean(from_utf8(name.substr(0, name.find('\0'))), max_name),
                                                   .address = section.VirtualAddress,
                                                   .memory_size = section.Misc.VirtualSize,
                                                   .file_size = section.SizeOfRawData,
                                                   .readable = (section.Characteristics & IMAGE_SCN_MEM_READ) != 0,
                                                   .writable = (section.Characteristics & IMAGE_SCN_MEM_WRITE) != 0,
                                                   .executable = (section.Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0});
    }

    // Where an address in memory comes from in the file.
    [[nodiscard]] std::optional<std::uint64_t> offset_of(std::uint64_t address) const noexcept
    {
        for (const IMAGE_SECTION_HEADER& section : sections_) {
            if (address >= section.VirtualAddress && address - section.VirtualAddress < section.SizeOfRawData) {
                constexpr std::uint64_t sector = 512;  // Windows ignores the lower bits
                return section.PointerToRawData / sector * sector + (address - section.VirtualAddress);
            }
        }
        return address < optional_.SizeOfHeaders ? std::optional{address} : std::nullopt;
    }

    template <typename Value>
    [[nodiscard]] std::optional<Value> get(std::uint64_t address)
    {
        const auto offset = offset_of(address);
        return offset ? file_.get<Value>(*offset) : std::nullopt;
    }

    [[nodiscard]] std::wstring name_at(std::uint64_t address)
    {
        const auto offset = offset_of(address);
        return offset ? clean(from_utf8(file_.text(*offset, max_name + 1)), max_name) : std::wstring{};
    }

    [[nodiscard]] IMAGE_DATA_DIRECTORY directory(std::size_t index) const noexcept
    {
        return index < optional_.NumberOfRvaAndSizes ? std::span{optional_.DataDirectory}[index] : IMAGE_DATA_DIRECTORY{};
    }

    // --- resources ---------------------------------------------------------

    // Three levels: type, name, language. Positions are relative to the start of the first.
    void read_resources()
    {
        const std::uint64_t root = directory(IMAGE_DIRECTORY_ENTRY_RESOURCE).VirtualAddress;
        if (root == 0) {
            return;
        }
        const std::uint32_t types = std::min(entries_in(root), max_resource_types);
        for (std::uint32_t i = 0; i < types; ++i) {
            const auto type = entry_of(root, i);
            if (!type) {
                break;
            }
            if (type->DataIsDirectory == 0) {
                continue;
            }
            const std::uint64_t names = root + type->OffsetToDirectory;
            program_.resources.push_back(ProgramResource{resource_type(root, *type), entries_in(names)});
            if (type->NameIsString != 0) {
                continue;
            }
            if (type->Id == 16) {
                version_ = parse_version(first_resource(root, names, max_version_bytes));
            } else if (type->Id == 24) {
                manifest_ = first_resource(root, names, max_manifest_bytes);
            }
        }
    }

    [[nodiscard]] std::uint32_t entries_in(std::uint64_t address)
    {
        const auto folder = get<IMAGE_RESOURCE_DIRECTORY>(address);
        return folder ? std::uint32_t{folder->NumberOfNamedEntries} + folder->NumberOfIdEntries : 0;
    }

    [[nodiscard]] std::optional<IMAGE_RESOURCE_DIRECTORY_ENTRY> entry_of(std::uint64_t folder, std::uint32_t index)
    {
        return get<IMAGE_RESOURCE_DIRECTORY_ENTRY>(folder + sizeof(IMAGE_RESOURCE_DIRECTORY) +
                                                   index * sizeof(IMAGE_RESOURCE_DIRECTORY_ENTRY));
    }

    [[nodiscard]] std::wstring resource_type(std::uint64_t root, const IMAGE_RESOURCE_DIRECTORY_ENTRY& entry)
    {
        if (entry.NameIsString == 0) {
            return resource_name(entry.Id);
        }
        const std::uint64_t start = root + entry.NameOffset;
        const auto length = get<WORD>(start);
        const auto offset = offset_of(start + sizeof(WORD));
        if (!length || !offset) {
            return L"Unknown";
        }
        return clean(text_at(file_.bytes(*offset, std::min<std::size_t>(*length, max_name) * 2), 0), max_name);
    }

    [[nodiscard]] std::vector<std::byte> first_resource(std::uint64_t root, std::uint64_t names, std::uint32_t largest)
    {
        const auto name = entry_of(names, 0);
        if (entries_in(names) == 0 || !name || name->DataIsDirectory == 0) {
            return {};
        }
        const std::uint64_t languages = root + name->OffsetToDirectory;
        const auto language = entry_of(languages, 0);
        if (entries_in(languages) == 0 || !language || language->DataIsDirectory != 0) {
            return {};
        }
        const auto data = get<IMAGE_RESOURCE_DATA_ENTRY>(root + language->OffsetToData);
        const auto offset = data ? offset_of(data->OffsetToData) : std::nullopt;
        return offset ? file_.bytes(*offset, std::min<std::uint32_t>(data->Size, largest)) : std::vector<std::byte>{};
    }

    // --- general -----------------------------------------------------------

    void read_debug_entries()
    {
        const auto place = directory(IMAGE_DIRECTORY_ENTRY_DEBUG);
        const auto count = std::min<std::uint32_t>(place.Size / sizeof(IMAGE_DEBUG_DIRECTORY), max_debug_entries);
        for (std::uint32_t i = 0; place.VirtualAddress != 0 && i < count; ++i) {
            const auto entry = get<IMAGE_DEBUG_DIRECTORY>(place.VirtualAddress + std::uint64_t{i} * sizeof(IMAGE_DEBUG_DIRECTORY));
            if (!entry) {
                break;
            }
            switch (entry->Type) {
            case IMAGE_DEBUG_TYPE_CODEVIEW: {
                constexpr DWORD signature = 0x53445352;  // "RSDS", then an ID of 16 bytes and a number
                constexpr std::size_t header = 24;
                if (file_.get<DWORD>(entry->PointerToRawData) == signature && entry->SizeOfData > header) {
                    const std::size_t longest = std::min<std::size_t>(entry->SizeOfData - header, max_value);
                    debug_path_ = clean(from_utf8(file_.text(std::uint64_t{entry->PointerToRawData} + header, longest)), max_value);
                }
                break;
            }
            case IMAGE_DEBUG_TYPE_REPRO: is_reproducible_ = true; break;
            case IMAGE_DEBUG_TYPE_EX_DLLCHARACTERISTICS:
                has_shadow_stack_ = (file_.get<DWORD>(entry->PointerToRawData).value_or(0) &
                                     IMAGE_DLLCHARACTERISTICS_EX_CET_COMPAT) != 0;
                break;
            default: break;
            }
        }
    }

    void add(const wchar_t* name, std::wstring value)
    {
        if (!value.empty()) {
            program_.properties.push_back(ProgramProperty{name, std::move(value)});
        }
    }

    void describe()
    {
        const bool is_dotnet = directory(IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR).VirtualAddress != 0;
        program_.title = version_.text(L"FileDescription");
        add(L"Type", program_type() + (is_dotnet ? L", .NET" : L""));
        add(L"Processor", processor());
        add(L"Product", version_.text(L"ProductName"));
        add(L"Company", version_.text(L"CompanyName"));
        std::wstring version = version_.text(L"FileVersion");
        add(L"File version", version.empty() ? version_.number : std::move(version));
        add(L"Product version", version_.text(L"ProductVersion"));
        add(L"Copyright", version_.text(L"LegalCopyright"));
        add(L"Original file name", version_.text(L"OriginalFilename"));
        if (const auto size = file_.size()) {
            add(L"Size", grouped(*size) + L" bytes");
        }
        add(L"Built", build_time());
        add(L"Linker version",
            std::to_wstring(optional_.MajorLinkerVersion) + L'.' + two_digits(optional_.MinorLinkerVersion));
        if (!is_efi()) {
            add(L"Needs at least", windows_name(optional_.MajorSubsystemVersion, optional_.MinorSubsystemVersion));
        }
        add(L"Administrator rights", requested_rights());
        add(L".NET metadata version", dotnet_version());
        add(L"Debug information", debug_path_);
        const auto signature = directory(IMAGE_DIRECTORY_ENTRY_SECURITY);  // a place in the file, not an address
        const bool is_signed = signature.VirtualAddress != 0 && signature.Size != 0 &&
                               std::uint64_t{signature.VirtualAddress} + signature.Size <= file_.size().value_or(std::numeric_limits<std::uint64_t>::max());
        add(L"Digital signature", is_signed ? L"In the file. Previewer did not verify it." : L"None in the file");
    }

    [[nodiscard]] bool is_efi() const noexcept
    {
        return optional_.Subsystem >= IMAGE_SUBSYSTEM_EFI_APPLICATION && optional_.Subsystem <= IMAGE_SUBSYSTEM_EFI_ROM;
    }

    [[nodiscard]] std::wstring program_type() const
    {
        if ((header_.Characteristics & IMAGE_FILE_DLL) != 0) {
            return L"Library";
        }
        if (is_efi()) {
            return L"EFI program";
        }
        switch (optional_.Subsystem) {
        case IMAGE_SUBSYSTEM_NATIVE: return L"Driver or system program";
        case IMAGE_SUBSYSTEM_WINDOWS_GUI: return L"Window program";
        case IMAGE_SUBSYSTEM_WINDOWS_CUI: return L"Console program";
        default: return L"Program";
        }
    }

    [[nodiscard]] std::wstring processor()
    {
        const auto place = directory(IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR);
        if (header_.Machine == IMAGE_FILE_MACHINE_I386 && place.VirtualAddress != 0) {
            const auto dotnet = get<IMAGE_COR20_HEADER>(place.VirtualAddress);
            if (dotnet && (dotnet->Flags & COMIMAGE_FLAGS_ILONLY) != 0 && (dotnet->Flags & COMIMAGE_FLAGS_32BITREQUIRED) == 0) {
                return L"Any";
            }
        }
        return machine_name(header_.Machine);
    }

    [[nodiscard]] std::wstring build_time() const
    {
        using namespace std::chrono;
        const sys_seconds time{seconds{header_.TimeDateStamp}};
        // Some linkers write a checksum, so that the same source always gives the same file.
        if (is_reproducible_ || header_.TimeDateStamp == 0 || time > system_clock::now() + days{1}) {
            return L"Time not recorded";
        }
        const auto day = floor<days>(time);
        const year_month_day date{day};
        const hh_mm_ss clock{time - day};
        return std::to_wstring(static_cast<int>(date.year())) + L'-' + two_digits(static_cast<unsigned>(date.month())) +
               L'-' + two_digits(static_cast<unsigned>(date.day())) + L' ' +
               two_digits(static_cast<unsigned>(clock.hours().count())) + L':' +
               two_digits(static_cast<unsigned>(clock.minutes().count())) + L" UTC";
    }

    [[nodiscard]] std::wstring requested_rights() const
    {
        const std::string_view text{reinterpret_cast<const char*>(manifest_.data()), manifest_.size()};
        const auto element = text.find("requestedExecutionLevel");
        if (element == std::string_view::npos) {
            return {};
        }
        const auto tag = text.substr(element, text.find('>', element) - element);
        if (tag.find("requireAdministrator") != std::string_view::npos) {
            return L"Required";
        }
        if (tag.find("highestAvailable") != std::string_view::npos) {
            return L"Used if the user has them";
        }
        return tag.find("asInvoker") != std::string_view::npos ? L"Not required" : L"";
    }

    [[nodiscard]] std::wstring dotnet_version()
    {
        const auto place = directory(IMAGE_DIRECTORY_ENTRY_COM_DESCRIPTOR);
        const auto dotnet = place.VirtualAddress != 0 ? get<IMAGE_COR20_HEADER>(place.VirtualAddress) : std::nullopt;
        if (!dotnet) {
            return {};
        }
        constexpr DWORD signature = 0x424A5342;  // "BSJB", three more numbers, the length of the text
        constexpr std::uint64_t header = 16;
        const std::uint64_t metadata = dotnet->MetaData.VirtualAddress;
        return get<DWORD>(metadata) == signature ? name_at(metadata + header) : std::wstring{};
    }

    void describe_protection()
    {
        const auto has = [this](unsigned flag) { return (optional_.DllCharacteristics & flag) != 0; };
        const auto add_feature = [this](const wchar_t* name, const wchar_t* value) {
            program_.protection.push_back(ProgramProperty{name, value});
        };
        const auto yes_or_no = [](bool value) { return value ? L"Yes" : L"No"; };
        const bool moves = has(IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE);
        add_feature(L"Random addresses (ASLR)",
                    moves && is_64_bit_ && has(IMAGE_DLLCHARACTERISTICS_HIGH_ENTROPY_VA) ? L"Yes, 64-bit" : yes_or_no(moves));
        // Windows applies it to all 64-bit programs.
        add_feature(L"Data Execution Prevention (DEP)", yes_or_no(is_64_bit_ || has(IMAGE_DLLCHARACTERISTICS_NX_COMPAT)));
        add_feature(L"Control Flow Guard (CFG)", yes_or_no(has(IMAGE_DLLCHARACTERISTICS_GUARD_CF)));
        add_feature(L"Hardware shadow stack (CET)", yes_or_no(has_shadow_stack_));
    }

    // --- imports and exports -----------------------------------------------

    void read_imports()
    {
        const std::uint64_t start = directory(IMAGE_DIRECTORY_ENTRY_IMPORT).VirtualAddress;
        for (std::size_t i = 0; start != 0; ++i) {
            const auto entry = get<IMAGE_IMPORT_DESCRIPTOR>(start + i * sizeof(IMAGE_IMPORT_DESCRIPTOR));
            if (!entry || entry->Name == 0) {
                break;
            }
            if (!add_library(entry->Name, entry->OriginalFirstThunk != 0 ? entry->OriginalFirstThunk : entry->FirstThunk, false)) {
                break;
            }
        }
    }

    void read_delayed_imports()
    {
        const std::uint64_t start = directory(IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT).VirtualAddress;
        for (std::size_t i = 0; start != 0; ++i) {
            const auto entry = get<IMAGE_DELAYLOAD_DESCRIPTOR>(start + i * sizeof(IMAGE_DELAYLOAD_DESCRIPTOR));
            if (!entry || entry->DllNameRVA == 0) {
                break;
            }
            // Old linkers wrote addresses that count from zero, not from the start of the program.
            const std::uint64_t base = entry->Attributes.RvaBased != 0 ? 0 : optional_.ImageBase;
            if (entry->DllNameRVA < base || entry->ImportNameTableRVA < base) {
                break;
            }
            if (!add_library(entry->DllNameRVA - base, entry->ImportNameTableRVA - base, true)) {
                break;
            }
        }
    }

    // Returns false if the list must end here.
    [[nodiscard]] bool add_library(std::uint64_t name, std::uint64_t functions, bool delayed)
    {
        if (program_.imports.size() >= max_libraries) {
            program_.more_imports = true;
            return false;
        }
        ImportedLibrary& library = program_.imports.emplace_back(ImportedLibrary{.name = name_at(name), .delayed = delayed});
        const std::uint64_t step = is_64_bit_ ? sizeof(std::uint64_t) : sizeof(std::uint32_t);
        const std::uint64_t by_number = is_64_bit_ ? IMAGE_ORDINAL_FLAG64 : IMAGE_ORDINAL_FLAG32;
        for (std::uint64_t place = functions; functions != 0; place += step) {
            const auto value = is_64_bit_ ? get<std::uint64_t>(place) : std::optional<std::uint64_t>{get<std::uint32_t>(place)};
            if (!value || *value == 0) {
                break;
            }
            if (imported_ >= ProgramFile::max_entries) {
                program_.more_imports = true;
                return false;
            }
            ++imported_;
            library.functions.push_back((*value & by_number) != 0 ? L"#" + std::to_wstring(*value & 0xFFFFU)
                                                                  : name_at(*value + sizeof(WORD)));
        }
        return true;
    }

    void read_exports()
    {
        const auto place = directory(IMAGE_DIRECTORY_ENTRY_EXPORT);
        const auto list = place.VirtualAddress != 0 ? get<IMAGE_EXPORT_DIRECTORY>(place.VirtualAddress) : std::nullopt;
        if (!list) {
            return;
        }
        const std::uint32_t functions = std::min<std::uint32_t>(list->NumberOfFunctions, max_names_by_number);
        const std::uint32_t names = std::min<std::uint32_t>(list->NumberOfNames, max_names_by_number);
        std::vector<bool> is_named(functions);
        const auto add_function = [&](std::uint32_t index, std::uint64_t name) {
            const auto address = get<DWORD>(list->AddressOfFunctions + std::uint64_t{index} * sizeof(DWORD));
            if (!address || *address == 0) {
                return true;  // an unused number
            }
            if (program_.exports.size() >= ProgramFile::max_entries) {
                program_.more_exports = true;
                return false;
            }
            ExportedFunction function{.number = list->Base + index};
            if (name != 0) {
                function.name = name_at(name);
            }
            if (*address >= place.VirtualAddress && *address - place.VirtualAddress < place.Size) {
                function.forwarded = name_at(*address);
            }
            program_.exports.push_back(std::move(function));
            return true;
        };
        for (std::uint32_t i = 0; i < names; ++i) {
            const auto name = get<DWORD>(list->AddressOfNames + std::uint64_t{i} * sizeof(DWORD));
            const auto index = get<WORD>(list->AddressOfNameOrdinals + std::uint64_t{i} * sizeof(WORD));
            if (!name || !index) {
                break;
            }
            if (*index >= functions) {
                continue;
            }
            is_named[*index] = true;
            if (!add_function(*index, *name)) {
                return;
            }
        }
        for (std::uint32_t i = 0; i < functions; ++i) {
            if (!is_named[i] && !add_function(i, 0)) {
                return;
            }
        }
    }

    FileReader file_;
    IMAGE_FILE_HEADER header_{};
    IMAGE_OPTIONAL_HEADER64 optional_{};  // also for 32-bit programs
    bool is_64_bit_ = false;
    std::vector<IMAGE_SECTION_HEADER> sections_;
    VersionInfo version_;
    std::vector<std::byte> manifest_;
    std::wstring debug_path_;
    bool is_reproducible_ = false;
    bool has_shadow_stack_ = false;
    std::size_t imported_ = 0;
    ProgramFile program_;
};

}  // namespace

bool is_program(ByteSource& source)
{
    WORD start = 0;
    const auto bytes = std::as_writable_bytes(std::span{&start, 1});
    // First without the reader, which would get a whole page of each file.
    return source.read(0, bytes) == bytes.size() && start == IMAGE_DOS_SIGNATURE &&
           ProgramReader{source}.read_headers();
}

std::optional<ProgramFile> read_program(ByteSource& source)
{
    return ProgramReader{source}.read();
}

}  // namespace previewer
