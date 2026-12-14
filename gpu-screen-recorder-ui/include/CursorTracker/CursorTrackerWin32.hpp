#pragma once

#include "CursorTracker.hpp"

namespace gsr {
    class CursorTrackerWin32 : public CursorTracker {
    public:
        CursorTrackerWin32() = default;
        ~CursorTrackerWin32() override = default;
        void update() override;
        std::optional<CursorInfo> get_latest_cursor_info() override;
    private:
        std::optional<CursorInfo> latest;
    };
}
