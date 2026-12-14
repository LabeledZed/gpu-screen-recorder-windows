#include "../include/RectangleRenderer.hpp"

#include <mglpp/window/Window.hpp>
#include <mglpp/graphics/Rectangle.hpp>
#include <mglpp/graphics/Vertex.hpp>

#include <algorithm>
#include <stdio.h>

namespace gsr {
    bool RectangleRenderer::enable_rounded_left_corners(const char *squircle_shader_filepath, float corner_radius) {
        squircle_shader = std::make_unique<mgl::Shader>();
        if(!squircle_shader->load_from_file(squircle_shader_filepath, mgl::Shader::Fragment)) {
            fprintf(stderr, "Warning: failed to load the squircle shader, the notification will be drawn without rounded corners\n");
            squircle_shader.reset();
            return false;
        }

        this->corner_radius = corner_radius;
        return true;
    }

    void RectangleRenderer::draw(mgl::Window &window, const mgl::FloatRect &rect, mgl::Color color) {
        const mgl::vec2f pos = rect.position.floor();
        const mgl::vec2f size = rect.size.floor();

        if(!squircle_shader) {
            mgl::Rectangle rectangle(pos, size);
            rectangle.set_color(color);
            window.draw(rectangle);
            return;
        }

        squircle_shader->set_uniform("size", size);
        squircle_shader->set_uniform("radius", std::min(corner_radius, std::min(size.x, size.y) * 0.75f));

        const mgl::Vertex vertices[4] = {
            mgl::Vertex(mgl::vec2f(0.0f, 0.0f), mgl::vec2f(0.0f, 0.0f), color),
            mgl::Vertex(mgl::vec2f(size.x, 0.0f), mgl::vec2f(size.x, 0.0f), color),
            mgl::Vertex(size, size, color),
            mgl::Vertex(mgl::vec2f(0.0f, size.y), mgl::vec2f(0.0f, size.y), color),
        };
        window.draw(vertices, 4, mgl::PrimitiveType::Quads, pos, squircle_shader.get());
    }

    void RectangleRenderer::draw_horizontal_slice(mgl::Window &window, const mgl::FloatRect &rect, float slice_start_x, float slice_end_x, mgl::Color color) {
        const int start_x = slice_start_x;
        const int end_x = slice_end_x;
        if(end_x <= start_x)
            return;

        const mgl::Scissor prev_scissor = window.get_scissor();
        window.set_scissor(mgl::Scissor{ mgl::vec2i(start_x, (int)rect.position.y), mgl::vec2i(end_x - start_x, (int)rect.size.y) });
        draw(window, rect, color);
        window.set_scissor(prev_scissor);
    }
}
