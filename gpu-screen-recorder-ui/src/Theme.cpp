#include "../include/Theme.hpp"
#include "../include/Config.hpp"
#include "../include/GsrInfo.hpp"

#include <mglpp/graphics/Text.hpp>
#include <cmath>
#include <stdio.h>
#include <assert.h>

namespace gsr {
    static Theme *theme = nullptr;
    static ColorTheme *color_theme = nullptr;

    static mgl::Color gpu_vendor_to_color(GpuVendor vendor) {
        switch(vendor) {
            case GpuVendor::UNKNOWN:  return mgl::Color(221, 0, 49);
            case GpuVendor::AMD:      return mgl::Color(221, 0, 49);
            case GpuVendor::INTEL:    return mgl::Color(8, 109, 183);
            case GpuVendor::NVIDIA:   return mgl::Color(118, 185, 0);
            case GpuVendor::BROADCOM: return mgl::Color(221, 0, 49);
            case GpuVendor::APPLE:    return mgl::Color(221, 0, 49);
        }
        return mgl::Color(221, 0, 49);
    }

    static mgl::Color color_name_to_color(const std::string &color_name) {
        GpuVendor vendor = GpuVendor::UNKNOWN;
        if(color_name == "amd")
            vendor = GpuVendor::AMD;
        else if(color_name == "intel")
            vendor = GpuVendor::INTEL;
        else if(color_name == "nvidia")
            vendor = GpuVendor::NVIDIA;
        else if(color_name == "broadcom")
            vendor = GpuVendor::BROADCOM;
        else if(color_name == "apple")
            vendor = GpuVendor::APPLE;
        else if(color_name == "unknown")
            vendor = GpuVendor::UNKNOWN;
        return gpu_vendor_to_color(vendor);
    }

    void Theme::set_scale_height(float scale_height) {
        if(std::abs(scale_height - this->scale_height) < 0.1f)
            return;

        this->scale_height = scale_height;

        std::string default_font_name = mgl::Text::get_default_font_name();
        if(default_font_name.empty())
            default_font_name = "Sans";

        title_font_desc = default_font_name + std::string(" Bold ") + std::to_string(std::round(std::max(16.0f, scale_height * 0.019f)/1.8));
        top_bar_font_desc = default_font_name + std::string(" Bold ") + std::to_string(std::round(std::max(23.0f, scale_height * 0.03f)/1.8));
        body_font_desc = default_font_name + std::string(" ") + std::to_string(std::round(std::max(13.0f, scale_height * 0.015f)/1.8));
        camera_setup_font_desc = default_font_name + " 14";
    }

    void Theme::set_window_size(mgl::vec2f window_size) {
        this->window_size = window_size;
    }

    static void load_squircle_shader(const std::string &resources_path) {
        theme->rounded_corners.squircle_shader = std::make_unique<mgl::Shader>();
        if(!theme->rounded_corners.squircle_shader->load_from_file((resources_path + "shaders/squircle.frag").c_str(), mgl::Shader::Fragment)) {
            fprintf(stderr, "Warning: failed to load the squircle shader, rectangles will be drawn without rounded corners\n");
            theme->rounded_corners.squircle_shader.reset();
        }
    }

    bool init_theme(const Config &config, const std::string &resources_path) {
        if(theme)
            return true;

        theme = new Theme();

        if(!theme->combobox_arrow_texture.load_from_file((resources_path + "images/combobox_arrow.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->settings_texture.load_from_file((resources_path + "images/settings.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->settings_small_texture.load_from_file((resources_path + "images/settings_small.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->settings_extra_small_texture.load_from_file((resources_path + "images/settings_extra_small.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->video_editor_texture.load_from_file((resources_path + "images/video_editor.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->video_editor_small_texture.load_from_file((resources_path + "images/video_editor_small.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->folder_texture.load_from_file((resources_path + "images/folder.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->up_arrow_texture.load_from_file((resources_path + "images/up_arrow.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->replay_button_texture.load_from_file((resources_path + "images/replay.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->record_button_texture.load_from_file((resources_path + "images/record.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->stream_button_texture.load_from_file((resources_path + "images/stream.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->close_texture.load_from_file((resources_path + "images/cross.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->logo_texture.load_from_file((resources_path + "images/gpu_screen_recorder_logo.png").c_str()))
            goto error;

        if(!theme->checkbox_circle_texture.load_from_file((resources_path + "images/checkbox_circle.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->checkbox_background_texture.load_from_file((resources_path + "images/checkbox_background.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->play_texture.load_from_file((resources_path + "images/play.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->stop_texture.load_from_file((resources_path + "images/stop.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->pause_texture.load_from_file((resources_path + "images/pause.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->fullscreen_texture.load_from_file((resources_path + "images/fullscreen.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->fullscreen_exit_texture.load_from_file((resources_path + "images/fullscreen_exit.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->volume_texture.load_from_file((resources_path + "images/volume.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->volume_muted_texture.load_from_file((resources_path + "images/volume_muted.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->record_icon_texture.load_from_file((resources_path + "images/record_icon.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->replay_icon_texture.load_from_file((resources_path + "images/replay_icon.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->stream_icon_texture.load_from_file((resources_path + "images/stream_icon.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->video_editor_icon_texture.load_from_file((resources_path + "images/video_editor_icon.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->save_texture.load_from_file((resources_path + "images/save.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->screenshot_texture.load_from_file((resources_path + "images/screenshot.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->screenshot_small_texture.load_from_file((resources_path + "images/screenshot_small.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->screenshot_icon_texture.load_from_file((resources_path + "images/screenshot_icon.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->trash_texture.load_from_file((resources_path + "images/trash.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->copy_texture.load_from_file((resources_path + "images/copy.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->masked_texture.load_from_file((resources_path + "images/masked.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->unmasked_texture.load_from_file((resources_path + "images/unmasked.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->warning_texture.load_from_file((resources_path + "images/warning.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->question_mark_texture.load_from_file((resources_path + "images/question_mark.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        if(!theme->info_texture.load_from_file((resources_path + "images/info.png").c_str(), mgl::Texture::LoadOptions{false, false, MGL_TEXTURE_SCALE_LINEAR_MIPMAP}))
            goto error;

        theme->rounded_corners.enabled = config.main_config.rounded_corners;
        load_squircle_shader(resources_path);

        return true;

        error:
        deinit_theme();
        return false;
    }

    void deinit_theme() {
        if(theme) {
            delete theme;
            theme = nullptr;
        }
    }

    Theme& get_theme() {
        assert(theme);
        return *theme;
    }

    bool init_color_theme(const Config &config, const GsrInfo &gsr_info) {
        if(color_theme)
            return true;

        color_theme = new ColorTheme();

        if(config.main_config.tint_color.empty())
            color_theme->tint_color = gpu_vendor_to_color(gsr_info.gpu_info.vendor);
        else
            color_theme->tint_color = color_name_to_color(config.main_config.tint_color);

        return true;
    }

    void deinit_color_theme() {
        if(color_theme) {
            delete color_theme;
            color_theme = nullptr;
        }
    }

    ColorTheme& get_color_theme() {
        assert(color_theme);
        return *color_theme;
    }
}