#include "../../include/gui/PlaybackBar.hpp"
#include "../../include/gui/MediaControls.hpp"
#include "../../include/gui/VolumeControl.hpp"
#include "../../include/gui/VideoSectionsTimeline.hpp"
#include "../../include/gui/List.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/Theme.hpp"

#include <mglpp/window/Window.hpp>

#include <algorithm>
#include <stdio.h>

namespace gsr {
    static const float track_height_scale = 0.03f;
    static const float section_controls_spacing_scale = 0.015f;
    static const mgl::Color background_color(55, 55, 55, 210);

    static void format_time(double seconds, char *buffer, size_t buffer_size) {
        const int total_seconds = std::max(0, (int)seconds);
        const int hours = total_seconds / 3600;
        const int minutes = (total_seconds / 60) % 60;
        const int remaining_seconds = total_seconds % 60;

        if(hours > 0)
            snprintf(buffer, buffer_size, "%d:%02d:%02d", hours, minutes, remaining_seconds);
        else
            snprintf(buffer, buffer_size, "%d:%02d", minutes, remaining_seconds);
    }

    static void format_progress(double position_seconds, double duration_seconds, char *buffer, size_t buffer_size) {
        char position_str[32];
        format_time(position_seconds, position_str, sizeof(position_str));
        if(duration_seconds <= 0.0) {
            snprintf(buffer, buffer_size, "%s", position_str);
            return;
        }

        char duration_str[32];
        format_time(duration_seconds, duration_str, sizeof(duration_str));
        snprintf(buffer, buffer_size, "%s / %s", position_str, duration_str);
    }

    PlaybackBar::PlaybackBar(SectionControls section_controls) :
        section_controls(section_controls),
        time_text("0:00", get_theme().body_font_desc.c_str()),
        controls_height(get_media_controls_height())
    {
        time_text.set_color(get_color_theme().text_color);
    }

    void PlaybackBar::draw(mgl::Window &window, mgl::FloatRect area, const State &state, const Controls &controls, mgl::vec2f mouse_pos) {
        update_time_text(state.position_seconds, state.duration_seconds);
        const Layout layout = get_layout(area);

        draw_rectangle(window, layout.background.position, layout.background.size, background_color);
        controls.timeline.draw(window, layout.track);

        time_text.set_position(layout.text_position);
        window.draw(time_text);
        section_controls.only_play_sections_checkbox.set_position(layout.only_play_sections_position);
        section_controls.only_play_sections_checkbox.draw(window, mgl::vec2f(0.0f, 0.0f));
        section_controls.buttons.set_position(layout.section_buttons_position);
        section_controls.buttons.draw(window, mgl::vec2f(0.0f, 0.0f));

        mgl::Texture *play_pause_texture = state.paused ? &get_theme().play_texture : &get_theme().pause_texture;
        mgl::Texture *fullscreen_texture = state.fullscreen ? &get_theme().fullscreen_exit_texture : &get_theme().fullscreen_texture;
        draw_media_button(window, layout.play_pause_button, play_pause_texture, layout.play_pause_button.contains(mouse_pos));
        draw_media_button(window, layout.fullscreen_button, fullscreen_texture, layout.fullscreen_button.contains(mouse_pos));
        controls.volume.draw(window, layout.volume, mouse_pos);
    }

    bool PlaybackBar::contains(mgl::FloatRect area, mgl::vec2f point) {
        return get_layout(area).background.contains(point);
    }

    PlaybackBar::Control PlaybackBar::get_control_at(mgl::FloatRect area, const VolumeControl &volume_control, mgl::vec2f point) {
        const Layout layout = get_layout(area);
        if(!layout.background.contains(point))
            return Control::NONE;

        if(layout.play_pause_button.contains(point))
            return Control::PLAY_PAUSE;

        if(layout.fullscreen_button.contains(point))
            return Control::FULLSCREEN;

        if(volume_control.contains(layout.volume, point))
            return Control::VOLUME;

        return is_in_media_track_area(layout.track, layout.track_area, point) ? Control::SEEK : Control::NONE;
    }

    mgl::FloatRect PlaybackBar::get_track_rect(mgl::FloatRect area) {
        return get_layout(area).track;
    }

    mgl::FloatRect PlaybackBar::get_volume_rect(mgl::FloatRect area) {
        return get_layout(area).volume;
    }

