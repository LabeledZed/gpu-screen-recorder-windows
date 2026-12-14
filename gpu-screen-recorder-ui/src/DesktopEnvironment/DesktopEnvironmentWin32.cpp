#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "../../include/DesktopEnvironment/DesktopEnvironmentWin32.hpp"
#include "../../include/WindowUtils.hpp"
#include "../../include/Win32Compat.hpp"

namespace gsr {

FocusedWindow DesktopEnvironmentWin32::get_focused_window() {
    FocusedWindow fw;
    HWND fg = GetForegroundWindow();
    if(!fg) return fw;
    auto title = get_window_title(nullptr, (Window)fg);
    if(title) fw.title = *title;
    fw.pid = get_window_pid(nullptr, (Window)fg);
    return fw;
}

} // namespace gsr

#endif /* _WIN32 */
