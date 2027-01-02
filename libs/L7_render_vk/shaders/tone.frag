#version 460
// The last step of a picture (§14.5): reads the light of the world (linear, 16-bit floats), applies exposure and the
// tone curve, brings it to the size of the target, and encodes it. Nothing before this pass knows of a screen.
layout(location = 0) in vec2 v_uv;
layout(set = 0, binding = 0) uniform sampler2D uSceneLight;
layout(set = 0, binding = 1, std430) readonly buffer Eye {
    float exposure;
} eye;
layout(push_constant) uniform TonePush {
    float fixed_exposure; // 0 = what the eye is used to
    uint filter_mode;    // 0 = the target has the size of the scene, 1 = sharpened bicubic, 2 = bilinear
    uint as_it_is;       // 1 = a view of normals, colours or depth: no exposure and no curve
    uint target_encodes; // 1 = an sRGB target, which encodes what it is given
} pc;
layout(location = 0) out vec4 out_color;

vec3 tone_curve(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 display_linear(vec3 light) {
    vec3 l = max(light, vec3(0.0));
    return (pc.as_it_is != 0u) ? min(l, vec3(1.0)) : tone_curve(l * (pc.fixed_exposure > 0.0 ? pc.fixed_exposure : eye.exposure));
}

// The sharper filter weighs samples by how bright they look and not by how much light they hold, so that one bright
// texel does not swallow the dark ones beside it.
vec3 seen(vec3 light) {
    return sqrt(display_linear(light));
}

vec3 srgb_encode(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055;
    return mix(lo, hi, greaterThan(c, vec3(0.0031308)));
}

vec3 fetch(ivec2 at, ivec2 last) {
    return seen(texelFetch(uSceneLight, clamp(at, ivec2(0), last), 0).rgb);
}

vec3 scaled() {
    ivec2 src_i = textureSize(uSceneLight, 0);
    vec2 src_size = vec2(src_i);
    vec2 inv_size = 1.0 / src_size;
    ivec2 last = src_i - ivec2(1);
    vec2 sample_pos = v_uv * src_size;
    vec2 base_f = floor(sample_pos - 0.5);
    vec2 tex_pos1 = base_f + 0.5;
    vec2 f = sample_pos - tex_pos1;
    ivec2 base = ivec2(base_f);
    vec3 c00 = fetch(base, last);
    vec3 c10 = fetch(base + ivec2(1, 0), last);
    vec3 c01 = fetch(base + ivec2(0, 1), last);
    vec3 c11 = fetch(base + ivec2(1, 1), last);
    if (pc.filter_mode == 2u)
        return mix(mix(c00 * c00, c10 * c10, f.x), mix(c01 * c01, c11 * c11, f.x), f.y);

    // 5-tap Keys bicubic (B=0, C=0.35), held between the least and the greatest of the four texels around the sample
    // so that no ring appears beside an edge.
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

    vec3 s_center = mix(mix(c00, c10, off12.x), mix(c01, c11, off12.x), off12.y);
    vec3 s_top = seen(texture(uSceneLight, vec2(tex_pos12.x, tex_pos0.y)).rgb);
    vec3 s_left = seen(texture(uSceneLight, vec2(tex_pos0.x, tex_pos12.y)).rgb);
    vec3 s_right = seen(texture(uSceneLight, vec2(tex_pos3.x, tex_pos12.y)).rgb);
    vec3 s_bottom = seen(texture(uSceneLight, vec2(tex_pos12.x, tex_pos3.y)).rgb);

    float wt_c = w12.x * w12.y;
    float wt_t = w12.x * w0.y;
    float wt_l = w0.x * w12.y;
    float wt_r = w3.x * w12.y;
    float wt_b = w12.x * w3.y;
    float w_sum = wt_c + wt_t + wt_l + wt_r + wt_b;
    vec3 bicubic = (s_center * wt_c + s_top * wt_t + s_left * wt_l + s_right * wt_r + s_bottom * wt_b) / w_sum;
    vec3 lo = min(min(c00, c10), min(c01, c11));
    vec3 hi = max(max(c00, c10), max(c01, c11));
    vec3 held = clamp(bicubic, lo, hi);
    return held * held;
}

void main() {
    vec3 c = (pc.filter_mode == 0u) ? display_linear(texelFetch(uSceneLight, ivec2(gl_FragCoord.xy), 0).rgb) : scaled();
    out_color = vec4((pc.target_encodes != 0u) ? c : srgb_encode(c), 1.0);
}
