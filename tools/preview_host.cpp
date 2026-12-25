// Loads previewer.dll the way Explorer does (class factory, stream, window), without
// registering anything. Shows a file in a window or saves the result as a PNG.

#include "core/error.h"
#include "core/preview_window.h"
#include "core/settings.h"
#include "formats/format.h"
#include "shell/class_ids.h"
#include "views/thumbnail.h"

#include <psapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <thumbcache.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace previewer;
using Clock = std::chrono::steady_clock;

constexpr wchar_t usage[] =
    L"Usage: preview_host <file> [options]\n"
    L"  --dark | --light   theme, without the remembered settings (default: as in Explorer)\n"
    L"  --size WxH         window size in pixels (default 900x1000)\n"
    L"  --png <path>       save a picture and exit\n"
    L"  --pages N          scroll down N pages first\n"
    L"  --end              scroll to the end first\n"
    L"  --source           show the source of a Markdown or SVG file\n"
    L"  --outline          show the list of headings or definitions\n"
    L"  --find TEXT        search for a text first\n"
    L"  --zoom N           zoom in N steps first (negative: out)\n"
    L"  --wait MS          wait before the picture is taken (default 250)\n"
    L"  --thumbnail N      save the thumbnail for a square of N pixels as the picture\n"
    L"  --low-integrity    run with the restricted rights prevhost.exe has\n"
    L"  --stress N         open, resize and close the file N times, then report resource use\n";

struct Options {
    std::filesystem::path file;
    std::filesystem::path png;
    std::optional<COLORREF> background;
    int width = 900;
    int height = 1000;
    int pages = 0;
    int zoom = 0;
    int stress = 0;
    int wait = 250;
    int thumbnail = 0;
    bool end = false;
    bool source = false;
    bool outline = false;
    std::wstring find;
    bool low_integrity = false;
};

// Reads a whole argument. Returns false if it is not a number or outside the limits.
[[nodiscard]] bool read_number(std::wstring_view text, int least, int most, int& number)
{
    std::string digits(text.size(), '\0');
    std::ranges::transform(text, digits.begin(), [](wchar_t ch) { return ch < 128 ? static_cast<char>(ch) : '?'; });
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    return error == std::errc{} && end == digits.data() + digits.size() && number >= least && number <= most;
}

[[nodiscard]] bool read_size(std::wstring_view text, int& width, int& height)
{
    constexpr int most = 16'000;  // about what a texture can have
    const std::size_t middle = text.find(L'x');
    return middle != std::wstring_view::npos && read_number(text.substr(0, middle), 1, most, width) &&
           read_number(text.substr(middle + 1), 1, most, height);
}

[[nodiscard]] std::optional<Options> parse_options(const std::vector<std::wstring>& arguments)
{
    Options options;
    bool is_valid = true;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::wstring& argument = arguments[i];
        const bool has_value = i + 1 < arguments.size();
        if (argument == L"--dark") {
            options.background = RGB(25, 25, 25);
        } else if (argument == L"--light") {
            options.background = RGB(255, 255, 255);
        } else if (argument == L"--low-integrity") {
            options.low_integrity = true;
        } else if (argument == L"--end") {
            options.end = true;
        } else if (argument == L"--source") {
            options.source = true;
        } else if (argument == L"--outline") {
            options.outline = true;
        } else if (argument == L"--find" && has_value) {
            options.find = arguments[++i];
        } else if (argument == L"--png" && has_value) {
            options.png = arguments[++i];
        } else if (argument == L"--pages" && has_value) {
            is_valid &= read_number(arguments[++i], 0, 100'000, options.pages);
        } else if (argument == L"--zoom" && has_value) {
            is_valid &= read_number(arguments[++i], -100, 100, options.zoom);
        } else if (argument == L"--wait" && has_value) {
            is_valid &= read_number(arguments[++i], 0, 600'000, options.wait);
        } else if (argument == L"--thumbnail" && has_value) {
            is_valid &= read_number(arguments[++i], 1, 4096, options.thumbnail);
        } else if (argument == L"--stress" && has_value) {
            is_valid &= read_number(arguments[++i], 1, 1'000'000, options.stress);
        } else if (argument == L"--size" && has_value) {
            is_valid &= read_size(arguments[++i], options.width, options.height);
        } else if (!argument.starts_with(L"--") && options.file.empty()) {
            options.file = argument;
        } else {
            return std::nullopt;
        }
    }
    const bool is_complete = is_valid && !options.file.empty() && (options.thumbnail == 0 || !options.png.empty());
    return is_complete ? std::optional{options} : std::nullopt;
}

[[nodiscard]] ComPtr<IClassFactory> load_factory(REFCLSID id)
{
    std::wstring self(32768, L'\0');
    self.resize(::GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    const auto dll = std::filesystem::path{self}.replace_filename(L"previewer.dll");
    const HMODULE module = ::LoadLibraryExW(dll.c_str(), nullptr, 0);  // stays loaded until exit
    if (module == nullptr) {
        throw_last_error();
    }
    using GetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    const auto get_class_object = reinterpret_cast<GetClassObject>(::GetProcAddress(module, "DllGetClassObject"));
    if (get_class_object == nullptr) {
        throw_last_error();
    }
    ComPtr<IClassFactory> factory;
    check(get_class_object(id, IID_PPV_ARGS(&factory)));
    return factory;
}

void open_file(IUnknown& handler, const std::filesystem::path& file)
{
    ComPtr<IInitializeWithStream> initialize;
    check(handler.QueryInterface(IID_PPV_ARGS(&initialize)));
    ComPtr<IStream> stream;
    check(::SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, nullptr, &stream));
    check(initialize->Initialize(stream.Get(), STGM_READ));
}

[[nodiscard]] ComPtr<IPreviewHandler> create_handler(const std::filesystem::path& file)
{
    const auto type = find_file_type(file.native());
    if (!type) {
        throw HResultError{HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)};
    }
    ComPtr<IPreviewHandler> handler;
    check(load_factory(class_for(*type->format).id)->CreateInstance(nullptr, IID_PPV_ARGS(&handler)));
    open_file(*handler.Get(), file);
    return handler;
}

