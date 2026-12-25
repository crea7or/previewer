#pragma once
// Everything the user can do with the keyboard or the menu. Both come from the tables in commands.cpp, so
// a new command needs an entry there and its action in PreviewWindow::run().

#include "core/win.h"

#include <functional>

namespace previewer {

enum class Command : UINT {
    none,
    copy,
    select_all,
    find,
    next_match,
    previous_match,
    outline,
    source,
    canvas,
    switch_theme,
    windows_theme,
    light_theme,
    dark_theme,
    zoom_in,
    zoom_out,
    zoom_reset,
    line_up,
    line_down,
    line_left,
    line_right,
    page_up,
    page_down,
    to_start,
    to_end,
    cancel,
};

struct KeyPress {
    UINT key = 0;
    bool control = false;
    bool shift = false;
};

[[nodiscard]] Command command_for(KeyPress press) noexcept;

// How a command looks in the menu.
struct CommandState {
    bool available = true;  // left out if not
    bool enabled = true;
    bool checked = false;
};

// Shows the menu at a point of the screen and waits. Returns what the user chose.
[[nodiscard]] Command choose_command(HWND window, POINT point, const std::function<CommandState(Command)>& state_of);

}  // namespace previewer
