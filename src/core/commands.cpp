#include "core/commands.h"

#include <algorithm>
#include <array>
#include <memory>
#include <type_traits>

namespace previewer {
namespace {

struct KeyBinding {
    UINT key;
    bool control;
    Command command;
};

constexpr auto key_bindings = std::to_array<KeyBinding>({
    {VK_OEM_PLUS, true, Command::zoom_in},
    {VK_ADD, true, Command::zoom_in},
    {VK_OEM_MINUS, true, Command::zoom_out},
    {VK_SUBTRACT, true, Command::zoom_out},
    {L'0', true, Command::zoom_reset},
    {VK_NUMPAD0, true, Command::zoom_reset},
    {VK_HOME, true, Command::to_start},
    {VK_END, true, Command::to_end},
    {L'A', true, Command::select_all},
    {L'C', true, Command::copy},
    {VK_INSERT, true, Command::copy},
    {L'F', true, Command::find},
    {VK_UP, false, Command::line_up},
    {VK_DOWN, false, Command::line_down},
    {VK_LEFT, false, Command::line_left},
    {VK_RIGHT, false, Command::line_right},
    {VK_PRIOR, false, Command::page_up},
    {VK_NEXT, false, Command::page_down},
    {VK_SPACE, false, Command::page_down},
    {VK_HOME, false, Command::to_start},
    {VK_END, false, Command::to_end},
    {VK_F3, false, Command::next_match},  // the previous one with Shift
    {VK_ESCAPE, false, Command::cancel},
    {L'S', false, Command::source},
    {L'O', false, Command::outline},
    {L'B', false, Command::canvas},
    {L'T', false, Command::switch_theme},
});

struct MenuItem {
    Command command;
    const wchar_t* text;
    int group;  // a line separates the groups
};

constexpr auto menu_items = std::to_array<MenuItem>({
    {Command::copy, L"&Copy\tCtrl+C", 1},
    {Command::select_all, L"Select &all\tCtrl+A", 1},
    {Command::find, L"&Find\tCtrl+F", 1},
    {Command::outline, L"&Outline\tO", 2},
    {Command::source, L"&Source\tS", 2},
    {Command::canvas, L"Dark &background\tB", 2},
    {Command::windows_theme, L"Theme of &Windows", 3},
    {Command::light_theme, L"&Light theme", 3},
    {Command::dark_theme, L"&Dark theme", 3},
});

struct MenuDeleter {
    void operator()(HMENU menu) const noexcept { ::DestroyMenu(menu); }
};

}  // namespace

Command command_for(KeyPress press) noexcept
{
    const auto found = std::ranges::find_if(key_bindings, [press](const KeyBinding& binding) {
        return binding.key == press.key && binding.control == press.control;
    });
    if (found == key_bindings.end()) {
        return Command::none;
    }
    return found->command == Command::next_match && press.shift ? Command::previous_match : found->command;
}

Command choose_command(HWND window, POINT point, const std::function<CommandState(Command)>& state_of)
{
    const std::unique_ptr<std::remove_pointer_t<HMENU>, MenuDeleter> menu{::CreatePopupMenu()};
    if (!menu) {
        return Command::none;
    }
    int group = menu_items.front().group;
    for (const MenuItem& item : menu_items) {
        const CommandState state = state_of(item.command);
        if (!state.available) {
            continue;
        }
        if (item.group != group) {
            ::AppendMenuW(menu.get(), MF_SEPARATOR, 0, nullptr);
            group = item.group;
        }
        const UINT flags = static_cast<UINT>(MF_STRING) | (state.enabled ? MF_ENABLED : MF_GRAYED) |
                           (state.checked ? MF_CHECKED : MF_UNCHECKED);
        ::AppendMenuW(menu.get(), flags, static_cast<UINT_PTR>(item.command), item.text);
    }
    return static_cast<Command>(
        ::TrackPopupMenu(menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, window, nullptr));
}

}  // namespace previewer