LRESULT CALLBACK frame_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept
{
    auto* handler = reinterpret_cast<IPreviewHandler*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_SIZE && handler != nullptr) {
        RECT client{};
        ::GetClientRect(window, &client);
        handler->SetRect(&client);
        return 0;
    }
    if (message == WM_DESTROY) {
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(window, message, wparam, lparam);
}

[[nodiscard]] HWND create_frame(const Options& options)
{
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = &frame_proc;
    window_class.hInstance = instance;
    window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = L"PreviewHostFrame";
    ::RegisterClassExW(&window_class);

    const bool capture = !options.png.empty() || options.stress > 0;
    const DWORD style = capture ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    const DWORD extended = capture ? WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST : 0;
    // On screen even for a capture: Windows does not paint windows outside it.
    const int position = capture ? 0 : CW_USEDEFAULT;
    const HWND window = ::CreateWindowExW(extended, L"PreviewHostFrame", options.file.filename().c_str(), style,
                                          position, capture ? 0 : CW_USEDEFAULT, options.width, options.height, nullptr,
                                          nullptr, instance, nullptr);
    if (window == nullptr) {
        throw_last_error();
    }
    ::ShowWindow(window, capture ? SW_SHOWNOACTIVATE : SW_SHOW);
    return window;
}

// Returns false once the application should quit.
bool pump_messages(IPreviewHandler& handler)
{
    MSG message{};
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != FALSE) {
        if (message.message == WM_QUIT) {
            return false;
        }
        const bool is_key = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
        if (!is_key || handler.TranslateAccelerator(&message) != S_OK) {
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
    }
    return true;
}

