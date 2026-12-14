#include "../../include/gui/WindowedFrontPage.hpp"
#include "../../include/gui/CaptureRow.hpp"
#include "../../include/gui/List.hpp"
#include "../../include/Config.hpp"
#include "../../include/Theme.hpp"
#include "../../include/Utils.hpp"
#include "../../include/Translation.hpp"

#include <cmath>

namespace gsr {
    static const float margin_scale = 0.02f;
    static const float rows_spacing_scale = 0.009f;
    static const float sections_spacing_scale = 0.018f;
    static const float bottom_buttons_spacing_scale = 0.0075f;

    static std::string status_with_timer(const char *status, int64_t seconds) {
        return std::string(status) + "  " + format_duration(seconds);
    }

    static std::unique_ptr<Button> create_bottom_button(const char *text, mgl::Texture *icon, float height, std::function<void()> on_click) {
        auto button = std::make_unique<Button>(get_theme().body_font_desc.c_str(), text, mgl::vec2f(0.0f, height), get_color_theme().widget_bg_color);
        button->set_icon(icon);
        button->on_click = std::move(on_click);
        return button;
    }

    WindowedFrontPage::WindowedFrontPage(const Config &config, const GsrInfo &gsr_info) {
        auto rows_list = std::make_unique<List>(List::Orientation::VERTICAL);
        rows_list->set_spacing(rows_spacing_scale);
        rows_list->add_widget(create_replay_row());
        rows_list->add_widget(create_record_row());

        auto content_list = std::make_unique<List>(List::Orientation::VERTICAL);
        content_list->set_spacing(sections_spacing_scale);
        content_list->add_widget(std::move(rows_list));
        content_list->add_widget(create_cpu_encoding_warning(gsr_info));
        content_list->set_position(mgl::vec2f(get_margin(), get_margin()));
        content_list_ptr = content_list.get();

        add_widget(std::move(content_list));
        add_widget(create_bottom_buttons(config, replay_toggle_button->get_size().y));

        set_hotkeys(config);
        on_window_resized();
    }

    void WindowedFrontPage::set_hotkeys(const Config &config) {
        const float prev_min_width = get_min_width();

        replay_toggle_button->set_description(config.replay_config.start_stop_hotkey.to_string(false, false));
        replay_save_button->set_description(config.replay_config.save_hotkey.to_string(false, false));
        replay_save_1_min_button->set_description(config.replay_config.save_1_min_hotkey.to_string(false, false));
        replay_save_10_min_button->set_description(config.replay_config.save_10_min_hotkey.to_string(false, false));

        record_toggle_button->set_description(config.record_config.start_stop_hotkey.to_string(false, false));
        record_pause_button->set_description(config.record_config.pause_unpause_hotkey.to_string(false, false));

        if(stream_toggle_button)
            stream_toggle_button->set_description(config.streaming_config.start_stop_hotkey.to_string(false, false));

        if(get_min_width() != prev_min_width && on_min_size_changed)
            on_min_size_changed();
    }

    void WindowedFrontPage::on_window_resized() {
        const float margin = get_margin();
        const mgl::vec2f window_size = get_theme().window_size;
        bottom_buttons_ptr->set_position(mgl::vec2f(margin, window_size.y - margin - bottom_buttons_ptr->get_size().y).floor());
        set_rows_width(get_rows_width_for_window_width(window_size.x));
    }

    float WindowedFrontPage::get_min_width() {
        float rows_min_width = std::max(replay_row->get_min_width(), record_row->get_min_width());
        if(stream_row)
            rows_min_width = std::max(rows_min_width, stream_row->get_min_width());
        const float content_min_width = std::max(rows_min_width, bottom_buttons_ptr->get_size().x);
        return std::ceil(content_min_width + get_margin() * 2.0f);
    }

    float WindowedFrontPage::get_height_for_width(float width) {
        set_rows_width(get_rows_width_for_window_width(width));
        const float height = std::ceil(content_list_ptr->get_size().y + get_bottom_area_height() + get_margin() * 2.0f);
        set_rows_width(get_rows_width_for_window_width(get_theme().window_size.x));
        return height;
    }