    PlaybackBar::Layout PlaybackBar::get_layout(mgl::FloatRect area) {
        const float padding = get_media_controls_padding();
        const float track_height = (int)(track_height_scale * get_theme().scale_height);
        const mgl::vec2f button_size(controls_height, controls_height);
        const float volume_width = VolumeControl::get_width(controls_height);
        const SectionControlsRows section_rows = get_section_controls_rows(area.size.x);
        const float background_height = padding + track_height + controls_height + section_rows.height_below_controls;

        Layout layout;
        layout.background = mgl::FloatRect(
            mgl::vec2f(area.position.x, area.position.y + area.size.y - background_height).floor(),
            mgl::vec2f(area.size.x, background_height).floor());
        layout.track_area = mgl::FloatRect(layout.background.position, mgl::vec2f(layout.background.size.x, padding + track_height));
        layout.track = mgl::FloatRect(
            layout.background.position + mgl::vec2f(padding, padding),
            mgl::vec2f(std::max(0.0f, layout.background.size.x - padding * 2.0f), track_height));

        const float controls_y = layout.track_area.position.y + layout.track_area.size.y;
        const float background_end_x = layout.background.position.x + layout.background.size.x;
        layout.play_pause_button = mgl::FloatRect(mgl::vec2f(layout.background.position.x, controls_y), button_size);
        layout.text_position = mgl::vec2f(layout.play_pause_button.position.x + button_size.x + padding, controls_y + padding).floor();
        layout.fullscreen_button = mgl::FloatRect(mgl::vec2f(background_end_x - button_size.x, controls_y), button_size);
        layout.volume = mgl::FloatRect(
            mgl::vec2f(layout.fullscreen_button.position.x - padding - volume_width, controls_y),
            mgl::vec2f(volume_width, controls_height));

        position_section_controls(layout, section_rows, controls_y);
        return layout;
    }

    PlaybackBar::SectionControlsRows PlaybackBar::get_section_controls_rows(float bar_width) {
        const float padding = get_media_controls_padding();
        const float section_controls_spacing = section_controls_spacing_scale * get_theme().scale_height;
        const float buttons_spacing = section_controls.buttons.get_spacing();
        const float controls_row_end_x = bar_width - controls_height - padding - VolumeControl::get_width(controls_height) - section_controls_spacing;

        SectionControlsRows rows;
        rows.checkbox_size = section_controls.only_play_sections_checkbox.get_size();
        section_controls.buttons.set_wrap_width(0.0f);
        rows.buttons_size = section_controls.buttons.get_size();
        rows.checkbox_inline_x = controls_height + padding + reserved_text_width + section_controls_spacing;
        rows.buttons_inline_x = rows.checkbox_inline_x + rows.checkbox_size.x + buttons_spacing;
        rows.checkbox_inline = rows.checkbox_inline_x + rows.checkbox_size.x <= controls_row_end_x;
        rows.buttons_inline = rows.checkbox_inline && rows.buttons_inline_x + rows.buttons_size.x <= controls_row_end_x;
        if(rows.buttons_inline)
            return rows;

        section_controls.buttons.set_wrap_width(std::max(0.0f, bar_width - padding * 2.0f));
        rows.buttons_size = section_controls.buttons.get_size();
        rows.height_below_controls = rows.buttons_size.y + padding;
        if(!rows.checkbox_inline)
            rows.height_below_controls += rows.checkbox_size.y + buttons_spacing;
        return rows;
    }

    void PlaybackBar::position_section_controls(Layout &layout, const SectionControlsRows &rows, float controls_y) {
        const float padding = get_media_controls_padding();
        const float bar_x = layout.background.position.x;
        const float controls_row_center_y = controls_y + controls_height * 0.5f;
        float below_controls_y = controls_y + controls_height;

        if(rows.checkbox_inline) {
            layout.only_play_sections_position = mgl::vec2f(bar_x + rows.checkbox_inline_x, controls_row_center_y - rows.checkbox_size.y * 0.5f).floor();
        } else {
            layout.only_play_sections_position = mgl::vec2f(bar_x + padding, below_controls_y).floor();
            below_controls_y += rows.checkbox_size.y + section_controls.buttons.get_spacing();
        }

        if(rows.buttons_inline)
            layout.section_buttons_position = mgl::vec2f(bar_x + rows.buttons_inline_x, controls_row_center_y - rows.buttons_size.y * 0.5f).floor();
        else
            layout.section_buttons_position = mgl::vec2f(bar_x + padding, below_controls_y).floor();
    }

    void PlaybackBar::update_time_text(double position_seconds, double duration_seconds) {
        char text[80];
        if(duration_seconds != reserved_text_duration_seconds) {
            reserved_text_duration_seconds = duration_seconds;
            format_progress(duration_seconds, duration_seconds, text, sizeof(text));
            reserved_text_width = mgl::Text(text, get_theme().body_font_desc.c_str()).get_bounds().size.x;
        }

        format_progress(position_seconds, duration_seconds, text, sizeof(text));
        if(time_text.get_string() != text)
            time_text.set_string(text);
    }
}
