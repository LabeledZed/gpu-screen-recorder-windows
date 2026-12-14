#include "../../include/gui/FrontPage.hpp"
#include "../../include/gui/List.hpp"
#include "../../include/gui/Image.hpp"
#include "../../include/gui/Label.hpp"
#include "../../include/gui/Utils.hpp"
#include "../../include/GsrInfo.hpp"
#include "../../include/Theme.hpp"
#include "../../include/Translation.hpp"

#include <mglpp/graphics/Text.hpp>

namespace gsr {
    static bool has_hardware_video_codec(const GsrInfo &gsr_info) {
        const SupportedVideoCodecs &codecs = gsr_info.supported_video_codecs;
        return codecs.h264 || codecs.hevc || codecs.av1 || codecs.vp8 || codecs.vp9;
    }

    void FrontPage::set_status(const CaptureStatus &status) {
        if(status_applied && status == this->status)
            return;

        this->status = status;
        status_applied = true;
        apply_status(status);
        request_redraw();
    }

    void FrontPage::trigger_action(FrontPageAction action) {
        if(on_action)
            on_action(action);
    }

    std::unique_ptr<Widget> FrontPage::create_cpu_encoding_warning(const GsrInfo &gsr_info) {
        auto list = std::make_unique<List>(List::Orientation::HORIZONTAL);
        list->set_spacing(0.005f);
        list->set_visible(!has_hardware_video_codec(gsr_info));

        const int font_character_size = 2.0f*mgl::Text::get_font_size_from_font_description(get_theme().body_font_desc.c_str());
        list->add_widget(std::make_unique<Image>(&get_theme().warning_texture, mgl::vec2f(font_character_size, font_character_size), Image::ScaleBehavior::SCALE));
        auto label = std::make_unique<Label>(get_theme().body_font_desc.c_str(), TR("Only CPU encoding is available on your system. Either your system doesn't support GPU encoding or you haven't installed the proper video encoding drivers. If you're using the flatpak version of this software on NVIDIA then try running \"flatpak update\" and then reboot your computer."), get_color_theme().text_color);
        label->set_wrap_width(label->get_font_size() * 55);
        list->add_widget(std::move(label));

        return list;
    }
}
