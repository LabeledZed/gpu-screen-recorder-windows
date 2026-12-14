#include "../../include/gui/OverlayFrontPage.hpp"
#include "../../include/gui/DropdownButton.hpp"
#include "../../include/gui/Button.hpp"
#include "../../include/gui/List.hpp"
#include "../../include/Config.hpp"
#include "../../include/Theme.hpp"
#include "../../include/Utils.hpp"
#include "../../include/Translation.hpp"

#include <mglpp/graphics/Text.hpp>

#include <cmath>

namespace gsr {
    static std::unique_ptr<Button> create_side_button(int size, mgl::Texture *icon, float icon_padding_scale, std::function<void()> on_click) {
        auto button = std::make_unique<Button>(get_theme().title_font_desc.c_str(), "", mgl::vec2f(size, size), mgl::Color(0, 0, 0, 180));
        button->set_bg_hover_color(mgl::Color(0, 0, 0, 255));
        button->set_icon(icon);
        button->set_icon_padding_scale(icon_padding_scale);
        button->on_click = std::move(on_click);
        return button;
    }

    static std::string format_timer(bool active, int64_t seconds) {
        return active ? format_duration(seconds) : "";
    }

    OverlayFrontPage::OverlayFrontPage(const Config &config, const GsrInfo &gsr_info, mgl::vec2f size) {
        const int button_height = size.y / 5.0f;
        const mgl::vec2f button_size(button_height, button_height);

        auto main_buttons_list = std::make_unique<List>(List::Orientation::HORIZONTAL);
        const float main_buttons_spacing_scale = config.main_config.rounded_corners ? 0.004f : 0.0f;
        main_buttons_list->set_spacing(main_buttons_spacing_scale);
        main_buttons_list->add_widget(create_replay_button(button_size));
        main_buttons_list->add_widget(create_record_button(button_size));

        const mgl::vec2f main_buttons_size = main_buttons_list->get_size();
        const mgl::vec2f main_buttons_position = (mgl::vec2f(size.x * 0.5f, size.y * 0.25f) - main_buttons_size * 0.5f).floor();
        main_buttons_list->set_position(main_buttons_position);
        add_widget(std::move(main_buttons_list));

        auto side_buttons_list = create_side_buttons(config, main_buttons_size.y, main_buttons_spacing_scale);
        const mgl::vec2f side_buttons_list_size = side_buttons_list->get_size();
        const float side_button_size = side_buttons_list->get_child_widget_by_index(0)->get_size().x;
        const mgl::vec2f main_buttons_top_right = main_buttons_position + mgl::vec2f(main_buttons_size.x, 0.0f);
        side_buttons_list->set_position((main_buttons_top_right + mgl::vec2f(side_button_size * 0.333f, (main_buttons_size.y - side_buttons_list_size.y) * 0.5f)).floor());
        add_widget(std::move(side_buttons_list));

        auto cpu_encoding_warning = create_cpu_encoding_warning(gsr_info);
        const mgl::vec2f cpu_encoding_warning_size = cpu_encoding_warning->get_size();
        const float bottom_margin = 2.0f*mgl::Text::get_font_size_from_font_description(get_theme().body_font_desc.c_str());
        cpu_encoding_warning->set_position(mgl::vec2f(size.x * 0.5f - cpu_encoding_warning_size.x * 0.5f, size.y - cpu_encoding_warning_size.y - bottom_margin).floor());
        add_widget(std::move(cpu_encoding_warning));

        set_hotkeys(config);
    }

    void OverlayFrontPage::set_hotkeys(const Config &config) {
        replay_button->set_item_description("start", config.replay_config.start_stop_hotkey.to_string(false, false));
        replay_button->set_item_description("save", config.replay_config.save_hotkey.to_string(false, false));
        replay_button->set_item_description("save_1_min", config.replay_config.save_1_min_hotkey.to_string(false, false));
        replay_button->set_item_description("save_10_min", config.replay_config.save_10_min_hotkey.to_string(false, false));

        record_button->set_item_description("start", config.record_config.start_stop_hotkey.to_string(false, false));
        record_button->set_item_description("pause", config.record_config.pause_unpause_hotkey.to_string(false, false));

        if(stream_button)
            stream_button->set_item_description("start", config.streaming_config.start_stop_hotkey.to_string(false, false));
    }

