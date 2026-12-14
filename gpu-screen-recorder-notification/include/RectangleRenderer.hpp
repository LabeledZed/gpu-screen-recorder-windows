#pragma once

#include <mglpp/graphics/Color.hpp>
#include <mglpp/graphics/Shader.hpp>
#include <mglpp/system/FloatRect.hpp>

#include <memory>

namespace mgl {
    class Window;
}

namespace gsr {
    class RectangleRenderer {
    public:
        bool enable_rounded_left_corners(const char *squircle_shader_filepath, float corner_radius);
        void draw(mgl::Window &window, const mgl::FloatRect &rect, mgl::Color color);
        void draw_horizontal_slice(mgl::Window &window, const mgl::FloatRect &rect, float slice_start_x, float slice_end_x, mgl::Color color);
    private:
        std::unique_ptr<mgl::Shader> squircle_shader;
        float corner_radius = 0.0f;
    };
}
