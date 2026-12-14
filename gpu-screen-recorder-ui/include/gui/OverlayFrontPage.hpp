#pragma once

#include "FrontPage.hpp"

namespace gsr {
    class DropdownButton;
    class List;

    class OverlayFrontPage : public FrontPage {
    public:
        OverlayFrontPage(const Config &config, const GsrInfo &gsr_info, mgl::vec2f size);
        OverlayFrontPage(const OverlayFrontPage&) = delete;
        OverlayFrontPage& operator=(const OverlayFrontPage&) = delete;

        void set_hotkeys(const Config &config) override;
    private:
        void apply_status(const CaptureStatus &status) override;
        void apply_replay_status(const CaptureStatus &status);
        void apply_record_status(const CaptureStatus &status);
        void apply_stream_status(const CaptureStatus &status);

        std::unique_ptr<DropdownButton> create_replay_button(mgl::vec2f size);
        std::unique_ptr<DropdownButton> create_record_button(mgl::vec2f size);
        std::unique_ptr<DropdownButton> create_stream_button(mgl::vec2f size);
        std::unique_ptr<List> create_side_buttons(const Config &config, float height, float spacing_scale);
    private:
        DropdownButton *replay_button = nullptr;
        DropdownButton *record_button = nullptr;
        DropdownButton *stream_button = nullptr;
    };
}
