// The process that reads and draws SVG files and images. A hostile file can crash, hang or
// take over only this process, which has few rights and limited time and memory.

#include "worker/image_decoder.h"
#include "worker/image_scaler.h"
#include "worker/picture_channel.h"
#include "worker/svg_guard.h"
#include "worker/web_image.h"

#include <windows.h>

#include <lunasvg.h>

#include <array>
#include <cstdlib>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>

namespace previewer {
namespace {

struct FontFiles {
    const char* family;
    std::array<const char*, 4> files;  // regular, bold, italic, bold italic
    bool always;                       // lunasvg falls back to it
};

constexpr auto font_table = std::to_array<FontFiles>({
    {"Arial", {"arial.ttf", "arialbd.ttf", "ariali.ttf", "arialbi.ttf"}, true},
    {"Times New Roman", {"times.ttf", "timesbd.ttf", "timesi.ttf", "timesbi.ttf"}, true},
    {"Courier New", {"cour.ttf", "courbd.ttf", "couri.ttf", "courbi.ttf"}, true},
    {"Segoe UI", {"segoeui.ttf", "segoeuib.ttf", "segoeuii.ttf", "segoeuiz.ttf"}, false},
    {"Verdana", {"verdana.ttf", "verdanab.ttf", "verdanai.ttf", "verdanaz.ttf"}, false},
    {"Georgia", {"georgia.ttf", "georgiab.ttf", "georgiai.ttf", "georgiaz.ttf"}, false},
    {"Tahoma", {"tahoma.ttf", "tahomabd.ttf", nullptr, nullptr}, false},
    {"Trebuchet MS", {"trebuc.ttf", "trebucbd.ttf", "trebucit.ttf", "trebucbi.ttf"}, false},
    {"Calibri", {"calibri.ttf", "calibrib.ttf", "calibrii.ttf", "calibriz.ttf"}, false},
    {"Consolas", {"consola.ttf", "consolab.ttf", "consolai.ttf", "consolaz.ttf"}, false},
    {"Comic Sans MS", {"comic.ttf", "comicbd.ttf", "comici.ttf", "comicz.ttf"}, false},
    {"Impact", {"impact.ttf", nullptr, nullptr, nullptr}, false},
});

// lunasvg would scan the whole font folder. Load only what this document can use.
void load_fonts(std::string_view svg)
{
    if (svg.find("<text") == std::string_view::npos) {
        return;
    }
    std::array<char, MAX_PATH> windows{};
    if (::GetWindowsDirectoryA(windows.data(), static_cast<UINT>(windows.size())) == 0) {
        return;
    }
    const std::string folder = std::string{windows.data()} + "\\Fonts\\";
    for (const FontFiles& font : font_table) {
        if (!font.always && svg.find(font.family) == std::string_view::npos) {
            continue;
        }
        for (std::size_t style = 0; style < font.files.size(); ++style) {
            if (font.files[style] != nullptr) {
                const bool bold = (style & 1U) != 0;
                const bool italic = (style & 2U) != 0;
                ::lunasvg_add_font_face_from_file(font.family, bold, italic, (folder + font.files[style]).c_str());
            }
        }
    }
}

// Pixels to draw to, already cleared.
struct Canvas {
    std::uint8_t* pixels = nullptr;
    int width = 0;
    int height = 0;
};

// Where to draw: image units to pixels, and the place of the image in pixels.
struct Placement {
    float scale = 1.0F;
    float x = 0.0F;
    float y = 0.0F;
};

class Picture {
public:
    Picture() = default;
    virtual ~Picture() = default;
    Picture(const Picture&) = delete;
    Picture& operator=(const Picture&) = delete;
    Picture(Picture&&) = delete;
    Picture& operator=(Picture&&) = delete;

    [[nodiscard]] virtual float width() const = 0;
    [[nodiscard]] virtual float height() const = 0;
    [[nodiscard]] virtual bool draw(const Canvas& canvas, const Placement& place) const = 0;
};

class SvgPicture final : public Picture {
public:
    explicit SvgPicture(std::unique_ptr<lunasvg::Document> document) noexcept : document_{std::move(document)} {}

