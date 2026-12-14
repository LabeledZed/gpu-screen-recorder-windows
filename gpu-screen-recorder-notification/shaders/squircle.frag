#version 120

uniform vec2 size;
uniform float radius;

float left_squircle_edge_distance(vec2 position, vec2 half_size) {
    float corner_radius = position.x < 0.0 ? radius : 0.0;
    vec2 corner_offset = abs(position) - (half_size - corner_radius);
    vec2 outside = max(corner_offset, 0.0);
    vec2 outside_squared = outside * outside;
    float corner_distance = sqrt(sqrt(dot(outside_squared, outside_squared)));
    return corner_distance + min(max(corner_offset.x, corner_offset.y), 0.0) - corner_radius;
}

void main() {
    vec2 half_size = size * 0.5;
    float edge_distance = left_squircle_edge_distance(gl_TexCoord[0].xy - half_size, half_size);
    gl_FragColor = vec4(gl_Color.rgb, gl_Color.a * clamp(0.5 - edge_distance, 0.0, 1.0));
}
