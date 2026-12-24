// Tests of what is written to the registry.

#include "tests/test.h"
#include "core/error.h"
#include "formats/format.h"
#include "shell/registration.h"

#include <array>
#include <string>

namespace previewer::tests {
namespace {

// A scratch key that can stand in for HKEY_CURRENT_USER. It is deleted at the end.
class ScratchRegistry {
public:
    ScratchRegistry()
    {
        ::RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &root_, nullptr);
    }
    ~ScratchRegistry()
    {
        leave();
        if (root_ != nullptr) {
            ::RegCloseKey(root_);
            ::RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str());
        }
    }
    ScratchRegistry(const ScratchRegistry&) = delete;
    ScratchRegistry& operator=(const ScratchRegistry&) = delete;
    ScratchRegistry(ScratchRegistry&&) = delete;
    ScratchRegistry& operator=(ScratchRegistry&&) = delete;

    [[nodiscard]] HKEY root() const noexcept { return root_; }

    // Returns false if HKEY_CURRENT_USER still is that of the user.
    [[nodiscard]] bool enter() noexcept
    {
        return root_ != nullptr && ::RegOverridePredefKey(HKEY_CURRENT_USER, root_) == ERROR_SUCCESS;
    }
    void leave() noexcept { ::RegOverridePredefKey(HKEY_CURRENT_USER, nullptr); }

private:
    std::wstring path_ = L"Software\\PreviewerTest" + std::to_wstring(::GetCurrentProcessId());
    HKEY root_ = nullptr;
};

void test_registration()
{
    ScratchRegistry scratch;
    const HKEY root = scratch.root();
    CHECK(root != nullptr);
    if (root == nullptr) {
        return;
    }
    const auto category = [](const std::wstring& extension) {
        return L"Software\\Classes\\" + extension + L"\\ShellEx\\{8895b1c6-b41f-4c1c-a562-0d564250836f}";
    };
    const auto read = [root](const std::wstring& path) {
        std::array<wchar_t, 128> text{};
        DWORD size = sizeof(text);
        ::RegGetValueW(root, path.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text.data(), &size);
        return std::wstring{text.data()};
    };
    const auto exists = [root](const std::wstring& path) {
        HKEY key = nullptr;
        const bool found = ::RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS;
        if (found) {
            ::RegCloseKey(key);
        }
        return found;
    };

    const std::wstring other = L"{11111111-2222-3333-4444-555555555555}";
    ::RegSetKeyValueW(root, category(L".md").c_str(), nullptr, REG_SZ, other.c_str(),
                      static_cast<DWORD>((other.size() + 1) * sizeof(wchar_t)));

    const std::wstring ours = L"{5062ED87-D1C5-4F45-B795-8E567A217584}";  // left by an earlier version
    ::RegSetKeyValueW(root, category(L".html").c_str(), nullptr, REG_SZ, ours.c_str(),
                      static_cast<DWORD>((ours.size() + 1) * sizeof(wchar_t)));

    const auto thumbnail = [](const std::wstring& extension) {
        return L"Software\\Classes\\" + extension + L"\\ShellEx\\{E357FCCD-A995-4576-B01F-234630154E96}";
    };
    ::RegSetKeyValueW(root, thumbnail(L".psd").c_str(), nullptr, REG_SZ, other.c_str(),
                      static_cast<DWORD>((other.size() + 1) * sizeof(wchar_t)));

    const bool is_isolated = scratch.enter();
    CHECK(is_isolated);
    if (!is_isolated) {
        return;  // or this would change the programs of the user
    }
    register_handlers(L"C:\\x\\previewer.dll");
    register_handlers(L"C:\\x\\previewer.dll");  // twice: must not take itself for a previous handler
    const std::wstring markdown = read(category(L".md"));
    CHECK(markdown == L"{6619F149-D8D9-4E09-9899-7A28512330A7}");
    CHECK(read(category(L".rs")) == L"{5062ED87-D1C5-4F45-B795-8E567A217584}");
    CHECK(!exists(L"Software\\Classes\\.html"));
    CHECK(!exists(L"Software\\Classes\\.htm"));
    CHECK(read(category(L".exe")) == read(category(L".rs")));
    CHECK(read(L"Software\\Classes\\.exe").empty());  // Windows must still know how to start programs
    CHECK(read(category(L"batfile")) == read(category(L".rs")));
    CHECK(read(category(L"cmdfile")) == read(category(L".rs")));
    CHECK(read(L"Software\\Classes\\CLSID\\" + markdown + L"\\InprocServer32") == L"C:\\x\\previewer.dll");
    const std::wstring thumbnails = read(thumbnail(L".svg"));
    CHECK(thumbnails == L"{55DE9D06-312F-4E36-A36E-3E960DE3F7C3}");
    CHECK(read(thumbnail(L".psd")) == thumbnails);
    CHECK(!exists(thumbnail(L".md")));
    CHECK(read(L"Software\\Classes\\CLSID\\" + thumbnails + L"\\InprocServer32") == L"C:\\x\\previewer.dll");
    unregister_handlers();
    scratch.leave();

    CHECK(read(category(L".md")) == other);
    CHECK(read(thumbnail(L".psd")) == other);
    CHECK(!exists(L"Software\\Classes\\.svg"));
    CHECK(!exists(L"Software\\Classes\\CLSID\\" + thumbnails));
    CHECK(!exists(L"Software\\Classes\\.rs"));
    CHECK(!exists(L"Software\\Classes\\.exe"));
    CHECK(!exists(L"Software\\Classes\\batfile"));
    CHECK(!exists(L"Software\\Classes\\CLSID\\" + markdown));
}

}  // namespace

void run_registration_tests()
{
    test_registration();
}

}  // namespace previewer::tests