    void OverlayFrontPage::apply_status(const CaptureStatus &status) {
        apply_replay_status(status);
        apply_record_status(status);
        apply_stream_status(status);
    }

    void OverlayFrontPage::apply_replay_status(const CaptureStatus &status) {
        const bool active = status.is_replay_active();
        const bool can_save = active && !status.stopping;
        replay_button->set_item_label("start", active ? TR("Turn off") : TR("Turn on"));
        replay_button->set_item_icon("start", active ? &get_theme().stop_texture : &get_theme().play_texture);
        replay_button->set_item_enabled("start", !status.stopping);
        replay_button->set_activated(active);
        if(status.is_stopping(RecordingStatus::REPLAY))
            replay_button->set_description(TR("Turning off"));
        else
            replay_button->set_description(active ? TR("On") : TR("Off"));
        replay_button->set_item_enabled("save", can_save);
        replay_button->set_item_enabled("save_1_min", can_save && status.replay_time_seconds >= 60);
        replay_button->set_item_enabled("save_10_min", can_save && status.replay_time_seconds >= 60 * 10);
        replay_button->set_text_above(format_timer(active, status.replay_buffer_seconds));
    }

    void OverlayFrontPage::apply_record_status(const CaptureStatus &status) {
        const bool active = status.is_recording_active();
        const bool paused = status.is_recording_paused();
        record_button->set_item_label("start", active ? TR("Stop and save") : TR("Start"));
        record_button->set_item_icon("start", active ? &get_theme().stop_texture : &get_theme().play_texture);
        record_button->set_item_enabled("start", !status.stopping);
        record_button->set_activated(active);

        if(status.is_stopping(RecordingStatus::RECORD))
            record_button->set_description(TR("Saving"));
        else if(!active)
            record_button->set_description(TR("Not recording"));
        else if(paused)
            record_button->set_description(TR("Paused"));
        else
            record_button->set_description(TR("Recording"));

        record_button->set_item_label("pause", paused ? TR("Unpause") : TR("Pause"));
        record_button->set_item_icon("pause", paused ? &get_theme().play_texture : &get_theme().pause_texture);
        record_button->set_item_enabled("pause", status.recording_status == RecordingStatus::RECORD && !status.stopping);
        record_button->set_text_above(format_timer(active, status.recording_seconds));
    }

    void OverlayFrontPage::apply_stream_status(const CaptureStatus &status) {
        if(!stream_button)
            return;
        const bool active = status.is_streaming_active();
        stream_button->set_item_label("start", active ? TR("Stop") : TR("Start"));
        stream_button->set_item_icon("start", active ? &get_theme().stop_texture : &get_theme().play_texture);
        stream_button->set_item_enabled("start", !status.stopping);
        stream_button->set_activated(active);
        if(status.is_stopping(RecordingStatus::STREAM))
            stream_button->set_description(TR("Stopping"));
        else
            stream_button->set_description(active ? TR("Streaming") : TR("Not streaming"));
        stream_button->set_text_above(format_timer(active, status.streaming_seconds));
    }

