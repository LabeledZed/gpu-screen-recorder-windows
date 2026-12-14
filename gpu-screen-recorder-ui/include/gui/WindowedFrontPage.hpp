#pragma once

#include "FrontPage.hpp"

namespace gsr {
    class ActionButton;
    class CaptureRow;
    class List;

    class WindowedFrontPage : public FrontPage {
    public:
        WindowedFrontPage(const Config &config, const GsrInfo &gsr_info);
        WindowedFrontPage(const WindowedFrontPage&) = delete;
        WindowedFrontPage& operator=(const WindowedFrontPage&) = delete;

        void set_hotkeys(const Config &config) override;
        void on_window_resized() override;

        float get_min_width();
        float get_height_for_width(float width);

        std::function<void()> on_min_size_changed;
    private:
        void set_rows_width(float width);
        float get_rows_width_for_window_width(float window_width) const;
        void apply_status(const CaptureStatus &status) override;
        void apply_replay_status(const CaptureStatus &status);
        void apply_record_status(const CaptureStatus &status);
        void apply_stream_status(const CaptureStatus &status);

        std::unique_ptr<CaptureRow> create_replay_row();
        std::unique_ptr<CaptureRow> create_record_row();
        std::unique_ptr<CaptureRow> create_stream_row();
        std::unique_ptr<List> create_bottom_buttons(const Config &config, float height);
        float get_margin() const;
        float get_bottom_area_height();
    private:
        List *content_list_ptr = nullptr;
        List *bottom_buttons_ptr = nullptr;
        CaptureRow *replay_row = nullptr;
        CaptureRow *record_row = nullptr;
        CaptureRow *stream_row = nullptr;

        ActionButton *replay_toggle_button = nullptr;
        ActionButton *replay_save_button = nullptr;
        ActionButton *replay_save_1_min_button = nullptr;
        ActionButton *replay_save_10_min_button = nullptr;
        ActionButton *record_toggle_button = nullptr;
        ActionButton *record_pause_button = nullptr;
        ActionButton *stream_toggle_button = nullptr;
    };
}
