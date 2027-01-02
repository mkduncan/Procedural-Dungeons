#version 460
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_offset;
layout(location = 2) in vec3 in_rgb;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
layout(location = 0) out vec3 v_world_pos;
void main() {
    vec3 world_pos = in_pos + in_offset;
    v_world_pos = world_pos;
    // What burns or glows does not stand in its own light: all its corners go to one point outside.
    bool glows = max(in_rgb.r, max(in_rgb.g, in_rgb.b)) > 1.05;
    gl_Position = glows ? vec4(2.0, 2.0, 2.0, 1.0) : spc.face_vp * vec4(world_pos, 1.0);
}
