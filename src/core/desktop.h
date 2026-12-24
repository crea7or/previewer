#pragma once
// What a preview does outside its own window.

#include "core/win.h"

#include <string>

namespace previewer {

// Puts the text on the clipboard. Throws if another program does not let go of it.
void copy_text(HWND owner, const std::wstring& text);

// Opens links to the web and mail addresses, and nothing else: a document can contain any address.
void open_link(HWND owner, const std::wstring& url);

}  // namespace previewer
