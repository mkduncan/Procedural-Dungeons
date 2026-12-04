#version 460
layout(location = 0) in vec3 in_pos;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
layout(location = 0) out vec3 v_world_pos;
void main() {
    v_world_pos = in_pos;
    gl_Position = spc.face_vp * vec4(in_pos, 1.0);
}