    std::unique_ptr<DropdownButton> OverlayFrontPage::create_replay_button(mgl::vec2f size) {
        auto button = std::make_unique<DropdownButton>(get_theme().title_font_desc.c_str(), get_theme().body_font_desc.c_str(), TR("Instant Replay"), TR("Off"), &get_theme().replay_button_texture, size);
        button->add_item(TR("Turn on"), "start");
        button->add_item(TR("Save"), "save");
        button->add_item(TR("Save 1 min"), "save_1_min");
        button->add_item(TR("Save 10 min"), "save_10_min");
        button->add_item(TR("Settings"), "settings");
        button->set_item_icon("start", &get_theme().play_texture);
        button->set_item_icon("save", &get_theme().save_texture);
        button->set_item_icon("save_1_min", &get_theme().save_texture);
        button->set_item_icon("save_10_min", &get_theme().save_texture);
        button->set_item_icon("settings", &get_theme().settings_extra_small_texture);
        button->on_click = [this](const std::string &id) {
            if(id == "settings")
                trigger_action(FrontPageAction::OPEN_REPLAY_SETTINGS);
            else if(id == "save")
                trigger_action(FrontPageAction::SAVE_REPLAY);
            else if(id == "save_1_min")
                trigger_action(FrontPageAction::SAVE_REPLAY_1_MIN);
            else if(id == "save_10_min")
                trigger_action(FrontPageAction::SAVE_REPLAY_10_MIN);
            else if(id == "start")
                trigger_action(FrontPageAction::TOGGLE_REPLAY);
        };
        button->set_item_enabled("save", false);
        button->set_item_enabled("save_1_min", false);
        button->set_item_enabled("save_10_min", false);
        replay_button = button.get();
        return button;
    }

    std::unique_ptr<DropdownButton> OverlayFrontPage::create_record_button(mgl::vec2f size) {
        auto button = std::make_unique<DropdownButton>(get_theme().title_font_desc.c_str(), get_theme().body_font_desc.c_str(), TR("Record"), TR("Not recording"), &get_theme().record_button_texture, size);
        button->add_item(TR("Start"), "start");
        button->add_item(TR("Pause"), "pause");
        button->add_item(TR("Settings"), "settings");
        button->set_item_icon("start", &get_theme().play_texture);
        button->set_item_icon("pause", &get_theme().pause_texture);
        button->set_item_icon("settings", &get_theme().settings_extra_small_texture);
        button->on_click = [this](const std::string &id) {
            if(id == "settings")
                trigger_action(FrontPageAction::OPEN_RECORD_SETTINGS);
            else if(id == "pause")
                trigger_action(FrontPageAction::TOGGLE_RECORD_PAUSE);
            else if(id == "start")
                trigger_action(FrontPageAction::TOGGLE_RECORD);
        };
        button->set_item_enabled("pause", false);
        record_button = button.get();
        return button;
    }

    std::unique_ptr<DropdownButton> OverlayFrontPage::create_stream_button(mgl::vec2f size) {
        auto button = std::make_unique<DropdownButton>(get_theme().title_font_desc.c_str(), get_theme().body_font_desc.c_str(), TR("Livestream"), TR("Not streaming"), &get_theme().stream_button_texture, size);
        button->add_item(TR("Start"), "start");
        button->add_item(TR("Settings"), "settings");
        button->set_item_icon("start", &get_theme().play_texture);
        button->set_item_icon("settings", &get_theme().settings_extra_small_texture);
        button->on_click = [this](const std::string &id) {
            if(id == "settings")
                trigger_action(FrontPageAction::OPEN_STREAM_SETTINGS);
            else if(id == "start")
                trigger_action(FrontPageAction::TOGGLE_STREAM);
        };
        stream_button = button.get();
        return button;
    }

    std::unique_ptr<List> OverlayFrontPage::create_side_buttons(const Config &config, float height, float spacing_scale) {
        const int num_side_buttons = 3;
        const float spacing = std::floor(spacing_scale * get_theme().scale_height);
        const int side_button_size = (height - spacing * (num_side_buttons - 1)) / num_side_buttons;

        auto list = std::make_unique<List>(List::Orientation::VERTICAL);
        list->set_spacing(spacing_scale);
        list->add_widget(create_side_button(side_button_size, &get_theme().video_editor_small_texture, 1.2f, [this]() {
            trigger_action(FrontPageAction::OPEN_VIDEO_EDITOR);
        }));
        if(config.screenshot_config.enabled) {
            list->add_widget(create_side_button(side_button_size, &get_theme().screenshot_small_texture, 1.2f, [this]() {
                trigger_action(FrontPageAction::OPEN_SCREENSHOT_SETTINGS);
            }));
        }
        list->add_widget(create_side_button(side_button_size, &get_theme().settings_small_texture, 1.0f, [this]() {
            trigger_action(FrontPageAction::OPEN_SETTINGS);
        }));
        return list;
    }
}
