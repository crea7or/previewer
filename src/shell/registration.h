#pragma once

#include <string>

namespace previewer {

// Registers or removes the handlers for the current user.
void register_handlers(const std::wstring& dll_path);
void unregister_handlers();

}  // namespace previewer
