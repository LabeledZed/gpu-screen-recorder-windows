#pragma once

#include "StaticPage.hpp"
#include "../CaptureStatus.hpp"

#include <functional>
#include <memory>

namespace gsr {
    struct Config;
    struct GsrInfo;

    enum class FrontPageAction {
        TOGGLE_REPLAY,
        SAVE_REPLAY,
        SAVE_REPLAY_1_MIN,
        SAVE_REPLAY_10_MIN,
        OPEN_REPLAY_SETTINGS,
        TOGGLE_RECORD,
        TOGGLE_RECORD_PAUSE,
        OPEN_RECORD_SETTINGS,
        TOGGLE_STREAM,
        OPEN_STREAM_SETTINGS,
        OPEN_VIDEO_EDITOR,
        OPEN_SCREENSHOT_SETTINGS,
        OPEN_SETTINGS,
        SWITCH_UI_MODE
    };

    class FrontPage : public StaticPage {
    public:
        FrontPage() = default;
        FrontPage(const FrontPage&) = delete;
        FrontPage& operator=(const FrontPage&) = delete;

        void set_status(const CaptureStatus &status);
        virtual void set_hotkeys(const Config &config) = 0;

        std::function<void(FrontPageAction action)> on_action;
    protected:
        virtual void apply_status(const CaptureStatus &status) = 0;
        void trigger_action(FrontPageAction action);
        static std::unique_ptr<Widget> create_cpu_encoding_warning(const GsrInfo &gsr_info);
    private:
        CaptureStatus status;
        bool status_applied = false;
    };
}