void pump_for(IPreviewHandler& handler, std::chrono::milliseconds duration)
{
    for (const auto stop = Clock::now() + duration; Clock::now() < stop;) {
        pump_messages(handler);
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}

// The first document of a process appears a little later than its window.
void wait_for_document(IPreviewHandler& handler, HWND preview)
{
    const auto stop = Clock::now() + std::chrono::seconds{10};
    while (::SendMessageW(preview, PreviewWindow::is_loaded, 0, 0) == 0) {
        if (Clock::now() > stop) {
            throw HResultError{HRESULT_FROM_WIN32(ERROR_TIMEOUT)};
        }
        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        pump_messages(handler);
    }
}

void save_png(HBITMAP bitmap, WICBitmapAlphaChannelOption alpha, const std::filesystem::path& path)
{
    ComPtr<IWICImagingFactory> factory;
    check(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmap> source;
    check(factory->CreateBitmapFromHBITMAP(bitmap, nullptr, alpha, &source));
    WICPixelFormatGUID format = alpha == WICBitmapIgnoreAlpha ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    ComPtr<IWICBitmapSource> converted;
    check(::WICConvertBitmapSource(format, source.Get(), &converted));
    ComPtr<IWICStream> stream;
    check(factory->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetPixelFormat(&format));
    check(frame->WriteSource(converted.Get(), nullptr));
    check(frame->Commit());
    check(encoder->Commit());
}

void save_thumbnail(const Options& options)
{
    const auto start = Clock::now();
    ComPtr<IThumbnailProvider> provider;
    check(load_factory(thumbnail_class)->CreateInstance(nullptr, IID_PPV_ARGS(&provider)));
    open_file(*provider.Get(), options.file);
    HBITMAP handle = nullptr;
    WTS_ALPHATYPE alpha = WTSAT_UNKNOWN;
    check(provider->GetThumbnail(static_cast<UINT>(options.thumbnail), &handle, &alpha));
    const UniqueBitmap bitmap{handle};
    ::wprintf(L"thumbnail %.1f ms\n", std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    save_png(bitmap.get(), WICBitmapUsePremultipliedAlpha, options.png);
}

void save_window(HWND window, const Options& options)
{
    const HDC screen = ::GetDC(nullptr);
    const HDC memory = ::CreateCompatibleDC(screen);
    const HBITMAP bitmap = ::CreateCompatibleBitmap(screen, options.width, options.height);
    const HGDIOBJ previous = ::SelectObject(memory, bitmap);
    const bool printed = ::PrintWindow(window, memory, PW_RENDERFULLCONTENT) != FALSE;
    ::SelectObject(memory, previous);

    const HRESULT result = !printed ? E_FAIL : guarded([&] { save_png(bitmap, WICBitmapIgnoreAlpha, options.png); });
    ::DeleteObject(bitmap);
    ::DeleteDC(memory);
    ::ReleaseDC(nullptr, screen);
    check(result);
}

struct ResourceUse {
    DWORD handles = 0;
    DWORD gdi = 0;
    DWORD user = 0;
    std::size_t bytes = 0;
};

[[nodiscard]] ResourceUse resource_use() noexcept
{
    const HANDLE process = ::GetCurrentProcess();
    ResourceUse use;
    ::GetProcessHandleCount(process, &use.handles);
    use.gdi = ::GetGuiResources(process, GR_GDIOBJECTS);
    use.user = ::GetGuiResources(process, GR_USEROBJECTS);
    PROCESS_MEMORY_COUNTERS_EX memory{};
    ::GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory));
    use.bytes = memory.PrivateUsage;
    return use;
}

// Opens and closes previews as a user does who walks through a folder.
void run_stress(const Options& options)
{
    ResourceUse before;
    Clock::duration first{};
    Clock::duration others{};
    const int warm_up = options.stress / 4;
    for (int round = 0; round < options.stress; ++round) {
        if (round == warm_up) {
            before = resource_use();
        }
        const auto handler = create_handler(options.file);
        const HWND frame = create_frame(options);
        RECT bounds{0, 0, 600, 500};
        check(handler->SetWindow(frame, &bounds));
        const auto start = Clock::now();
        check(handler->DoPreview());
        ComPtr<IOleWindow> ole_window;
        check(handler.As(&ole_window));
        HWND preview = nullptr;
        check(ole_window->GetWindow(&preview));
        ::UpdateWindow(preview);
        wait_for_document(*handler.Get(), preview);
        ::UpdateWindow(preview);
        (round == 0 ? first : others) += Clock::now() - start;
        for (const LONG width : {300L, 1L, 0L, 900L}) {
            bounds.right = width;
            check(handler->SetRect(&bounds));
            ::UpdateWindow(preview);
            pump_messages(*handler.Get());
        }
        // Hosts may destroy the parent window before or after Unload.
        const bool window_first = round % 2 == 0;
        if (window_first) {
            ::DestroyWindow(frame);
        }
        check(handler->Unload());
        if (!window_first) {
            ::DestroyWindow(frame);
        }
        pump_messages(*handler.Get());
    }
    const ResourceUse after = resource_use();
    const auto milliseconds = [](Clock::duration time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };
    ::wprintf(L"first preview %.1f ms, later ones %.1f ms; ", milliseconds(first),
              milliseconds(others) / std::max(1, options.stress - 1));
    ::wprintf(L"handles %lu -> %lu, GDI %lu -> %lu, USER %lu -> %lu, private MB %.1f -> %.1f\n", before.handles,
              after.handles, before.gdi, after.gdi, before.user, after.user, before.bytes / 1048576.0,
              after.bytes / 1048576.0);
}

void run(const Options& options)
{
    const auto handler = create_handler(options.file);

    ComPtr<IPreviewHandlerVisuals> visuals;
    if (options.background && SUCCEEDED(handler.As(&visuals))) {
        check(visuals->SetBackgroundColor(*options.background));
    }

    const HWND frame = create_frame(options);
    RECT client{};
    ::GetClientRect(frame, &client);

    const auto start = Clock::now();
    check(handler->SetWindow(frame, &client));
    check(handler->DoPreview());
    ComPtr<IOleWindow> ole_window;
    check(handler.As(&ole_window));
    HWND preview = nullptr;
    check(ole_window->GetWindow(&preview));
    ::UpdateWindow(preview);
    const auto opened = Clock::now();
    wait_for_document(*handler.Get(), preview);
    ::UpdateWindow(preview);
    const auto painted = Clock::now();
    const auto milliseconds = [](Clock::duration time) {
        return std::chrono::duration<double, std::milli>(time).count();
    };
    ::wprintf(L"window %.1f ms, document %.1f ms\n", milliseconds(opened - start), milliseconds(painted - start));

    ::SetWindowLongPtrW(frame, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(handler.Get()));
    // Ctrl or Alt that somebody holds down in another window must not change the keys below.
    std::array<BYTE, 256> keys{};
    ::SetKeyboardState(keys.data());
    if (options.source) {
        ::SendMessageW(preview, WM_KEYDOWN, 'S', 0);
    }
    if (options.outline) {
        ::SendMessageW(preview, WM_KEYDOWN, 'O', 0);
    }
    if (!options.find.empty()) {
        ::SendMessageW(preview, WM_KEYDOWN, VK_F3, 0);  // opens the search box and gives it the focus
        for (const wchar_t ch : options.find) {
            ::SendMessageW(::GetFocus(), WM_CHAR, ch, 0);
        }
    }
    if (options.zoom != 0) {
        const auto wheel = static_cast<WORD>(static_cast<short>(options.zoom * WHEEL_DELTA));
        ::SendMessageW(preview, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, wheel), 0);
    }
    for (int page = 0; page < options.pages; ++page) {
        ::SendMessageW(preview, WM_KEYDOWN, VK_NEXT, 0);
    }
    if (options.end) {
        ::SendMessageW(preview, WM_KEYDOWN, VK_END, 0);
    }

    if (options.png.empty()) {
        check(handler->SetFocus());
        while (pump_messages(*handler.Get())) {
            ::WaitMessage();
        }
    } else {
        pump_for(*handler.Get(), std::chrono::milliseconds{options.wait});
        save_window(frame, options);
        constexpr std::array names{L"nothing", L"picture", L"document", L"source", L"message"};
        const auto content = static_cast<std::size_t>(::SendMessageW(preview, PreviewWindow::is_loaded, 0, 0));
        ::wprintf(L"shows: %ls\n", names.at(content));
    }
    ::SetWindowLongPtrW(frame, GWLP_USERDATA, 0);
    check(handler->Unload());
}

}  // namespace

