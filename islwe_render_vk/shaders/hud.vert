#version 460
layout(location = 0) in vec2 in_ndc;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_rgba;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_rgba;
void main() {
    gl_Position = vec4(in_ndc, 0.0, 1.0);
    v_uv = in_uv;
    v_rgba = in_rgba;
}