    [[nodiscard]] float width() const override { return document_->width(); }
    [[nodiscard]] float height() const override { return document_->height(); }
    [[nodiscard]] bool draw(const Canvas& canvas, const Placement& place) const override
    {
        lunasvg::Bitmap bitmap{canvas.pixels, canvas.width, canvas.height, canvas.width * 4};
        if (bitmap.isNull()) {
            return false;
        }
        document_->render(bitmap, lunasvg::Matrix{place.scale, 0.0F, 0.0F, place.scale, place.x, place.y});
        return true;
    }

private:
    std::unique_ptr<lunasvg::Document> document_;
};

class ImagePicture final : public Picture {
public:
    explicit ImagePicture(RasterImage image) : scaler_{std::move(image)} {}

    [[nodiscard]] float width() const override { return static_cast<float>(scaler_.width()); }
    [[nodiscard]] float height() const override { return static_cast<float>(scaler_.height()); }
    [[nodiscard]] bool draw(const Canvas& canvas, const Placement& place) const override
    {
        const std::span target{reinterpret_cast<std::uint32_t*>(canvas.pixels),
                               static_cast<std::size_t>(canvas.width) * static_cast<std::size_t>(canvas.height)};
        scaler_.draw(target, canvas.width, canvas.height, place.scale, place.x, place.y);
        return true;
    }

private:
    ImageScaler scaler_;
};

[[nodiscard]] std::unique_ptr<Picture> load_svg(std::string_view svg)
{
    if (!is_svg_safe_to_render(svg)) {
        return nullptr;
    }
    load_fonts(svg);
    auto document = lunasvg::Document::loadFromData(svg.data(), svg.size());
    const bool usable = document && document->width() > 0.0F && document->height() > 0.0F;
    return usable ? std::make_unique<SvgPicture>(std::move(document)) : nullptr;
}

[[nodiscard]] std::unique_ptr<Picture> load(const PictureChannel& channel, const char* content)
{
    const auto size = static_cast<std::size_t>(channel.content_size);
    if (channel.kind == PictureKind::svg) {
        return load_svg(std::string_view{content, size});
    }
    const auto bytes = std::as_bytes(std::span{content, size});
    RasterImage image = channel.kind == PictureKind::web_image ? decode_web_image(bytes) : decode_image(bytes);
    return image.empty() ? nullptr : std::make_unique<ImagePicture>(std::move(image));
}

[[nodiscard]] bool render(const Picture& picture, const PictureChannel& channel)
{
    const auto section = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(channel.pixels));
    void* memory = ::MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    ::CloseHandle(section);
    if (memory == nullptr) {
        return false;
    }
    const bool done = picture.draw(Canvas{static_cast<std::uint8_t*>(memory), channel.width, channel.height},
                                   Placement{channel.scale, channel.x, channel.y});
    return ::UnmapViewOfFile(memory) != FALSE && done;
}

[[nodiscard]] HANDLE handle_from(const wchar_t* text) noexcept
{
    return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::wcstoull(text, nullptr, 10)));
}

[[nodiscard]] int run(HANDLE section, HANDLE request, HANDLE reply)
{
    void* memory = ::MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    if (memory == nullptr) {
        return 1;
    }
    auto& channel = *static_cast<PictureChannel*>(memory);
    const char* const content = static_cast<const char*>(memory) + content_offset;
    std::unique_ptr<Picture> picture;
    while (::WaitForSingleObject(request, INFINITE) == WAIT_OBJECT_0) {
        bool done = false;
        if (channel.request == PictureRequest::load) {
            picture = load(channel, content);
            if (picture) {
                channel.image_width = picture->width();
                channel.image_height = picture->height();
                done = true;
            }
        } else if (picture) {
            done = render(*picture, channel);
        }
        channel.status = done ? PictureStatus::done : PictureStatus::failed;
        ::SetEvent(reply);
    }
    return 0;
}

}  // namespace
}  // namespace previewer

int wmain(int count, wchar_t** values)
{
    using namespace previewer;
    if (count != 4) {
        return 2;
    }
    try {
        return run(handle_from(values[1]), handle_from(values[2]), handle_from(values[3]));
    } catch (...) {
        return 3;  // out of memory: the previewer sees the process end
    }
}