    void WindowedFrontPage::set_rows_width(float width) {
        replay_row->set_width(width);
        record_row->set_width(width);
        if(stream_row)
            stream_row->set_width(width);
    }

    float WindowedFrontPage::get_rows_width_for_window_width(float window_width) const {
        return std::floor(window_width - get_margin() * 2.0f);
    }

    void WindowedFrontPage::apply_status(const CaptureStatus &status) {
        apply_replay_status(status);
        apply_record_status(status);
        apply_stream_status(status);
    }

    void WindowedFrontPage::apply_replay_status(const CaptureStatus &status) {
        const bool active = status.is_replay_active();
        const bool can_save = active && !status.stopping;
        if(status.is_stopping(RecordingStatus::REPLAY))
            replay_row->set_status(TR("Turning off"), true);
        else
            replay_row->set_status(active ? status_with_timer(TR("On"), status.replay_buffer_seconds) : TR("Off"), active);

        replay_toggle_button->set_text(active ? TR("Turn off") : TR("Turn on"));
        replay_toggle_button->set_icon(active ? &get_theme().stop_texture : &get_theme().play_texture);
        replay_toggle_button->set_enabled(!status.stopping);
        replay_save_button->set_enabled(can_save);
        replay_save_1_min_button->set_enabled(can_save && status.replay_time_seconds >= 60);
        replay_save_10_min_button->set_enabled(can_save && status.replay_time_seconds >= 60 * 10);
    }

    void WindowedFrontPage::apply_record_status(const CaptureStatus &status) {
        const bool active = status.is_recording_active();
        const bool paused = status.is_recording_paused();
        if(status.is_stopping(RecordingStatus::RECORD))
            record_row->set_status(TR("Saving"), true);
        else if(!active)
            record_row->set_status(TR("Not recording"), false);
        else
            record_row->set_status(status_with_timer(paused ? TR("Paused") : TR("Recording"), status.recording_seconds), true);

        record_toggle_button->set_text(active ? TR("Stop and save") : TR("Start"));
        record_toggle_button->set_icon(active ? &get_theme().stop_texture : &get_theme().play_texture);
        record_toggle_button->set_enabled(!status.stopping);
        record_pause_button->set_text(paused ? TR("Unpause") : TR("Pause"));
        record_pause_button->set_icon(paused ? &get_theme().play_texture : &get_theme().pause_texture);
        record_pause_button->set_enabled(status.recording_status == RecordingStatus::RECORD && !status.stopping);
    }

    void WindowedFrontPage::apply_stream_status(const CaptureStatus &status) {
        if(!stream_row || !stream_toggle_button)
            return;
        const bool active = status.is_streaming_active();
        if(status.is_stopping(RecordingStatus::STREAM))
            stream_row->set_status(TR("Stopping"), true);
        else
            stream_row->set_status(active ? status_with_timer(TR("Streaming"), status.streaming_seconds) : TR("Not streaming"), active);

        stream_toggle_button->set_text(active ? TR("Stop") : TR("Start"));
        stream_toggle_button->set_icon(active ? &get_theme().stop_texture : &get_theme().play_texture);
        stream_toggle_button->set_enabled(!status.stopping);
    }

    std::unique_ptr<CaptureRow> WindowedFrontPage::create_replay_row() {
        auto row = std::make_unique<CaptureRow>(TR("Instant Replay"), &get_theme().replay_button_texture, 0.0f);
        row->reserve_width_for_status(TR("Off"));
        row->reserve_width_for_status(status_with_timer(TR("On"), 0));

        replay_toggle_button = row->add_action(&get_theme().play_texture, TR("Turn on"), [this]() {
            trigger_action(FrontPageAction::TOGGLE_REPLAY);
        });
        replay_toggle_button->reserve_width_for_text(TR("Turn off"));

        replay_save_button = row->add_action(&get_theme().save_texture, TR("Save"), [this]() {
            trigger_action(FrontPageAction::SAVE_REPLAY);
        });
        replay_save_1_min_button = row->add_action(&get_theme().save_texture, TR("Save 1 min"), [this]() {
            trigger_action(FrontPageAction::SAVE_REPLAY_1_MIN);
        });
        replay_save_10_min_button = row->add_action(&get_theme().save_texture, TR("Save 10 min"), [this]() {
            trigger_action(FrontPageAction::SAVE_REPLAY_10_MIN);
        });

        row->set_settings_action([this]() {
            trigger_action(FrontPageAction::OPEN_REPLAY_SETTINGS);
        });
        replay_row = row.get();
        return row;
    }

