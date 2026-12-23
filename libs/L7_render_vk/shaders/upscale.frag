#version 460
layout(location = 0) in vec2 v_uv;
layout(set = 0, binding = 0) uniform sampler2D uSceneColor;
layout(push_constant) uniform UpscalePush {
    float is_srgb;
} upc;
layout(location = 0) out vec4 out_color;

vec3 srgb_to_linear_exact(vec3 c) {
    vec3 x = max(c, vec3(0.0));
    vec3 lo = x * (1.0 / 12.92);
    vec3 hi = pow((x + 0.055) * (1.0 / 1.055), vec3(2.4));
    return mix(lo, hi, greaterThan(x, vec3(0.04045)));
}

void main() {
    ivec2 src_i = textureSize(uSceneColor, 0);
    vec2 src_size = vec2(src_i);
    vec2 inv_size = 1.0 / src_size;
    ivec2 max_i = src_i - ivec2(1);

    vec2 sample_pos = v_uv * src_size;
    vec2 base_f = floor(sample_pos - 0.5);
    vec2 tex_pos1 = base_f + 0.5;
    vec2 f = sample_pos - tex_pos1;

    // 5-tap Keys bicubic (B=0, C=0.35) in perceptual sRGB space (via UNORM alias view
    // when the scene target is sRGB) with anti-ringing clamp to the exact center 2x2 quad.
    const float C = 0.35;
    vec2 w0 = f * (-C + f * (2.0 * C - C * f));
    vec2 w1 = 1.0 + f * f * ((C - 3.0) + (2.0 - C) * f);
    vec2 w2 = f * (C + f * ((3.0 - 2.0 * C) + (C - 2.0) * f));
    vec2 w3 = f * f * (-C + C * f);

    vec2 w12 = w1 + w2;
    vec2 off12 = w2 / max(w12, vec2(1e-6));

    vec2 tex_pos0 = (tex_pos1 - 1.0) * inv_size;
    vec2 tex_pos3 = (tex_pos1 + 2.0) * inv_size;
    vec2 tex_pos12 = (tex_pos1 + off12) * inv_size;

    ivec2 base = ivec2(base_f);
    vec3 c00 = texelFetch(uSceneColor, clamp(base + ivec2(0, 0), ivec2(0), max_i), 0).rgb;
    vec3 c10 = texelFetch(uSceneColor, clamp(base + ivec2(1, 0), ivec2(0), max_i), 0).rgb;
    vec3 c01 = texelFetch(uSceneColor, clamp(base + ivec2(0, 1), ivec2(0), max_i), 0).rgb;
    vec3 c11 = texelFetch(uSceneColor, clamp(base + ivec2(1, 1), ivec2(0), max_i), 0).rgb;

    vec3 s_center = mix(mix(c00, c10, off12.x), mix(c01, c11, off12.x), off12.y);
    vec3 min4 = min(min(c00, c10), min(c01, c11));
    vec3 max4 = max(max(c00, c10), max(c01, c11));

    vec3 s_top = texture(uSceneColor, vec2(tex_pos12.x, tex_pos0.y)).rgb;
    vec3 s_left = texture(uSceneColor, vec2(tex_pos0.x, tex_pos12.y)).rgb;
    vec3 s_right = texture(uSceneColor, vec2(tex_pos3.x, tex_pos12.y)).rgb;
    vec3 s_bottom = texture(uSceneColor, vec2(tex_pos12.x, tex_pos3.y)).rgb;

    float wt_c = w12.x * w12.y;
    float wt_t = w12.x * w0.y;
    float wt_l = w0.x * w12.y;
    float wt_r = w3.x * w12.y;
    float wt_b = w12.x * w3.y;
    float w_sum = wt_c + wt_t + wt_l + wt_r + wt_b;

    vec3 bicubic = (s_center * wt_c + s_top * wt_t + s_left * wt_l + s_right * wt_r + s_bottom * wt_b) / w_sum;
    vec3 out_p = clamp(bicubic, min4, max4);
    vec3 out_rgb = (upc.is_srgb > 0.5) ? srgb_to_linear_exact(out_p) : out_p;
    out_color = vec4(out_rgb, 1.0);
}
