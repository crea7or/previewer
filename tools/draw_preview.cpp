// Draws whole previews into PNG files without a window, also while the computer is locked.
// preview_host shows the real window; this shows the complete document and is easy to compare between versions.

#include "core/byte_source.h"
#include "core/error.h"
#include "core/graphics.h"
#include "core/theme.h"
#include "formats/format.h"
#include "formats/open_content.h"

#include <wincodec.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

using namespace previewer;

namespace {

using Clock = std::chrono::steady_clock;
constexpr float most_height = 6000.0F;

struct Options {
    float width = 900.0F;
    float zoom = 1.0F;
    bool dark = false;
    std::filesystem::path folder;
};

void save_png(IWICImagingFactory& factory, IWICBitmap& bitmap, const std::filesystem::path& path)
{
    ComPtr<IWICStream> stream;
    check(factory.CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory.CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->WriteSource(&bitmap, nullptr));
    check(frame->Commit());
    check(encoder->Commit());
}

void draw(const std::filesystem::path& path, const Options& options, IWICImagingFactory& factory,
          const std::shared_ptr<Graphics>& graphics)
{
    const auto type = find_file_type(path.c_str());
    if (!type) {
        std::printf("%ls: no preview for this name\n", path.filename().c_str());
        return;
    }
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        std::printf("%ls: cannot be read\n", path.filename().c_str());
        return;
    }
    const std::string content{std::istreambuf_iterator<char>{file}, {}};
    MemorySource source{std::as_bytes(std::span{content})};

    const auto start = Clock::now();
    auto opened = open_file(*type, source);
    const Preview preview = opened.make_preview(graphics);
    DocumentView& view = *preview.view;
    static_cast<void>(view.layout(options.width, 1000.0F, 0.0));
    while (view.continue_layout(Clock::now() + std::chrono::milliseconds{50})) {
    }
    const std::chrono::duration<double, std::milli> time = Clock::now() - start;

    const auto size = view.size();
    const float width = std::max(options.width, static_cast<float>(size.width));
    const float height = std::clamp(static_cast<float>(size.height), 1.0F, most_height);
    ComPtr<IWICBitmap> bitmap;
    check(factory.CreateBitmap(static_cast<UINT>(width * options.zoom), static_cast<UINT>(height * options.zoom),
                               GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap));
    ComPtr<ID2D1RenderTarget> target;
    check(graphics->d2d().CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(), &target));
    const Theme theme = make_theme(options.dark ? RGB(32, 32, 32) : RGB(255, 255, 255));
    BrushSet brushes{*target.Get(), theme};
    view.attach_device(*target.Get(), brushes, theme);
    const Viewport viewport{0, 0.0, width, height, options.zoom};
    view.prepare(viewport);
    target->BeginDraw();
    target->Clear(theme[ThemeColor::background]);
    target->SetTransform(D2D1::Matrix3x2F::Scale(options.zoom, options.zoom));
    view.paint(*target.Get(), viewport, {});
    check(target->EndDraw());

    const auto name = path.filename().wstring() + (options.dark ? L".dark.png" : L".png");
    save_png(factory, *bitmap.Get(), options.folder / name);
    std::printf("%ls %.0fx%.0f, ready after %.1f ms\n", name.c_str(), width, height, time.count());
}

}  // namespace

int wmain(int count, wchar_t** arguments)
{
    try {
        Options options;
        const std::span all{arguments, static_cast<std::size_t>(count)};
        std::size_t next = 1;
        for (; next < all.size() && std::wstring_view{all[next]}.starts_with(L"--"); ++next) {
            const std::wstring_view option = all[next];
            if (option == L"--dark") {
                options.dark = true;
            } else if (option == L"--width" && next + 1 < all.size()) {
                options.width = std::clamp(std::stof(all[++next]), 100.0F, 5000.0F);
            } else if (option == L"--zoom" && next + 1 < all.size()) {
                options.zoom = std::clamp(std::stof(all[++next]), 0.25F, 4.0F);
            } else {
                next = all.size();
            }
        }
        if (next + 1 >= all.size()) {
            std::puts("draw_preview [--dark] [--width 900] [--zoom 1] FOLDER FILE...");
            return 2;
        }
        options.folder = all[next++];
        std::filesystem::create_directories(options.folder);
        check(::CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        ComPtr<IWICImagingFactory> factory;
        check(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        const auto graphics = Graphics::shared();
        graphics->load_fonts();
        for (; next < all.size(); ++next) {
            draw(all[next], options, *factory.Get(), graphics);
        }
        return 0;
    } catch (const std::exception& error) {
        std::printf("Failed: %s\n", error.what());
        return 1;
    }
}
