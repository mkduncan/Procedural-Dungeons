#version 460
layout(location = 0) in vec3 v_world_pos;
layout(push_constant) uniform ShadowPush {
    mat4 face_vp;
    vec4 light_pos_maxr;
} spc;
void main() {
    gl_FragDepth = clamp(length(v_world_pos - spc.light_pos_maxr.xyz) / spc.light_pos_maxr.w, 0.0, 1.0);
}
