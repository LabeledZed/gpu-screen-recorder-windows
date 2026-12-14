#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstring>

#include "../../include/CursorTracker/CursorTrackerWin32.hpp"
#include "../../include/Win32Compat.hpp"

namespace gsr {

void CursorTrackerWin32::update() {
    POINT pt;
    if(!GetCursorPos(&pt))
        return;

    CursorInfo info;
    info.position = { pt.x, pt.y };
    HMONITOR hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if(GetMonitorInfoW(hmon, (LPMONITORINFO)&mi)) {
        std::string dev = win32_wide_to_utf8(mi.szDevice);
        if(dev.rfind("\\\\.\\", 0) == 0)
            dev = dev.substr(4);
        info.monitor_name = std::move(dev);
    }
    latest = std::move(info);
}

std::optional<CursorInfo> CursorTrackerWin32::get_latest_cursor_info() {
    update();
    return latest;
}

} // namespace gsr

#endif /* _WIN32 */
