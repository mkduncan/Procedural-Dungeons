#version 460
invariant gl_Position;
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_nrm;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_rgba;
layout(location = 4) in vec3 in_offset;
layout(push_constant) uniform Push {
    mat4 mvp;
    vec4 camera_pos_mode;
    vec4 light_pos_radius;
    vec4 fog_color_density;
    vec4 key_color_shade;
} pc;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_rgba;
layout(location = 2) out vec3 v_world_pos;
layout(location = 3) out vec3 v_world_nrm;
layout(location = 4) flat out float v_mat_tag;
void main() {
    vec3 world_pos = in_pos + in_offset;
    gl_Position = pc.mvp * vec4(world_pos, 1.0);
    v_uv = in_uv;
    v_rgba = in_rgba;
    v_world_pos = world_pos;
    v_world_nrm = in_nrm;
    v_mat_tag = in_uv.x;
}