    std::unique_ptr<CaptureRow> WindowedFrontPage::create_record_row() {
        auto row = std::make_unique<CaptureRow>(TR("Record"), &get_theme().record_button_texture, 0.0f);
        row->reserve_width_for_status(TR("Not recording"));
        row->reserve_width_for_status(status_with_timer(TR("Recording"), 0));
        row->reserve_width_for_status(status_with_timer(TR("Paused"), 0));

        record_toggle_button = row->add_action(&get_theme().play_texture, TR("Start"), [this]() {
            trigger_action(FrontPageAction::TOGGLE_RECORD);
        });
        record_toggle_button->reserve_width_for_text(TR("Stop and save"));

        record_pause_button = row->add_action(&get_theme().pause_texture, TR("Pause"), [this]() {
            trigger_action(FrontPageAction::TOGGLE_RECORD_PAUSE);
        });
        record_pause_button->reserve_width_for_text(TR("Unpause"));

        row->set_settings_action([this]() {
            trigger_action(FrontPageAction::OPEN_RECORD_SETTINGS);
        });
        record_row = row.get();
        return row;
    }

    std::unique_ptr<CaptureRow> WindowedFrontPage::create_stream_row() {
        auto row = std::make_unique<CaptureRow>(TR("Livestream"), &get_theme().stream_button_texture, 0.0f);
        row->reserve_width_for_status(TR("Not streaming"));
        row->reserve_width_for_status(status_with_timer(TR("Streaming"), 0));

        stream_toggle_button = row->add_action(&get_theme().play_texture, TR("Start"), [this]() {
            trigger_action(FrontPageAction::TOGGLE_STREAM);
        });
        stream_toggle_button->reserve_width_for_text(TR("Stop"));

        row->set_settings_action([this]() {
            trigger_action(FrontPageAction::OPEN_STREAM_SETTINGS);
        });
        stream_row = row.get();
        return row;
    }

    std::unique_ptr<List> WindowedFrontPage::create_bottom_buttons(const Config &config, float height) {
        auto list = std::make_unique<List>(List::Orientation::HORIZONTAL);
        list->set_spacing(bottom_buttons_spacing_scale);
        list->add_widget(create_bottom_button(TR("Video editor"), &get_theme().video_editor_small_texture, height, [this]() {
            trigger_action(FrontPageAction::OPEN_VIDEO_EDITOR);
        }));
        if(config.screenshot_config.enabled) {
            list->add_widget(create_bottom_button(TR("Screenshot"), &get_theme().screenshot_icon_texture, height, [this]() {
                trigger_action(FrontPageAction::OPEN_SCREENSHOT_SETTINGS);
            }));
        }
        list->add_widget(create_bottom_button(TR("Settings"), &get_theme().settings_small_texture, height, [this]() {
            trigger_action(FrontPageAction::OPEN_SETTINGS);
        }));
        list->add_widget(create_bottom_button(TR("Fullscreen"), &get_theme().fullscreen_texture, height, [this]() {
            trigger_action(FrontPageAction::SWITCH_UI_MODE);
        }));
        bottom_buttons_ptr = list.get();
        return list;
    }

    float WindowedFrontPage::get_margin() const {
        return std::floor(margin_scale * get_theme().scale_height);
    }

    float WindowedFrontPage::get_bottom_area_height() {
        return std::floor(sections_spacing_scale * get_theme().scale_height) + bottom_buttons_ptr->get_size().y;
    }
}
