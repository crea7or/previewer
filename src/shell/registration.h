#pragma once

#include <string>

namespace previewer {

// Registers or removes the handlers for the current user.
void register_handlers(const std::wstring& dll_path);
// Goes on after an error and throws the first one at the end.
void unregister_handlers();

}  // namespace previewer
