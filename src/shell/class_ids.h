#pragma once
// They share an implementation, but the class tells what to show even when the stream has
// no file name. Kinds without a class of their own use the first one.

#include "core/file_type.h"
#include "core/win.h"

#include <array>

namespace previewer {

struct HandlerClass {
    CLSID id;
    const wchar_t* id_text;
    const wchar_t* name;
    FileType fallback;  // for streams without a usable name
};

inline constexpr std::array<HandlerClass, 3> handler_classes{{
    {{0x5062ED87, 0xD1C5, 0x4F45, {0xB7, 0x95, 0x8E, 0x56, 0x7A, 0x21, 0x75, 0x84}},
     L"{5062ED87-D1C5-4F45-B795-8E567A217584}",
     L"Previewer: source code",
     {L"", DocumentKind::source, Language::plain}},
    {{0x6619F149, 0xD8D9, 0x4E09, {0x98, 0x99, 0x7A, 0x28, 0x51, 0x23, 0x30, 0xA7}},
     L"{6619F149-D8D9-4E09-9899-7A28512330A7}",
     L"Previewer: Markdown",
     {L"", DocumentKind::markdown, Language::plain}},
    {{0xBF9E8EBB, 0x6464, 0x44E8, {0xA9, 0x7B, 0x1A, 0x87, 0xD6, 0x92, 0xA9, 0x4F}},
     L"{BF9E8EBB-6464-44E8-A97B-1A87D692A94F}",
     L"Previewer: SVG",
     {L"", DocumentKind::svg, Language::html}},
}};

// Gives thumbnails of SVG files and images.
inline constexpr CLSID thumbnail_class{0x55DE9D06, 0x312F, 0x4E36, {0xA3, 0x6E, 0x3E, 0x96, 0x0D, 0xE3, 0xF7, 0xC3}};
inline constexpr wchar_t thumbnail_class_text[] = L"{55DE9D06-312F-4E36-A36E-3E960DE3F7C3}";
inline constexpr wchar_t thumbnail_class_name[] = L"Previewer: thumbnails";

[[nodiscard]] constexpr bool has_thumbnail(DocumentKind kind) noexcept
{
    return kind == DocumentKind::svg || kind == DocumentKind::image;
}

[[nodiscard]] constexpr const HandlerClass& class_for(DocumentKind kind) noexcept
{
    for (const HandlerClass& handler : handler_classes) {
        if (handler.fallback.kind == kind) {
            return handler;
        }
    }
    return handler_classes.front();
}

}  // namespace previewer
