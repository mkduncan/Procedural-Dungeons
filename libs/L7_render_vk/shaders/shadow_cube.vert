#version 460
layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec3 in_offset;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
layout(location = 0) out vec3 v_world_pos;
void main() {
    vec3 world_pos = in_pos + in_offset;
    v_world_pos = world_pos;
    gl_Position = spc.face_vp * vec4(world_pos, 1.0);
}
