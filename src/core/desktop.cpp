#include "core/desktop.h"

#include "core/error.h"

#include <shellapi.h>

#include <cstring>
#include <memory>
#include <string_view>

namespace previewer {
namespace {

[[nodiscard]] bool is_safe_url(std::wstring_view url) noexcept
{
    const auto has_scheme = [url](std::wstring_view scheme) {
        return url.size() > scheme.size() &&
               ::CompareStringOrdinal(url.data(), static_cast<int>(scheme.size()), scheme.data(),
                                      static_cast<int>(scheme.size()), TRUE) == CSTR_EQUAL;
    };
    return has_scheme(L"https://") || has_scheme(L"http://") || has_scheme(L"mailto:");
}

}  // namespace

void copy_text(HWND owner, const std::wstring& text)
{
    // Another program may hold the clipboard for a moment.
    constexpr int attempts = 5;
    for (int attempt = 0; ::OpenClipboard(owner) == FALSE; ++attempt) {
        if (attempt == attempts) {
            throw_last_error();
        }
        ::Sleep(10);
    }
    const HRESULT result = guarded([&text] {
        const std::size_t size = (text.size() + 1) * sizeof(wchar_t);
        struct GlobalDeleter {
            void operator()(void* memory) const noexcept { ::GlobalFree(memory); }
        };
        std::unique_ptr<void, GlobalDeleter> memory{::GlobalAlloc(GMEM_MOVEABLE, size)};
        void* target = memory ? ::GlobalLock(memory.get()) : nullptr;
        if (target == nullptr) {
            throw_last_error();
        }
        std::memcpy(target, text.c_str(), size);
        ::GlobalUnlock(memory.get());
        if (::EmptyClipboard() == FALSE || ::SetClipboardData(CF_UNICODETEXT, memory.get()) == nullptr) {
            throw_last_error();
        }
        static_cast<void>(memory.release());  // now owned by the clipboard
    });
    ::CloseClipboard();
    check(result);
}

void open_link(HWND owner, const std::wstring& url)
{
    if (is_safe_url(url)) {
        ::ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

}  // namespace previewer
