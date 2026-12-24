#include "core/text_decode.h"
#include "views/json_format.h"
#include "views/views.h"

#include <span>
#include <string_view>

namespace previewer {
namespace {

constexpr std::size_t mebibyte = 1024 * 1024;

// ".ts" is also MPEG transport stream video: 188-byte packets, each starting with 0x47.
[[nodiscard]] bool is_transport_stream(std::span<const std::byte> bytes) noexcept
{
    constexpr std::size_t packet = 188;
    constexpr std::byte sync{0x47};
    return bytes.size() > 2 * packet && bytes[0] == sync && bytes[packet] == sync && bytes[2 * packet] == sync;
}

[[nodiscard]] std::optional<DocumentKind> kind_by_signature(std::span<const std::byte> bytes)
{
    const std::string_view text{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    if (text.starts_with("MZ")) {
        MemorySource source{bytes};
        return read_program(source) ? std::optional{DocumentKind::program} : std::nullopt;
    }
    constexpr std::string_view tga_end{"TRUEVISION-XFILE.\0", 18};
    if (text.starts_with("DDS ") || text.starts_with("8BPS") || text.starts_with("qoif") || text.ends_with(tga_end)) {
        return DocumentKind::image;
    }
    return std::nullopt;
}

}  // namespace

FileType recognize_type(const FileType& type, std::span<const std::byte> bytes)
{
    const auto kind = kind_by_signature(bytes);
    if (!kind || *kind == type.kind) {
        return type;
    }
    const bool is_binary_type = type.kind == DocumentKind::image || type.kind == DocumentKind::program;
    if (!is_binary_type && decode_text(bytes)) {
        return type;
    }
    return FileType{.extension = type.extension, .kind = *kind};
}

std::size_t size_limit(DocumentKind kind) noexcept
{
    switch (kind) {
    case DocumentKind::markdown: return 10 * mebibyte;
    case DocumentKind::svg: return 32 * mebibyte;
    case DocumentKind::image: return 256 * mebibyte;
    case DocumentKind::program: return mebibyte;  // for the bytes; read_program() reads what it needs
    case DocumentKind::source:
    case DocumentKind::table: break;
    }
    return 16 * mebibyte;
}

Preview make_preview(const FileType& type, std::vector<std::byte> bytes, bool truncated,
                     std::shared_ptr<Graphics> graphics, const std::optional<ProgramFile>& program)
{
    const auto message = [&graphics](const wchar_t* text) {
        return Preview{.view = make_message_view(text, graphics)};
    };
    // Shows the bytes as the other view, or at once if there is no view.
    const auto with_bytes = [&](std::unique_ptr<DocumentView> view) {
        const auto content = std::make_shared<const std::vector<std::byte>>(std::move(bytes));
        auto make_dump = [truncated, graphics, content] { return make_hex_view(*content, truncated, graphics); };
        return view ? Preview{.view = std::move(view), .make_source = std::move(make_dump)}
                    : Preview{.view = make_dump()};
    };
    if (bytes.empty()) {
        return message(L"This file is empty.");
    }
    if (type.language == Language::typescript && is_transport_stream(bytes)) {
        return message(L"This is a video file (MPEG transport stream), not TypeScript.");
    }
    if (type.kind == DocumentKind::image) {
        return with_bytes(truncated ? nullptr : make_image_view(bytes));
    }
    if (type.kind == DocumentKind::program) {
        MemorySource source{bytes};
        const auto found = program ? program : read_program(source);
        return with_bytes(found ? make_program_view(*found, graphics) : nullptr);
    }
    auto text = decode_text(bytes);
    if (!text) {
        return Preview{.view = make_hex_view(bytes, truncated, std::move(graphics))};
    }
    if (text->empty()) {  // only a byte order mark
        return message(L"This file is empty.");
    }
    std::unique_ptr<DocumentView> view;
    if (type.kind == DocumentKind::markdown && !truncated) {
        view = make_markdown_view(*text, graphics);
    } else if (type.kind == DocumentKind::svg && !truncated) {
        view = make_svg_view(*text);
    } else if (type.kind == DocumentKind::table) {
        const auto separator = type.extension == L".tsv" ? std::optional{L'\t'} : std::nullopt;
        view = make_table_view(*text, separator, truncated, graphics);
    } else if (type.language == Language::json && !truncated) {
        if (auto formatted = format_json(*text)) {
            view = make_text_view(std::move(*formatted), type.language, false, graphics);
        }
    }
    if (!view) {
        // Also the fallback for broken or oversized Markdown and SVG.
        return Preview{.view = make_text_view(std::move(*text), type.language, truncated, std::move(graphics))};
    }
    // Keep the bytes, not the text: they need half the memory and most users never look at the source.
    auto make_source = [language = type.language, truncated, graphics = std::move(graphics),
                        content = std::make_shared<const std::vector<std::byte>>(std::move(bytes))] {
        return make_text_view(decode_text(*content).value_or(std::wstring{}), language, truncated, graphics);
    };
    return Preview{.view = std::move(view), .make_source = std::move(make_source)};
}

}  // namespace previewer
