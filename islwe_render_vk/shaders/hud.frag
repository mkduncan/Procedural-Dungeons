#version 460
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_rgba;
layout(set = 0, binding = 0) uniform sampler2D uGlyphAtlas;
layout(location = 0) out vec4 out_rgba;
void main() {
    float cov = (v_uv.x < 0.0) ? 1.0 : texture(uGlyphAtlas, v_uv).r;
    out_rgba = vec4(v_rgba.rgb, v_rgba.a * cov);
}
