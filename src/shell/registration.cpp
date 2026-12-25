// Per-user registration under HKEY_CURRENT_USER; no administrator rights needed.
// A handler that already owns a file type is remembered and put back on removal.

#include "shell/registration.h"

#include "core/error.h"
#include "formats/format.h"
#include "shell/class_ids.h"

#include <shlobj.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>

namespace previewer {
namespace {

constexpr wchar_t classes_key[] = L"Software\\Classes\\";
constexpr wchar_t handler_list_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\PreviewHandlers";
constexpr wchar_t preview_handler_category[] = L"{8895b1c6-b41f-4c1c-a562-0d564250836f}";
constexpr wchar_t thumbnail_category[] = L"{E357FCCD-A995-4576-B01F-234630154E96}";
constexpr wchar_t prevhost_app_id[] = L"{6d2b5079-2f0b-48dd-ab7f-97cec514d30b}";  // 64-bit prevhost.exe
constexpr wchar_t previous_value[] = L"PreviewerReplaced";

// Windows has its own preview handler on these file classes, and a handler on the class wins
// over one on the extension. No other extensions use them.
constexpr std::array<std::wstring_view, 2> script_classes{L"batfile", L"cmdfile"};

// Files without an extension, and those with one that no program has claimed. The first is needed as well: it stays
// if the user chooses a program for files without extension. Not "*", which would take archives and videos too.
constexpr std::array<std::wstring_view, 2> unclaimed_classes{L".", L"Unknown"};

// Windows shows these as rendered pages, which is more useful than their source.
[[nodiscard]] bool is_left_to_windows(std::wstring_view extension) noexcept
{
    return extension == L".html" || extension == L".htm";
}

// Calls `action(format, extension)` for all that are supported.
template <typename Action>
void for_each_extension(Action action)
{
    for (const Format* const format : all_formats()) {
        for (const FileName& file : format->file_names) {
            if (file.is_extension()) {
                action(*format, file.name);
            }
        }
    }
}

template <typename Action>
void for_each_class(Action action)
{
    std::ranges::for_each(script_classes, action);
    std::ranges::for_each(unclaimed_classes, action);
}

struct KeyCloser {
    void operator()(HKEY key) const noexcept { ::RegCloseKey(key); }
};
using UniqueKey = std::unique_ptr<std::remove_pointer_t<HKEY>, KeyCloser>;

void check_registry(LSTATUS status)
{
    check(HRESULT_FROM_WIN32(static_cast<unsigned long>(status)));
}

// Removing what is not there is no error.
void check_unless_missing(LSTATUS status)
{
    if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) {
        check_registry(status);
    }
}

[[nodiscard]] UniqueKey create_key(const std::wstring& path)
{
    HKEY key = nullptr;
    check_registry(::RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr,
                                     &key, nullptr));
    return UniqueKey{key};
}

// Null if there is no such key.
[[nodiscard]] UniqueKey open_key(const std::wstring& path)
{
    HKEY key = nullptr;
    check_unless_missing(::RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ | KEY_WRITE, &key));
    return UniqueKey{key};
}

void set_text(HKEY key, const wchar_t* name, std::wstring_view value)
{
    const std::wstring text{value};
    check_registry(::RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()),
                                    static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t))));
}