// Lowers this process to the integrity level at which Explorer runs preview handlers.
[[nodiscard]] bool enter_low_integrity() noexcept
{
    HANDLE token = nullptr;
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_ADJUST_DEFAULT | TOKEN_QUERY, &token) == FALSE) {
        return false;
    }
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_MANDATORY_LABEL_AUTHORITY;
    SID low{};
    ::InitializeSid(&low, &authority, 1);
    *::GetSidSubAuthority(&low, 0) = SECURITY_MANDATORY_LOW_RID;
    TOKEN_MANDATORY_LABEL label{};
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    label.Label.Sid = &low;
    const BOOL done =
        ::SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + ::GetLengthSid(&low));
    ::CloseHandle(token);
    return done != FALSE;
}

int wmain(int count, wchar_t** values)
{
    const auto options = parse_options(std::vector<std::wstring>(values + 1, values + count));
    if (!options) {
        ::fputws(usage, stderr);
        return 2;
    }
    if (options->low_integrity && !enter_low_integrity()) {
        ::fputws(L"Could not lower the integrity level.\n", stderr);
        return 1;
    }
    if (!options->png.empty() || options->stress > 0 || options->background) {
        // Pictures do not depend on the user, and a theme that was asked for comes before the remembered one.
        ::SetEnvironmentVariableW(Settings::off_variable, L"1");
    }
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        return 1;
    }
    const HRESULT result = guarded([&] { options->thumbnail > 0 ? save_thumbnail(*options) : options->stress > 0 ? run_stress(*options) : run(*options); });
    ::CoUninitialize();
    if (FAILED(result)) {
        ::fwprintf(stderr, L"Failed: 0x%08X\n", static_cast<unsigned>(result));
        return 1;
    }
    return 0;
}
