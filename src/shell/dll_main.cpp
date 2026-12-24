// DLL entry points and the COM class factory.

#include "core/error.h"
#include "core/graphics.h"
#include "core/preview_window.h"
#include "shell/class_ids.h"
#include "shell/module_lifetime.h"
#include "shell/preview_handler.h"
#include "shell/registration.h"
#include "shell/thumbnail_provider.h"

#include <wrl/implements.h>

#include <algorithm>
#include <string>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

using Creator = HRESULT (*)(const HandlerClass* handler_class, REFIID id, void** object) noexcept;

HRESULT create_handler(const HandlerClass* handler_class, REFIID id, void** object) noexcept
{
    if (handler_class->fallback.kind != DocumentKind::svg) {
        Graphics::preload_fonts();  // while the host prepares the file
    }
    const auto handler = Microsoft::WRL::Make<PreviewHandler>(*handler_class);
    return handler ? handler.CopyTo(id, object) : E_OUTOFMEMORY;
}

HRESULT create_thumbnail_provider(const HandlerClass*, REFIID id, void** object) noexcept
{
    const auto provider = Microsoft::WRL::Make<ThumbnailProvider>();
    return provider ? provider.CopyTo(id, object) : E_OUTOFMEMORY;
}

class Factory final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IClassFactory> {
public:
    explicit Factory(Creator create, const HandlerClass* handler_class = nullptr) noexcept
        : create_{create}, class_{handler_class}
    {
    }

    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** object) noexcept override
    {
        if (object == nullptr) {
            return E_POINTER;
        }
        *object = nullptr;
        if (outer != nullptr) {
            return CLASS_E_NOAGGREGATION;
        }
        return create_(class_, id, object);
    }

    IFACEMETHODIMP LockServer(BOOL lock) noexcept override
    {
        lock != FALSE ? ModuleReference::add() : ModuleReference::release();
        return S_OK;
    }

private:
    ModuleReference module_;
    Creator create_;
    const HandlerClass* class_;
};

[[nodiscard]] std::wstring module_path()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = ::GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path.data(),
                                                  static_cast<DWORD>(path.size()));
        if (length == 0) {
            throw_last_error();
        }
        if (length < path.size()) {
            path.resize(length);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

}  // namespace
}  // namespace previewer

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, void* reserved)
{
    if (reason == DLL_PROCESS_ATTACH) {
        ::DisableThreadLibraryCalls(module);
    } else if (reason == DLL_PROCESS_DETACH && reserved == nullptr) {
        previewer::PreviewWindow::unregister_class();
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID class_id, REFIID interface_id, void** object)
{
    using namespace previewer;
    if (object == nullptr) {
        return E_POINTER;
    }
    *object = nullptr;
    const auto found = std::ranges::find_if(
        handler_classes, [&](const HandlerClass& handler) { return ::IsEqualCLSID(handler.id, class_id) != FALSE; });
    const bool is_thumbnail = ::IsEqualCLSID(class_id, thumbnail_class) != FALSE;
    if (found == handler_classes.end() && !is_thumbnail) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    const auto factory = is_thumbnail ? Microsoft::WRL::Make<Factory>(&create_thumbnail_provider)
                                      : Microsoft::WRL::Make<Factory>(&create_handler, &*found);
    return factory ? factory.CopyTo(interface_id, object) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow()
{
    if (previewer::ModuleReference::any()) {
        return S_FALSE;
    }
    previewer::Graphics::release_shared();
    return S_OK;
}

STDAPI DllRegisterServer()
{
    return previewer::guarded([] { previewer::register_handlers(previewer::module_path()); });
}

STDAPI DllUnregisterServer()
{
    return previewer::guarded([] { previewer::unregister_handlers(); });
}
