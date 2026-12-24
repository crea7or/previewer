// DLL entry points and the COM class factory.

#include "core/error.h"
#include "core/graphics.h"
#include "core/preview_window.h"
#include "shell/class_ids.h"
#include "shell/module_lifetime.h"
#include "shell/preview_handler.h"
#include "shell/registration.h"

#include <wrl/implements.h>

#include <algorithm>
#include <string>

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

namespace previewer {
namespace {

class HandlerFactory final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IClassFactory> {
public:
    explicit HandlerFactory(const HandlerClass& handler_class) noexcept : class_{&handler_class} {}

    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** object) noexcept override
    {
        if (object == nullptr) {
            return E_POINTER;
        }
        *object = nullptr;
        if (outer != nullptr) {
            return CLASS_E_NOAGGREGATION;
        }
        if (class_->fallback.kind != DocumentKind::svg) {
            Graphics::preload_fonts();  // while the host prepares the file
        }
        const auto handler = Microsoft::WRL::Make<PreviewHandler>(*class_);
        return handler ? handler.CopyTo(id, object) : E_OUTOFMEMORY;
    }

    IFACEMETHODIMP LockServer(BOOL lock) noexcept override
    {
        lock != FALSE ? ModuleReference::add() : ModuleReference::release();
        return S_OK;
    }

private:
    ModuleReference module_;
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
    if (found == handler_classes.end()) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }
    const auto factory = Microsoft::WRL::Make<HandlerFactory>(*found);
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
