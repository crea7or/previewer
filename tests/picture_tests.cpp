// Tests of SVG, images, thumbnails and the worker process.

#include "tests/test.h"
#include "core/error.h"
#include "core/graphics.h"
#include "shell/thumbnail_provider.h"
#include "views/picture_process.h"
#include "views/thumbnail.h"
#include "views/views.h"
#include "worker/image_scaler.h"
#include "worker/svg_guard.h"

#include <shlwapi.h>

#include <chrono>
#include <cstdio>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace previewer::tests {
namespace {

// Whether the picture can be shown, once the worker has decided it. That can take longer than the view waits.
[[nodiscard]] bool is_shown(const std::unique_ptr<DocumentView>& view)
{
    const auto stop = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (view && view->is_busy() && std::chrono::steady_clock::now() < stop) {
        if (view->poll() == DocumentView::Progress::failed) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    return view && !view->is_busy();
}

void test_svg()
{
    CHECK(is_shown(make_svg_view(L"<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'><rect/></svg>")));
    CHECK(!is_shown(make_svg_view(L"not svg")));
    CHECK(!is_shown(make_svg_view(L"")));
    std::wstring deep = L"<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'>";
    for (int i = 0; i < 100'000; ++i) {
        deep += L"<g>";
    }
    CHECK(!is_shown(make_svg_view(deep)));
}

[[nodiscard]] std::string svg_file(const std::string& content)
{
    return "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100' width='100' height='100'>" + content +
           "</svg>";
}

// Many lines that all cross each other: slow to draw, small to load.
[[nodiscard]] std::string slow_svg(int lines = 200'000)
{
    std::string path = "<path fill='none' stroke='red' d='M0 0";
    for (int i = 0; i < lines; ++i) {
        path += 'L' + std::to_string(i * 37 % 100) + ' ' + std::to_string(i * 61 % 100);
    }
    return svg_file(path + "'/>");
}

void test_svg_process()
{
    using State = PictureProcess::State;
    using std::chrono::seconds;
    constexpr PictureFrame frame{.width = 200, .height = 100, .scale = 1.0F, .x = 0.0F, .y = 0.0F};
    {
        PictureProcess process{svg_file("<rect width='100' height='100' fill='#ff0000'/>")};
        CHECK(process.wait(seconds{5}) == State::idle);
        CHECK(process.image_size() && process.image_size()->width == 100.0F);
        for (int round = 0; round < 3; ++round) {
            process.render(frame);
            CHECK(process.wait(seconds{5}) == State::idle);
            const auto* pixels = static_cast<const std::uint32_t*>(process.pixels());
            CHECK(pixels != nullptr && pixels[0] == 0xFFFF0000U && pixels[150] == 0);
        }
    }
    CHECK(PictureProcess{"no svg"}.wait(seconds{5}) == State::failed);
    {
        PictureProcess process{slow_svg(), PictureLimits{.time = std::chrono::milliseconds{1000}}};
        CHECK(process.wait(seconds{5}) == State::idle);
        process.render(frame);
        CHECK(process.wait(std::chrono::milliseconds{10}) == State::working);
        const auto start = std::chrono::steady_clock::now();
        CHECK(process.wait(seconds{5}) == State::working || process.wait(seconds{5}) == State::failed);
        CHECK(process.wait(seconds{5}) == State::failed);
        CHECK(std::chrono::steady_clock::now() - start < seconds{3});
    }
    {
        // Loading needs far more than the process may have.
        PictureProcess process{svg_file("<text>" + std::string(8 << 20, 'x') + "</text>"),
                           PictureLimits{.memory = std::size_t{12} << 20U}};
        CHECK(process.wait(seconds{5}) == State::failed);
    }
}

// Repaints of a slow drawing show the previous one. In the end it looks as if it were opened that way.
void test_slow_repaints()
{
    using std::chrono::milliseconds;
    using Clock = std::chrono::steady_clock;
    struct Com {
        Com() noexcept { static_cast<void>(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
        ~Com() { ::CoUninitialize(); }
    } const com;
    const Theme theme = make_theme(RGB(255, 255, 255));
    ComPtr<IWICImagingFactory> factory;
    REQUIRE(SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))));
    ComPtr<IWICBitmap> bitmap;
    REQUIRE(SUCCEEDED(factory->CreateBitmap(800, 600, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)));
    ComPtr<ID2D1RenderTarget> target;
    REQUIRE(SUCCEEDED(Graphics::shared()->d2d().CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(),
                                                                            &target)));
    const BrushSet brushes{*target.Get(), theme};

    Clock::duration waited{};  // by the last call of prepare()
    Clock::time_point painted{};  // before the test copies pixels for comparison
    const auto paint = [&](DocumentView& view, const Viewport& viewport) {
        const auto start = Clock::now();
        view.prepare(viewport);
        waited = Clock::now() - start;
        target->BeginDraw();
        target->SetTransform(D2D1::Matrix3x2F::Scale(viewport.scale, viewport.scale));
        target->Clear(D2D1::ColorF(D2D1::ColorF::White));
        view.paint(*target.Get(), viewport, Highlights{});
        CHECK(SUCCEEDED(target->EndDraw()));
        painted = Clock::now();
        std::vector<BYTE> pixels(800 * 600 * 4);
        CHECK(SUCCEEDED(bitmap->CopyPixels(nullptr, 800 * 4, static_cast<UINT>(pixels.size()), pixels.data())));
        return pixels;
    };
    const auto finish = [&](DocumentView& view, const Viewport& viewport) {
        auto pixels = paint(view, viewport);
        for (const auto stop = Clock::now() + std::chrono::seconds{10}; view.is_busy() && Clock::now() < stop;) {
            if (view.poll() == DocumentView::Progress::changed) {
                pixels = paint(view, viewport);
            }
            std::this_thread::sleep_for(milliseconds{2});
        }
        CHECK(!view.is_busy());
        return pixels;
    };
    const auto open = [&](std::wstring_view svg) {
        auto view = make_svg_view(svg);
        REQUIRE(view != nullptr);
        view->attach_device(*target.Get(), brushes, theme);
        return view;
    };
    const std::vector<BYTE> blank(800 * 600 * 4, BYTE{0xFF});
    const Viewport large{0.0, 0.0, 800.0F, 600.0F, 1.0F};
    const Viewport narrow{0.0, 0.0, 300.0F, 500.0F, 1.0F};
    const Viewport zoomed{50.0, 70.0, 400.0F, 300.0F, 2.0F};
    for (const int lines : {20, 2'000}) {
        // Time the real view from opening existing input through the first EndDraw.
        const std::string source = slow_svg(lines);
        const std::wstring svg(source.begin(), source.end());
        const auto start = Clock::now();
        const auto view = open(svg);
        view->layout(800.0F, 600.0F, 0.0);
        static_cast<void>(paint(*view, large));
        const auto elapsed = painted - start;
        constexpr milliseconds first_paint_limit{180};  // 100 of them waiting for the worker
        if (elapsed >= first_paint_limit) {
            std::fprintf(stderr, "SVG with %d lines took %.1f ms to first paint (%.1f ms in prepare)\n", lines,
                         std::chrono::duration<double, std::milli>(elapsed).count(),
                         std::chrono::duration<double, std::milli>(waited).count());
        }
        CHECK(elapsed < first_paint_limit);
        CHECK(finish(*view, large) != blank);

        view->layout(300.0F, 500.0F, 0.0);
        for (const Viewport& viewport : {narrow, zoomed, narrow}) {
            const auto pixels = paint(*view, viewport);
            CHECK(waited < milliseconds{60});  // 15 of them for the worker
            CHECK(pixels != blank);
            const auto fresh = open(svg);
            fresh->layout(300.0F, 500.0F, 0.0);
            CHECK(finish(*view, viewport) == finish(*fresh, viewport));
            fresh->detach_device();
        }
        view->detach_device();
    }
}

// Small files that hung or crashed older versions of lunasvg and plutovg.
void test_hostile_svg()
{
    const auto renders = [](const std::string& content) {
        PictureProcess process{svg_file(content)};
        if (process.wait(std::chrono::seconds{5}) != PictureProcess::State::idle) {
            return false;
        }
        process.render(PictureFrame{.width = 640, .height = 480, .scale = 4.0F, .x = 0.0F, .y = 0.0F});
        return process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle;
    };
    CHECK(renders("<style>rect:first-of-type{fill:red}</style><g/><circle r='5'/><rect width='9' height='9'/>"));
    CHECK(renders("<style>rect:last-of-type{fill:red}</style><rect width='9' height='9'/><circle r='5'/><g/>"));
    CHECK(renders("<mask id='m'><rect width='6000' height='6000' fill='white'/></mask>"
                  "<rect width='6000' height='6000' mask='url(#m)'/>"));
    CHECK(renders("<path d='M-1000000 50H1000000' stroke='red' stroke-dasharray='0.05'/>"));
    CHECK(renders("<path d='M-1e38 -1e38L1e38 50 50 1e38z' fill='red' stroke='blue'/>"));
}

void test_svg_guard()
{
    CHECK(is_svg_safe_to_render("<svg><defs><g id='a'><rect/></g></defs><use href='#a'/><use href='#a'/></svg>"));
    CHECK(is_svg_safe_to_render("<svg><rect fill='url(#missing)'/><a href='https://x/?a=1&amp;b'/></svg>"));
    CHECK(!is_svg_safe_to_render("<svg><g id='a'><use href='#a'/></g></svg>"));
    CHECK(!is_svg_safe_to_render("<svg><g id='a'><use href='#b'/></g><g id='b'><use href='#a'/></g></svg>"));

    // Every level uses the one below ten times.
    const auto nested = [](int levels, const std::string& before, const std::string& after) {
        std::string svg = "<svg><g id='a0'><rect/></g>";
        for (int level = 1; level <= levels; ++level) {
            svg += "<g id='a" + std::to_string(level) + "'>";
            for (int i = 0; i < 10; ++i) {
                svg += before + std::to_string(level - 1) + after;
            }
            svg += "</g>";
        }
        return svg + "</svg>";
    };
    CHECK(is_svg_safe_to_render(nested(3, "<use href='#a", "'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use href='#a", "'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use title='>' xlink:href = \" #a", "\"/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<rect fill='url(#a", ")'/>")));
    CHECK(!is_svg_safe_to_render(nested(6, "<use href='&#35;a", "'/>")));
    CHECK(!is_svg_safe_to_render("<svg id='a'><rect style='mask: url(#a)'/></svg>"));
    CHECK(is_svg_safe_to_render("<svg id='a'><rect data-note='url(#a)' title='url(#a)'/></svg>"));
}

using Pixels = std::vector<std::uint32_t>;  // premultiplied ARGB

[[nodiscard]] Pixels pixels_of(const std::string& file)
{
    return decode_image(bytes_of(file)).pixels;
}

[[nodiscard]] std::string dds_file(std::uint32_t width, std::uint32_t height, const std::string& format,
                                   const std::string& data)
{
    return "DDS "s + little(124) + little(0) + little(height) + little(width) + std::string(56, '\0') + little(32) + format +
           std::string(20, '\0') + data;
}

void test_images()
{
    // QOI: full colour, a run, a difference of (-1, 0, +1), transparent.
    const std::string qoi = "qoif\0\0\0\2\0\0\0\3\4\0"s + "\xFE\x10\x20\x30" + "\xC0" + "\x5B" + "\xFF\xFF\xFF\xFF\x80" + "\xC1" +
                            std::string(7, '\0') + "\1";
    CHECK(pixels_of(qoi) == (Pixels{0xFF102030, 0xFF102030, 0xFF0F2031, 0x80808080, 0x80808080, 0x80808080}));
    CHECK(pixels_of(qoi.substr(0, 20)).empty());
    for (const std::string& pixel : {"\xFE\x10\x20\x30"s, "\xFF\x10\x20\x30\x40"s, "\x80\x40"s}) {
        const std::string one = "qoif\0\0\0\1\0\0\0\1\4\0"s + pixel;
        CHECK(pixels_of(one).size() == 1);
        for (std::size_t missing = 1; missing <= pixel.size(); ++missing) {
            CHECK(pixels_of(one.substr(0, one.size() - missing)).empty());
        }
    }
    CHECK(pixels_of("qoif\0\1\0\0\0\1\0\0\4\0\xC0"s).empty());  // 65536 pixels a side in one byte

    // TGA: stored from the bottom, plain and packed.
    const std::string tga_size = "\2\0\2\0"s;
    CHECK(pixels_of("\0\0\2\0\0\0\0\0\0\0\0\0"s + tga_size + "\x18\0"s + "\1\2\3\4\5\6\7\x8\x9\xA\xB\xC") ==
          (Pixels{0xFF090807, 0xFF0C0B0A, 0xFF030201, 0xFF060504}));
    CHECK(pixels_of("\0\0\xB\0\0\0\0\0\0\0\0\0"s + tga_size + "\x8\x20" + "\x82\x40" + "\0\x50"s) ==
          (Pixels{0xFF404040, 0xFF404040, 0xFF404040, 0xFF505050}));
    CHECK(pixels_of("This is only text, which has no signature of any image.").empty());

    // PSD: the picture is mixed with white where it is transparent.
    const std::string psd = "8BPS\0\1\0\0\0\0\0\0\0\4\0\0\0\1\0\0\0\2\0\x8\0\3\0\0\0\0\0\0\0\0\0\0\0\6\0\0\0\2\xFF\xFF\0\0"s;
    CHECK(pixels_of(psd + "\x10\xFF\x20\xFF\x30\xFF\xFF\0"s) == (Pixels{0xFF102030, 0}));
    CHECK(pixels_of(psd + "\x10\xFF\x20"s).empty());

    // DDS: channels as bits, and one block of BC1 that is larger than the image.
    CHECK(pixels_of(dds_file(1, 2, little(0x40) + little(0) + little(16) + little(0xF800) + little(0x7E0) + little(0x1F) + little(0),
                             little(0xF800, 2) + little(0x1F, 2))) == (Pixels{0xFFFF0000, 0xFF0000FF}));
    // Rows with padding. A pitch that cannot be true is ignored.
    const std::string rgb = little(0x40) + little(0) + little(24) + little(0xFF0000) + little(0xFF00) + little(0xFF) + little(0);
    const auto with_pitch = [](std::string file, std::uint32_t pitch) {
        return file.replace(8, 4, little(8)).replace(20, 4, little(pitch));
    };
    const Pixels two{0xFF030201, 0xFF060504};
    CHECK(pixels_of(with_pitch(dds_file(1, 2, rgb, "\1\2\3\0\4\5\6\0"s), 4)) == two);
    CHECK(pixels_of(with_pitch(dds_file(1, 2, rgb, "\1\2\3\0\4\5\6"s), 4)) == two);
    for (const std::uint32_t wrong : {0U, 1U, 24U, 1'000'000U, 0xFFFFFFFFU}) {
        CHECK(pixels_of(with_pitch(dds_file(1, 2, rgb, "\1\2\3\4\5\6"), wrong)) == two);
    }
    CHECK(pixels_of(dds_file(1, 2, rgb, "\1\2\3\4\5\6" + std::string(300, '\7'))) == two);

    // The same half transparent red, stored with and without the alpha in the colour.
    const std::string half(8, '\x88');
    const auto dxt = [&half](const std::string& code, std::uint32_t red) {
        return pixels_of(dds_file(1, 1, little(4) + code + std::string(20, '\0'), half + little(red << 11U, 2) + little(0, 2) + little(0)));
    };
    CHECK(dxt("DXT3", 31) == (Pixels{0x88880000}));
    CHECK(dxt("DXT2", 16) == (Pixels{0x88840000}));
    const auto dx10 = [](std::uint32_t alpha_mode) {
        return pixels_of(dds_file(1, 1, little(4) + "DX10" + std::string(20, '\0'),
                                  little(28) + little(3) + little(0) + little(1) + little(alpha_mode) + little(0x80000080)));
    };
    CHECK(dx10(0) == (Pixels{0x80400000}) && dx10(2) == (Pixels{0x80800000}) && dx10(3) == (Pixels{0xFF800000}));

    const std::string bc1 = little(4) + "DXT1" + std::string(20, '\0');
    CHECK(pixels_of(dds_file(3, 1, bc1, little(0xF800, 2) + little(0x1F, 2) + little(4))) ==
          (Pixels{0xFFFF0000, 0xFF0000FF, 0xFFFF0000}));
    CHECK(pixels_of(dds_file(5, 1, bc1, little(0) + little(0))).empty());  // needs two blocks
    CHECK(pixels_of(dds_file(60'000, 60'000, bc1, little(0) + little(0))).empty());

    // Drawing at any size and place.
    const ImageScaler scaler{RasterImage{.width = 2, .height = 1, .pixels = {0xFFFF0000, 0xFF0000FF}}};
    const auto draw = [&scaler](float scale, float x) {
        Pixels target(4);
        scaler.draw(target, 4, 1, scale, x, 0.0F);
        return target;
    };
    CHECK(draw(2.0F, 0.0F) == (Pixels{0xFFFF0000, 0xFFFF0000, 0xFF0000FF, 0xFF0000FF}));
    CHECK(draw(1.0F, 1.0F) == (Pixels{0, 0xFFFF0000, 0xFF0000FF, 0}));
    CHECK(draw(1.0F, -1.0F) == (Pixels{0xFF0000FF, 0, 0, 0}));
    CHECK(draw(1.0e9F, 0.0F).front() == 0xFFFF0000);
    CHECK(draw(std::numeric_limits<float>::quiet_NaN(), 0.0F).front() == 0);

    // Through the worker process.
    PictureProcess process{qoi, {}, PictureKind::image};
    CHECK(process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle);
    CHECK(process.image_size().has_value() && process.image_size()->width == 2.0F);
    process.render(PictureFrame{.width = 2, .height = 3});
    CHECK(process.wait(std::chrono::seconds{5}) == PictureProcess::State::idle);
    REQUIRE(process.pixels() != nullptr);
    CHECK(static_cast<const std::uint32_t*>(process.pixels())[2] == 0xFF0F2031);
    PictureProcess broken{"no image", {}, PictureKind::image};
    CHECK(broken.wait(std::chrono::seconds{5}) == PictureProcess::State::failed);
}

void test_thumbnails()
{
    const auto open = [](const std::string& content) {
        auto provider = Microsoft::WRL::Make<ThumbnailProvider>();
        ComPtr<IStream> stream;
        stream.Attach(::SHCreateMemStream(reinterpret_cast<const BYTE*>(content.data()), static_cast<UINT>(content.size())));
        CHECK(provider->Initialize(stream.Get(), STGM_READ) == S_OK);
        return provider;
    };
    struct Result {
        HRESULT status = S_OK;
        LONG width = 0;
        LONG height = 0;
        Pixels pixels;
    };
    const auto draw = [&open](const std::string& content, UINT side) {
        HBITMAP handle = nullptr;
        WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
        Result result{.status = open(content)->GetThumbnail(side, &handle, &alpha)};
        const UniqueBitmap bitmap{handle};
        CHECK(SUCCEEDED(result.status) == (handle != nullptr));
        DIBSECTION section{};
        if (handle != nullptr && ::GetObjectW(handle, sizeof(section), &section) == sizeof(section)) {
            CHECK(alpha == WTSAT_ARGB);
            result.width = section.dsBm.bmWidth;
            result.height = section.dsBm.bmHeight;
            const auto* bits = static_cast<const std::uint32_t*>(section.dsBm.bmBits);
            result.pixels.assign(bits, bits + result.width * result.height);
        }
        return result;
    };
    // A stream without a name: the content tells what it is.
    const Result svg = draw("<svg xmlns='http://www.w3.org/2000/svg' width='10' height='5'><rect width='5' height='5' fill='red'/></svg>", 64);
    CHECK(svg.width == 64 && svg.height == 32);
    CHECK(!svg.pixels.empty() && svg.pixels.front() == 0xFFFF0000 && svg.pixels.back() == 0);

    const std::string blue = "\0\0\2\0\0\0\0\0\0\0\0\0"s;
    const Result tiny = draw(blue + "\2\0\1\0\x18\0"s + "\xFF\0\0\xFF\0\0"s, 64);
    CHECK(tiny.width == 2 && tiny.height == 1);  // not enlarged
    CHECK(tiny.pixels == (Pixels{0xFF0000FF, 0xFF0000FF}));
    const Result wide = draw(blue + "\xE8\3\1\0\x18\0"s + std::string(3000, '\x40'), 100);
    CHECK(wide.width == 100 && wide.height == 1);
    CHECK(wide.pixels == Pixels(100, 0xFF404040));
    const Result high = draw(blue + "\1\0\xE8\3\x18\0"s + std::string(3000, '\x40'), 100);
    CHECK(high.width == 1 && high.height == 100 && high.pixels == Pixels(100, 0xFF404040));

    // Without a name the first character alone does not tell enough.
    const std::string red = "<svg xmlns='http://www.w3.org/2000/svg' width='2' height='2'><rect width='2' height='2' fill='red'/></svg>";
    for (const std::string& before : {"\n"s, " \r\n\t"s, "\xEF\xBB\xBF\n"s}) {
        CHECK(draw(before + red, 2).pixels == Pixels(4, 0xFFFF0000));
    }
    const Result named = draw("<\0\2\0\0\0\0\0\0\0\0\0\1\0\1\0\x18\0"s + std::string(60, 'n') + "\1\2\3", 64);
    CHECK(named.pixels == (Pixels{0xFF030201}));

    CHECK(FAILED(draw("no image at all", 64).status));
    CHECK(FAILED(draw("", 64).status));
    CHECK(FAILED(draw("<html></html>", 64).status));
    const auto provider = open("x");
    CHECK(provider->GetThumbnail(64, nullptr, nullptr) == E_POINTER);
    CHECK(FAILED(provider->Initialize(nullptr, STGM_READ)));
}

}  // namespace

void run_picture_tests()
{
    test_svg();
    test_svg_process();
    test_hostile_svg();
    test_slow_repaints();
    test_svg_guard();
    test_images();
    test_thumbnails();
}

}  // namespace previewer::tests
