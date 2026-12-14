#pragma once

#include <mglpp/graphics/Text.hpp>
#include <mglpp/system/FloatRect.hpp>

namespace mgl {
    class Window;
    class Texture;
}

namespace gsr {
    class VolumeControl;
    class VideoSectionsTimeline;
    class Widget;
    class List;

    class PlaybackBar {
    public:
        enum class Control {
            NONE,
            PLAY_PAUSE,
            SEEK,
            VOLUME,
            FULLSCREEN
        };

        struct State {
            double position_seconds = 0.0;
            double duration_seconds = 0.0;
            bool paused = false;
            bool fullscreen = false;
        };

        struct Controls {
            const VolumeControl &volume;
            const VideoSectionsTimeline &timeline;
        };

        struct SectionControls {
            Widget &only_play_sections_checkbox;
            List &buttons;
        };

        PlaybackBar(SectionControls section_controls);
        PlaybackBar(const PlaybackBar&) = delete;
        PlaybackBar& operator=(const PlaybackBar&) = delete;

        void draw(mgl::Window &window, mgl::FloatRect area, const State &state, const Controls &controls, mgl::vec2f mouse_pos);
        bool contains(mgl::FloatRect area, mgl::vec2f point);
        Control get_control_at(mgl::FloatRect area, const VolumeControl &volume_control, mgl::vec2f point);
        mgl::FloatRect get_track_rect(mgl::FloatRect area);
        mgl::FloatRect get_volume_rect(mgl::FloatRect area);
    private:
        struct Layout {
            mgl::FloatRect background;
            mgl::FloatRect track_area;
            mgl::FloatRect track;
            mgl::FloatRect play_pause_button;
            mgl::vec2f text_position;
            mgl::FloatRect volume;
            mgl::FloatRect fullscreen_button;
            mgl::vec2f only_play_sections_position;
            mgl::vec2f section_buttons_position;
        };

        struct SectionControlsRows {
            mgl::vec2f checkbox_size;
            mgl::vec2f buttons_size;
            float checkbox_inline_x = 0.0f;
            float buttons_inline_x = 0.0f;
            bool checkbox_inline = false;
            bool buttons_inline = false;
            float height_below_controls = 0.0f;
        };

        Layout get_layout(mgl::FloatRect area);
        SectionControlsRows get_section_controls_rows(float bar_width);
        void position_section_controls(Layout &layout, const SectionControlsRows &rows, float controls_y);
        void update_time_text(double position_seconds, double duration_seconds);
    private:
        SectionControls section_controls;
        mgl::Text time_text;
        float controls_height = 0.0f;
        float reserved_text_width = 0.0f;
        double reserved_text_duration_seconds = -1.0;
    };
}
