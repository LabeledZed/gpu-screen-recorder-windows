#pragma once

#include "DesktopEnvironment.hpp"

namespace gsr {
    class DesktopEnvironmentWin32 : public DesktopEnvironment {
    public:
        DesktopEnvironmentWin32() = default;
        ~DesktopEnvironmentWin32() override = default;
        bool start() override { return true; }
        void update() override {}
        FocusedWindow get_focused_window() override;
    };
}