[[nodiscard]] std::optional<std::wstring> get_text(HKEY key, const wchar_t* name)
{
    DWORD size = 0;
    if (::RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    std::wstring text(size / sizeof(wchar_t), L'\0');
    if (::RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, text.data(), &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    text.resize(size / sizeof(wchar_t));
    while (!text.empty() && text.back() == L'\0') {
        text.pop_back();
    }
    return text;
}

[[nodiscard]] bool is_ours(std::wstring_view id) noexcept
{
    const auto is = [id](const wchar_t* text) {
        return ::CompareStringOrdinal(id.data(), static_cast<int>(id.size()), text, -1, TRUE) == CSTR_EQUAL;
    };
    return is(thumbnail_class_text) ||
           std::ranges::any_of(handler_classes, [&is](const HandlerClass& handler) { return is(handler.id_text); });
}

void delete_key_if_empty(const std::wstring& path)
{
    DWORD subkeys = 0;
    DWORD values = 0;
    const UniqueKey key = open_key(path);
    if (key &&
        ::RegQueryInfoKeyW(key.get(), nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr,
                           nullptr, nullptr) == ERROR_SUCCESS &&
        subkeys == 0 && values == 0) {
        check_unless_missing(::RegDeleteKeyExW(HKEY_CURRENT_USER, path.c_str(), KEY_WOW64_64KEY, 0));
    }
}

UniqueKey register_class(const wchar_t* id, const wchar_t* name, const std::wstring& dll_path)
{
    const std::wstring path = std::wstring{classes_key} + L"CLSID\\" + id;
    UniqueKey class_key = create_key(path);
    set_text(class_key.get(), nullptr, name);

    const UniqueKey server_key = create_key(path + L"\\InprocServer32");
    set_text(server_key.get(), nullptr, dll_path);
    set_text(server_key.get(), L"ThreadingModel", L"Apartment");
    return class_key;
}

void register_handler(const HandlerClass& handler, const std::wstring& dll_path)
{
    const UniqueKey class_key = register_class(handler.id_text, handler.name, dll_path);
    set_text(class_key.get(), L"DisplayName", handler.name);
    set_text(class_key.get(), L"AppID", prevhost_app_id);
    set_text(create_key(handler_list_key).get(), handler.id_text, handler.name);
}

// `name` is an extension or a file class.
void register_type(std::wstring_view name, const wchar_t* category, const wchar_t* id)
{
    const std::wstring path = std::wstring{classes_key} + std::wstring{name} + L"\\ShellEx\\" + category;
    const UniqueKey key = create_key(path);
    if (const auto current = get_text(key.get(), nullptr); current && !current->empty() && !is_ours(*current)) {
        set_text(key.get(), previous_value, *current);
    }
    set_text(key.get(), nullptr, id);
}

void unregister_type(std::wstring_view name, const wchar_t* category)
{
    const std::wstring type_key = std::wstring{classes_key} + std::wstring{name};
    const std::wstring shell_ex = type_key + L"\\ShellEx";
    const std::wstring path = shell_ex + L"\\" + category;
    {
        const UniqueKey key = open_key(path);
        if (!key) {
            return;
        }
        const auto current = get_text(key.get(), nullptr);
        if (!current || !is_ours(*current)) {
            return;  // someone else took over since
        }
        if (const auto previous = get_text(key.get(), previous_value)) {
            set_text(key.get(), nullptr, *previous);
            check_unless_missing(::RegDeleteValueW(key.get(), previous_value));
        } else {
            check_unless_missing(::RegDeleteValueW(key.get(), nullptr));
        }
    }
    delete_key_if_empty(path);
    delete_key_if_empty(shell_ex);
    delete_key_if_empty(type_key);
}

void unregister_class(const wchar_t* id)
{
    const std::wstring path = std::wstring{classes_key} + L"CLSID\\" + id;
    check_unless_missing(::RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()));
}

void notify_shell() noexcept
{
    ::SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

}  // namespace

void register_handlers(const std::wstring& dll_path)
{
    for (const HandlerClass& handler : handler_classes) {
        register_handler(handler, dll_path);
    }
    static_cast<void>(register_class(thumbnail_class_text, thumbnail_class_name, dll_path));
    for_each_extension([](const Format& format, std::wstring_view extension) {
        if (is_left_to_windows(extension)) {
            unregister_type(extension, preview_handler_category);  // earlier versions took it
        } else {
            register_type(extension, preview_handler_category, class_for(format).id_text);
        }
        if (format.thumbnail) {
            register_type(extension, thumbnail_category, thumbnail_class_text);
        }
    });
    for_each_class([](std::wstring_view name) {
        register_type(name, preview_handler_category, class_for(source_format).id_text);
    });
    notify_shell();
}

void unregister_handlers()
{
    HRESULT first_error = S_OK;
    const auto attempt = [&first_error](auto action) {
        const HRESULT result = guarded(action);
        first_error = SUCCEEDED(first_error) ? result : first_error;
    };
    for_each_extension([&attempt](const Format&, std::wstring_view extension) {
        attempt([extension] { unregister_type(extension, preview_handler_category); });
        attempt([extension] { unregister_type(extension, thumbnail_category); });
    });
    for_each_class([&attempt](std::wstring_view name) {
        attempt([name] { unregister_type(name, preview_handler_category); });
    });
    for (const HandlerClass& handler : handler_classes) {
        attempt([&handler] {
            if (const UniqueKey list = open_key(handler_list_key)) {
                check_unless_missing(::RegDeleteValueW(list.get(), handler.id_text));
            }
        });
        attempt([&handler] { unregister_class(handler.id_text); });
    }
    attempt([] { unregister_class(thumbnail_class_text); });
    notify_shell();
    check(first_error);
}

}  // namespace previewer
