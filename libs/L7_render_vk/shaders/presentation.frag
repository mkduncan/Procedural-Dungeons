#version 460
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_rgba;
layout(location = 2) in vec3 v_world_pos;
layout(location = 3) in vec3 v_world_nrm;
layout(location = 4) flat in float v_mat_tag;

layout(push_constant) uniform Push {
    mat4 mvp;
    vec4 camera_pos_mode;
    vec4 light_pos_radius;
    vec4 fog_color_density;
    vec4 key_color_shade;
} pc;

layout(set = 0, binding = 0) uniform sampler2D uAlbedoAo;
layout(set = 0, binding = 1, std140) uniform SceneLights {
    vec4 meta;          // x=count, y=time_s, z=water_y_m, w=flags (bit1=shadows_on)
    vec4 env_params;    // x=dust_scatter, y=piezo_flash, z=ch4_halo, w=silt_turbidity
    vec4 pos_rad[16];
    vec4 col_int[16];
    vec4 pattern_origin; // Where the origin of this picture lies in the eight chunks after which the patterns repeat (m)
} uLights;
layout(set = 0, binding = 2) uniform samplerCube uLanternShadow;
layout(set = 0, binding = 3) uniform sampler2D uNormalRoughMetal;

layout(location = 0) out vec4 out_color;

const float PI = 3.14159265359;

float hash31(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

vec3 hash33(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.xxy + p.yxx) * p.zyx);
}

vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

// Patterns are made of cells that repeat after PATTERN_M, which is eight chunks, so that they go on across the borders
// of chunks and do not jump when the origin of the picture moves. A pattern takes the place `q` in units of PATTERN_M and
// the number of its cells on that way.
const float PATTERN_M = 262.144;
const float TAU = 6.28318530718;

vec3 wrap(vec3 i, vec3 n) { return i - n * floor((i + 0.5) / n); } // The half keeps a rounded quotient off the next integer
vec2 wrap(vec2 i, vec2 n) { return i - n * floor((i + 0.5) / n); }
float wrap(float i, float n) { return i - n * floor((i + 0.5) / n); }

float vnoise(vec3 p, vec3 n) {
    vec3 i = wrap(floor(p), n), j = wrap(i + 1.0, n), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash31(i), hash31(vec3(j.x, i.yz)), f.x),
                   mix(hash31(vec3(i.x, j.y, i.z)), hash31(vec3(j.xy, i.z)), f.x), f.y),
               mix(mix(hash31(vec3(i.xy, j.z)), hash31(vec3(j.x, i.y, j.z)), f.x),
                   mix(hash31(vec3(i.x, j.yz)), hash31(j), f.x), f.y), f.z);
}
float vnoise(vec3 q, float n) { return vnoise(q * n, vec3(n)); }

// Between two octaves the cells halve and turn. All entries of the turn are thirds, so that a pattern whose numbers of
// cells are multiples of g repeats after 2g/3 cells in its second octave and after 4g/9 in its third.
const mat3 FBM_TURN = mat3(
     2.0,  2.0, -1.0,
    -1.0,  2.0,  2.0,
     2.0, -1.0,  2.0
) * (2.0 / 3.0);
const mat3 FBM_TURN_T = mat3(
     2.0, -1.0,  2.0,
     2.0,  2.0, -1.0,
    -1.0,  2.0,  2.0
) * (2.0 / 3.0);
const vec3 FBM_SHIFT = vec3(13.7, 29.3, 19.1);

// 3D value noise with exact analytical gradient (val, d/dx, d/dy, d/dz) in one 8-tap pass
vec4 vnoise_d(vec3 p, vec3 n) {
    vec3 i = wrap(floor(p), n);
    vec3 j = wrap(i + 1.0, n);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    vec3 du = 6.0 * f * (1.0 - f);
    float a = hash31(i);
    float b = hash31(vec3(j.x, i.yz));
    float c = hash31(vec3(i.x, j.y, i.z));
    float d = hash31(vec3(j.xy, i.z));
    float e = hash31(vec3(i.xy, j.z));
    float g = hash31(vec3(j.x, i.y, j.z));
    float h = hash31(vec3(i.x, j.yz));
    float k = hash31(j);
    float k1 = b - a;
    float k2 = c - a;
    float k3 = e - a;
    float k4 = a - b - c + d;
    float k5 = a - c - e + h;
    float k6 = a - b - e + g;
    float k7 = -a + b + c - d + e - g - h + k;
    float val = a + k1 * u.x + k2 * u.y + k3 * u.z
              + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z;
    vec3 grad = du * vec3(
        k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
        k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
        k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y
    );
    return vec4(val, grad);
}

// Two and three octaves of it, as a value or as a value with its gradient. p in cells, n cells each way, all multiples of g.
float fbm2(vec3 p, vec3 n, float g) {
    float s = 0.50 * vnoise(p, n);
    p = FBM_TURN * p + FBM_SHIFT;
    s += 0.25 * vnoise(p, vec3(round(g * 2.0 / 3.0)));
    return s * (1.0 / 0.75);
}
float fbm2(vec3 q, float n) { return fbm2(q * n, vec3(n), n); }

vec4 fbm2_d(vec3 q, float n) {
    vec3 p = q * n;
    vec4 n0 = vnoise_d(p, vec3(n));
    p = FBM_TURN * p + FBM_SHIFT;
    vec4 n1 = vnoise_d(p, vec3(round(n * 2.0 / 3.0)));
    float s = 0.50 * n0.x + 0.25 * n1.x;
    vec3 g = 0.50 * n0.yzw + 0.25 * (FBM_TURN_T * n1.yzw);
    return vec4(s, g) * (1.0 / 0.75);
}

vec4 fbm3_d(vec3 p, vec3 n, float cells) {
    float a = 0.50;
    float s = 0.0;
    vec3 g = vec3(0.0);
    mat3 m = mat3(1.0);
    for (int i = 0; i < 3; ++i) {
        vec4 v = vnoise_d(p, n);
        s += a * v.x;
        g += a * (m * v.yzw);
        p = FBM_TURN * p + FBM_SHIFT;
        m = m * FBM_TURN_T;
        cells = round(cells * 2.0 / 3.0);
        n = vec3(cells);
        a *= 0.50;
    }
    return vec4(s, g) * (1.0 / 0.875);
}
vec4 fbm3_d(vec3 q, float n) { return fbm3_d(q * n, vec3(n), n); }

float fbm3(vec3 p, vec3 n, float g) {
    float a = 0.50;
    float s = 0.0;
    for (int i = 0; i < 3; ++i) {
        s += a * vnoise(p, n);
        p = FBM_TURN * p + FBM_SHIFT;
        g = round(g * 2.0 / 3.0);
        n = vec3(g);
        a *= 0.50;
    }
    return s * (1.0 / 0.875);
}

// Exact 3x3x3 jittered 3D Voronoi returning (F1, F2 - F1) for rock fractures & ore veins (N11)
vec2 voronoi3(vec3 x, float cells) {
    vec3 n = floor(x);
    vec3 f = fract(x);
    vec3 at[3] = vec3[3](wrap(n - 1.0, vec3(cells)), wrap(n, vec3(cells)), wrap(n + 1.0, vec3(cells)));
    float f1 = 8.0;
    float f2 = 8.0;
    for (int k = -1; k <= 1; ++k) {
        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                vec3 g = vec3(float(i), float(j), float(k));
                vec3 o = 0.14 + 0.72 * hash33(vec3(at[i + 1].x, at[j + 1].y, at[k + 1].z));
                vec3 r = g + o - f;
                float d = dot(r, r);
                if (d < f1) {
                    f2 = f1;
                    f1 = d;
                } else if (d < f2) {
                    f2 = d;
                }
            }
        }
    }
    float s1 = sqrt(f1);
    float s2 = sqrt(f2);
    return vec2(s1, s2 - s1);
}

// 2D Cellular Voronoi web for organic optical water caustics
float voronoi2_caustic(vec2 x, float cells, float t) {
    vec2 n = floor(x);
    vec2 f = fract(x);
    float md = 8.0;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 g = vec2(float(i), float(j));
            vec2 o = hash22(wrap(n + g, vec2(cells)));
            o = 0.5 + 0.44 * sin(t + 6.2831 * o);
            vec2 r = g + o - f;
            md = min(md, dot(r, r));
        }
    }
    return sqrt(md);
}

// Triplanar carved ashlar stone block evaluator returning (mortar_mask, block_tint, bevel_dx, bevel_dy). An even number of
// rows, because each second one is moved by half a stone.
vec4 eval_ashlar_2d(vec2 q, float rows, float cols) {
    float row_f = q.y * rows;
    float row_i = wrap(floor(row_f), rows);
    float stagger = mod(row_i, 2.0) * 0.5 + (hash31(vec3(row_i, 7.1, 3.3)) - 0.5) * 0.14;
    float col_f = q.x * cols + stagger;
    float col_i = wrap(floor(col_f), cols);
    float fx = fract(col_f);
    float fy = fract(row_f);
    float edge_x = min(fx, 1.0 - fx);
    float edge_y = min(fy, 1.0 - fy);
    float m_x = smoothstep(0.018, 0.068, edge_x);
    float m_y = smoothstep(0.026, 0.088, edge_y);
    float mortar = m_x * m_y;
    float b_hash = hash31(vec3(col_i, row_i, 11.7));
    float grad_x = (fx < 0.08 ? -1.0 : (fx > 0.92 ? 1.0 : 0.0)) * (1.0 - m_x);
    float grad_y = (fy < 0.10 ? -1.0 : (fy > 0.90 ? 1.0 : 0.0)) * (1.0 - m_y);
    return vec4(mortar, b_hash, grad_x, grad_y);
}

vec3 perturb_normal_cotangent(vec3 n, vec3 wp, vec2 uv, vec2 t_xy) {
    vec3 dp1 = dFdx(wp), dp2 = dFdy(wp);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(t, t), dot(b, b)) + 1e-8);
    vec3 tn = vec3(t_xy * 2.0 - 1.0, sqrt(max(0.0, 1.0 - dot(t_xy * 2.0 - 1.0, t_xy * 2.0 - 1.0))));
    return normalize(mat3(t * invmax, b * invmax, n) * tn);
}

vec3 eval_ggx_direct(vec3 n, vec3 v, vec3 l, vec3 albedo, float rough, float metal, float sss, float wet_coat) {
    vec3 h = normalize(v + l);
    float ndotl = max(dot(n, l), 0.0);
    float ndotv = max(dot(n, v), 1e-4);
    float ndoth = max(dot(n, h), 0.0);
    float vdoth = max(dot(v, h), 0.0);
    float a = max(rough * rough, 0.002);
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denom * denom, 1e-6);
    float k = (rough + 1.0) * (rough + 1.0) * 0.125;
    float G = (ndotl / (ndotl * (1.0 - k) + k)) * (ndotv / (ndotv * (1.0 - k) + k));
    vec3 F0 = mix(vec3(0.04), albedo, metal);
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdoth, 5.0);
    // Turquin (2019) energy-conserving multi-scattering GGX compensation for realistic rough metals & wet stone.
    float ess = clamp(1.0 - rough * (0.42 + 0.35 * (1.0 - ndotv)), 0.25, 1.0);
    vec3 multi_scatter = vec3(1.0) + F0 * ((1.0 - ess) / ess);
    vec3 spec = ((D * G * F) / max(4.0 * ndotv * ndotl, 1e-4)) * multi_scatter;
    vec3 kD = (vec3(1.0) - F) * (1.0 - metal);
    float wrap_diff = sss > 0.01 ? max((dot(n, l) + sss) / (1.0 + sss), 0.0) : ndotl;
    vec3 base_brdf = kD * albedo * (wrap_diff / PI) + spec * ndotl;

    // Physical Dielectric Water-Meniscus Clearcoat (IOR=1.333 => F0=0.021, alpha_c=0.055) on wet subterranean surfaces.
    if (wet_coat > 0.02) {
        const float ac = 0.0032; // rough_c ~ 0.056
        float dc_den = ndoth * ndoth * (ac - 1.0) + 1.0;
        float Dc = ac / max(PI * dc_den * dc_den, 1e-6);
        const float kc = 0.140;
        float Gc = (ndotl / (ndotl * (1.0 - kc) + kc)) * (ndotv / (ndotv * (1.0 - kc) + kc));
        float Fc = (0.021 + 0.979 * pow(1.0 - vdoth, 5.0)) * wet_coat;
        float coat_spec = (Dc * Gc * Fc) / max(4.0 * ndotv * ndotl, 1e-4);
        base_brdf = base_brdf * (1.0 - Fc * 0.85) + vec3(coat_spec * ndotl);
    }
    return base_brdf;
}

// 12-tap spatially-rotated isotropic sphere PCF omnidirectional cubemap shadow filter with normal-slope bias
float sample_cube_shadow_pcf(vec3 light_to_frag, float max_r, float ndotl, vec3 q) {
    float dist = length(light_to_frag);
    if (dist <= 0.18 || dist >= max_r) return 1.0;
    vec3 dir = light_to_frag / dist;
    float bias = 0.038 + 0.038 * (1.0 - clamp(ndotl, 0.0, 1.0));
    float ref_d = (dist - bias) / max_r;
    // Distance-proportional contact-hardening penumbra radius
    float r_tap = clamp(0.0055 + dist * 0.00065, 0.0055, 0.022);
    vec3 up_ref = abs(dir.y) < 0.92 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t1 = normalize(cross(up_ref, dir));
    vec3 t2 = cross(dir, t1);
    float rot_a = hash31(wrap(floor(q * 33554.0), vec3(33554.0))) * TAU;
    float ca = cos(rot_a), sa = sin(rot_a);
    vec3 b1 = t1 * ca + t2 * sa;
    vec3 b2 = -t1 * sa + t2 * ca;

    const vec2 disk[12] = vec2[12](
        vec2( 0.00,  0.00), vec2( 0.52,  0.18), vec2(-0.44,  0.42), vec2(-0.18, -0.58),
        vec2( 0.48, -0.46), vec2( 0.88,  0.22), vec2(-0.82,  0.34), vec2(-0.68, -0.58),
        vec2( 0.14,  0.92), vec2( 0.24, -0.90), vec2( 0.76,  0.64), vec2(-0.92, -0.14));
    float vis = 0.0;
    for (int i = 0; i < 12; ++i) {
        vec3 sample_dir = normalize(dir + (b1 * disk[i].x + b2 * disk[i].y) * r_tap);
        float occ = texture(uLanternShadow, sample_dir).r;
        vis += (ref_d <= occ + 0.0028) ? 1.0 : 0.10;
    }
    return vis * (1.0 / 12.0);
}

// End of helper functions (rock micro-relief uses analytical fbm3_d / fbm2_d gradients in main)

void main() {
    vec3 wp = v_world_pos;
    vec3 q = (wp + uLights.pattern_origin.xyz) / PATTERN_M;
    vec3 to_cam = pc.camera_pos_mode.xyz - wp;
    float cam_dist = length(to_cam);
    vec3 view_dir = cam_dist > 1e-4 ? (to_cam / cam_dist) : vec3(0.0, 0.0, 1.0);

    vec3 raw_nrm = length(v_world_nrm) > 1e-4 ? normalize(v_world_nrm)
                 : normalize(cross(dFdx(wp), dFdy(wp)));
    vec3 n_geom = (dot(raw_nrm, view_dir) < 0.0) ? -raw_nrm : raw_nrm;
    vec3 n = n_geom;

    int flags = int(uLights.meta.w + 0.5);
    bool shadows_on = (flags & 2) != 0;
    bool has_flicker_cap = (flags & 4) != 0;
    float flick_amp = has_flicker_cap ? min(0.055, float((flags >> 3) & 127) * 0.001) : 0.055;
    float time_s = uLights.meta.y, water_y = uLights.meta.z;

    // Decode non-interpolated flat material tag + encoded LOD tier (zero rainbow stripes across transitions)
    bool tagged = (pc.camera_pos_mode.w > 0.5) && (v_mat_tag >= 99.5) && (v_mat_tag <= 155.5);
    int tag_raw = tagged ? int(floor(v_mat_tag - 100.0 + 0.5)) : 0;
    int lod_tier = clamp(tag_raw / 20, 0, 2);
    int mat_id = clamp(tag_raw - lod_tier * 20, 0, 12);
    float ao = tagged ? clamp(v_uv.y, 0.18, 1.0) : 1.0;

    vec3 v_color = v_rgba.rgb;
    float max_c = max(max(v_color.r, v_color.g), v_color.b);
    bool is_emissive = max_c > 1.05;

    float roughness = 0.80, metallic = 0.0, sss = 0.0, wet_coat = 0.0;
    vec3 albedo = pow(clamp(v_color, 0.0, 1.0), vec3(2.2));
    float water_wet_band = exp(-max(wp.y - water_y, 0.0) * 1.15);
    float detail_fade = 1.0 - smoothstep(20.0, 44.0, cam_dist);
    bool cam_underwater = (water_y > -90.0) && (pc.camera_pos_mode.y < water_y);

    if (tagged) {
        if (is_emissive) {
            albedo = pow(clamp(v_color * 0.52, 0.0, 1.0), vec3(2.0));
            roughness = 0.24; sss = 0.55;
        } else if (mat_id == 5) { // Realistic Optical Subterranean Water + 3D Plunging Waterfall Curtains.
            float cascade = 1.0 - abs(n_geom.y); // 0 on flat pool, 1 on vertical waterfall shaft wall.
            float foam_hint = clamp(v_rgba.a, 0.0, 1.0);
            vec2 flow_q = (cascade > 0.22)
                ? vec2(atan(n_geom.z, n_geom.x) * 0.01077, q.y * 2.0 + time_s * 0.02154)
                : q.xz;
            float w1 = fbm3(vec3(flow_q.x * 423.0 + time_s * 0.45, flow_q.y * 423.0 - time_s * (0.35 + cascade * 3.2), time_s * 0.25), vec3(423.0), 423.0);
            float w2 = fbm2(vec3(flow_q.x * 846.0 - time_s * 0.62, flow_q.y * 846.0 + time_s * (0.50 - cascade * 4.4), time_s * 0.33 + 7.0), vec3(846.0), 846.0);
            vec3 rip = vec3((w1 - 0.5) * 0.16 + (w2 - 0.5) * 0.09,
                            (w1 - w2) * 0.08 * cascade,
                            (w2 - 0.5) * 0.16 - (w1 - 0.5) * 0.09);
            n = normalize(n_geom + (rip - n_geom * dot(rip, n_geom)));
            float c1 = voronoi2_caustic(flow_q * 412.0 + vec2(time_s * 0.28, -time_s * 0.21), 412.0, time_s * 1.15);
            float c2 = (cam_dist < 26.0)
                ? voronoi2_caustic(flow_q * 535.0 + vec2(-time_s * 0.22, time_s * 0.31) + 4.3, 535.0, time_s * 0.95)
                : c1;
            float caust_web = pow(clamp(min(c1, c2) * 1.35, 0.0, 1.0), 3.4);
            // Expanding concentric ceiling-drip capillary rings on calm pools.
            float drip_ring = 0.0;
            if (cascade < 0.20) {
                vec2 cell_id = wrap(floor(q.xz * 66.0), vec2(66.0));
                vec2 cell_uv = fract(q.xz * 66.0) - 0.5;
                float phase = fract(time_s * 0.42 + hash31(vec3(cell_id, 5.1)));
                float rad_d = length(cell_uv) * 4.0;
                drip_ring = exp(-abs(rad_d - phase * 1.8) * 14.0) * (1.0 - phase) * 0.45;
                vec2 d_dir = length(cell_uv) > 1e-3 ? normalize(cell_uv) : vec2(1.0, 0.0);
                n = normalize(n + vec3(d_dir.x, 0.0, d_dir.y) * drip_ring * 0.14);
            }
            float ang_streak = pow(sin(atan(n_geom.z, n_geom.x) * 16.0 + w1 * 4.5) * 0.5 + 0.5, 2.2) * w2;
            float lip_crest = clamp(cascade * (1.0 - cascade) * 3.1, 0.0, 1.0);
            float depth_shade = (cascade > 0.75) ? clamp(1.0 - foam_hint * 0.48, 0.38, 1.0) : 1.0;
            float foam = clamp(lip_crest * (0.42 + 0.50 * w1) + cascade * ang_streak * 0.78 + (1.0 - cascade) * (foam_hint * 0.35 + drip_ring * 0.55), 0.0, 0.88);
            vec3 pool_col = mix(vec3(0.010, 0.046, 0.064), vec3(0.068, 0.235, 0.275), caust_web) * depth_shade;
            albedo = mix(pool_col, vec3(0.32, 0.52, 0.56) * depth_shade, foam);
            roughness = mix(0.036, 0.28, foam);
            sss = mix(0.18, 0.54, foam);
            wet_coat = 1.0 - foam * 0.65;
            // Underwater Snell's Window (48.6 deg critical angle, cos_crit = 0.661): Total Internal Reflection outside cone.
            if (cam_underwater && raw_nrm.y < -0.5) {
                float cos_inc = max(dot(n, view_dir), 0.0);
                float tir = 1.0 - smoothstep(0.58, 0.72, cos_inc);
                albedo = mix(albedo * 1.35 + vec3(0.06, 0.18, 0.22), vec3(0.015, 0.095, 0.125) + caust_web * 0.18, tir);
                roughness = mix(0.05, 0.025, tir);
            }
        } else if (mat_id == 1) { // True Triplanar Carved Ashlar Masonry (Zero Vault Stretching)
            vec3 tw = pow(abs(n_geom), vec3(6.0));
            tw /= (tw.x + tw.y + tw.z + 1e-5);
            vec4 ax = eval_ashlar_2d(vec2(q.z, q.y), 570.0, 279.0);
            vec4 ay = eval_ashlar_2d(vec2(q.x, q.z), 320.0, 298.0);
            vec4 az = eval_ashlar_2d(vec2(q.x, q.y), 570.0, 279.0);
            float mortar = ax.x * tw.x + ay.x * tw.y + az.x * tw.z;
            float b_var  = ax.y * tw.x + ay.y * tw.y + az.y * tw.z;
            vec3 stone_tint = mix(vec3(0.76, 0.74, 0.71), vec3(1.12, 1.04, 0.92), b_var);
            vec4 chisel_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm3_d(q, 1629.0) : vec4(fbm2(q, 1629.0), 0.0, 0.0, 0.0);
            float chisel = chisel_d.x;
            float macro_stain = fbm2(q, 144.0);
            float grit = (detail_fade > 0.08) ? vnoise(q, 6816.0) : 0.5;
            // Bump-map recessed mortar bevels + analytical chiseled stone surface relief
            vec3 bevel_n = vec3(az.z * tw.z + ay.z * tw.y,
                                ax.w * tw.x + az.w * tw.z,
                                ax.z * tw.x + ay.w * tw.y);
            if (detail_fade > 0.02 && lod_tier == 0) {
                vec3 cg = chisel_d.yzw * 0.14;
                n = normalize(n - bevel_n * 0.48 - (cg - n * dot(cg, n)) * (1.15 * detail_fade));
            } else {
                n = normalize(n - bevel_n * 0.35);
            }
            float damp = clamp(v_rgba.a * 0.45 + water_wet_band * 0.72, 0.0, 1.0);
            float lichen = smoothstep(0.62, 0.82, fbm2(q, 378.0)) * damp * 0.52;
            vec3 mortar_col = vec3(0.11, 0.10, 0.095);
            vec3 stone_col = albedo * stone_tint * mix(0.74, 1.14, chisel) * mix(0.84, 1.12, macro_stain) * mix(0.90, 1.10, grit);
            stone_col = mix(stone_col, stone_col * vec3(0.52, 0.72, 0.52), lichen);
            albedo = mix(mortar_col, stone_col, mortar) * mix(1.0, 0.62, damp);
            roughness = mix(0.95, mix(0.82, 0.28, damp), mortar);
            wet_coat = damp * mortar * 0.75;
            ao *= mix(0.60, 1.0, mortar);
        } else if (mat_id == 2) { // Aged Mine Timber (Crisp Longitudinal Wood Fiber Grain + Damp Base Rot)
            // Orient grain fibers longitudinally along post/beam axis
            vec3 fibers = (abs(n_geom.y) > 0.65) ? vec3(576.0, 3744.0, 4608.0) : vec3(4032.0, 576.0, 4032.0);
            vec4 fib_d = fbm3_d(q * fibers, fibers, 288.0);
            float fiber = fib_d.x;
            float ring = sin(dot(q.xz, vec2(613.0, 461.0)) * TAU + fiber * 4.5) * 0.5 + 0.5;
            float fine_grain = (detail_fade > 0.08) ? vnoise(q * fibers * 2.5, fibers * 2.5) : 0.5;
            vec3 wg = fib_d.yzw * vec3(0.45, 0.14, 0.45);
            n = normalize(n - (wg - n * dot(wg, n)) * 0.90);
            float damp = clamp(v_rgba.a * 0.5 + water_wet_band * 0.65, 0.0, 1.0);
            vec3 wood_tint = mix(vec3(0.68, 0.56, 0.44), vec3(1.16, 1.04, 0.88), mix(fiber, ring, 0.35));
            albedo *= wood_tint * mix(0.86, 1.12, fine_grain) * mix(1.0, 0.60, damp);
            roughness = mix(0.86, 0.44, damp);
            wet_coat = damp * 0.55;
        } else if (mat_id == 3) { // Hammered Forged Iron + Crevice Rust Patina
            float ham = fbm2(q, 3672.0);
            float rust = smoothstep(0.62, 0.82, fbm2(q * 1107.0 + vec3(3.1, 7.4, 2.2), vec3(1107.0), 1107.0));
            vec3 iron_col = albedo * mix(0.72, 1.22, ham);
            albedo = mix(iron_col, vec3(0.24, 0.09, 0.03), rust * 0.55);
            metallic = mix(0.90, 0.18, rust * 0.65);
            roughness = mix(0.26, 0.82, rust * 0.70);
        } else if (mat_id == 4) { // Faceted Translucent Quartz / Selenite Crystal + View-Dependent Micro-Glints
            float striations = sin(q.y * 751.0 * TAU + fbm2(q, 1179.0) * 3.0) * 0.5 + 0.5;
            float internal = fbm2(q, 999.0);
            vec3 facet_cell = wrap(floor(q * 7340.0), vec3(7340.0));
            vec3 facet_n = normalize(n_geom + (hash33(facet_cell) - 0.5) * 0.45);
            float glint = pow(max(dot(reflect(-view_dir, facet_n), view_dir), 0.0), 24.0) * detail_fade;
            albedo *= mix(0.82, 1.24, mix(striations, internal, 0.55));
            albedo += vec3(0.45, 0.62, 0.78) * glint;
            roughness = 0.065;
            sss = 0.65; // §7.4 #8 Selenite crystal subsurface scattering (AP3-B10)
        } else if (mat_id == 12) { // Phase-Coupled mat.glacial_ice (IOR = 1.310, F0 = 0.018009, cyan-blue transmission, §5.2, §6.1)
            float bubble = fbm2(q, 1098.0);
            float micro = (detail_fade > 0.05) ? fbm2(q, 3015.0) : 0.5;
            vec2 frac_vor = (lod_tier <= 1 && detail_fade > 0.04) ? voronoi3(q * 170.0, 170.0) : vec2(0.4, 0.4);
            float frost_vein = 1.0 - smoothstep(0.015, 0.075, frac_vor.y);
            if (detail_fade > 0.04 && lod_tier == 0) {
                vec4 ice_d = fbm2_d(q, 891.0);
                vec3 ig = ice_d.yzw * 0.085;
                n = normalize(n - (ig - n * dot(ig, n)) * detail_fade);
            }
            float ice_path = clamp(1.25 - abs(dot(n, view_dir)) * 0.85, 0.25, 1.50);
            vec3 ice_trans = exp(-ice_path * vec3(0.42, 0.12, 0.05));
            vec3 ice_tint = mix(vec3(0.56, 0.84, 0.96), vec3(0.86, 0.96, 1.00), bubble * 0.65 + micro * 0.35);
            albedo = mix(ice_tint * ice_trans, vec3(0.78, 0.93, 0.99), frost_vein * 0.48);
            roughness = mix(0.065, 0.16, frost_vein);
            metallic = 0.0;
            sss = 0.65;
            wet_coat = 0.55;
        } else if (mat_id == 10) { // Translucent Calcite Ceiling Drapery ("Bacon-Rind", §7.4 #4, AP3-B10)
            float band = sin(q.y * 584.0 * TAU + fbm2(q, 837.0) * 4.0) * 0.5 + 0.5;
            float rib = fbm2(q, 2232.0);
            albedo *= mix(vec3(0.74, 0.58, 0.44), vec3(1.16, 1.08, 0.96), mix(band, rib, 0.35));
            roughness = 0.24;
            sss = 0.45; // §7.4 #4 Drapery subsurface scattering
            wet_coat = 0.48;
        } else if (mat_id == 6) { // Bioluminescent Cave Flora, Mycelial Cords & Glowworm Snares (flicker-capped, D12)
            float gill = fbm2(q, 2880.0);
            float pulse = 1.0 + flick_amp * sin(time_s * 2.3 + (q.x * 71.0 + q.z * 54.0) * TAU);
            albedo *= mix(0.74, 1.28, gill) * pulse;
            roughness = 0.38;
            sss = 0.68;
        } else if (mat_id == 9) { // Wet Chitinous Predator Carapace & Troglomorphic Bio-Skin
            float pore = fbm2(q, 4194.0);
            float plate = sin(((q.x + q.z) * 501.0 + q.y * 334.0) * TAU + pore * 2.5) * 0.5 + 0.5;
            float iri = pow(1.0 - max(dot(n_geom, view_dir), 0.0), 3.0);
            albedo *= mix(0.76, 1.20, mix(pore, plate, 0.45));
            albedo += vec3(0.03, 0.07, 0.09) * iri;
            roughness = mix(0.18, 0.42, pore);
            metallic = 0.08;
            sss = 0.32;
        } else { // Natural Stratified Geological Cave Rock (0), Lustrous Calcite Flowstone (7), & Metallic Ore Rock (8)
            // Single-pass analytical FBM derivatives (replaces 6x central-difference heightfield evaluations)
            vec4 lo_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm3_d(q, 90.0) : vec4(fbm2(q, 90.0), 0.0, 0.0, 0.0);
            float warp_lo = lo_d.x;
            float xz_wave = (q.x + q.z) * 6.0 * TAU;
            float strata_phase = q.y * 129.0 * TAU + warp_lo * 3.6 + sin(xz_wave) * 1.55;
            float strata_wave = sin(strata_phase);

            vec4 hi_d = (detail_fade > 0.02)
                ? ((lod_tier == 0) ? fbm3_d(q * 360.0 + vec3(warp_lo * 0.85), vec3(360.0), 360.0)
                                   : vec4(fbm2(q * 360.0 + vec3(warp_lo * 0.85), vec3(360.0), 360.0), 0.0, 0.0, 0.0))
                : vec4(0.5, 0.0, 0.0, 0.0);
            float warp_hi = hi_d.x;
            float crag_s = warp_hi * 2.0 - 1.0;
            float crag = 1.0 - abs(crag_s);

            vec4 gr_d = (detail_fade > 0.02 && lod_tier == 0) ? fbm2_d(q, 1467.0) : vec4(0.5, 0.0, 0.0, 0.0);
            float h_c = strata_wave * 0.28 + crag * 0.34 + gr_d.x * 0.38;

            if (detail_fade > 0.02 && lod_tier == 0) {
                float cs_xz = cos(xz_wave) * (1.55 * 0.15);
                vec3 strata_g = cos(strata_phase) * (vec3(cs_xz, 3.1, cs_xz) + lo_d.yzw * (0.36 * 3.6));
                vec3 crag_g = -sign(crag_s) * 2.0 * (hi_d.yzw * 1.38);
                vec3 grain_g = gr_d.yzw * 5.6;
                // Scale analytical gradient to match eps=0.042 central-difference amplitude (~2*eps = 0.084)
                vec3 rg = (strata_g * 0.28 + crag_g * 0.32 + grain_g * 0.24) * 0.068;
                float bump_amp = ((mat_id == 7) ? 1.35 : 2.15) * detail_fade;
                n = normalize(n - (rg - n * dot(rg, n)) * bump_amp);
            }

            float strata = smoothstep(-0.75, 0.75, strata_wave);
            float thin_bed = smoothstep(0.65, 0.95, abs(sin(q.y * 396.0 * TAU + warp_lo * 5.2)));
            float grit = (detail_fade > 0.08) ? vnoise(q, 6291.0) : 0.5;
            float speck = (mat_id == 7 && detail_fade > 0.12) ? smoothstep(0.74, 0.92, vnoise(q, 11010.0)) : 0.0;

            float hairline = 1.0;
            if (lod_tier == 0 && cam_dist < 18.0) {
                float h_fade = 1.0 - smoothstep(10.0, 18.0, cam_dist);
                vec3 f_warp = vec3(warp_lo, warp_hi, gr_d.x) * 1.05;
                vec2 vor = voronoi3(q * 126.0 + f_warp, 126.0);
                hairline = mix(1.0, mix(0.76, 1.0, smoothstep(0.008, 0.042, vor.y)), h_fade);
            }

            // Realistic mineral color palettes (sedimentary ochre/slate vs wet calcite travertine flowstone)
            vec3 band_lo = (mat_id == 7) ? vec3(0.56, 0.64, 0.68) : vec3(0.52, 0.48, 0.44);
            vec3 band_hi = (mat_id == 7) ? vec3(1.14, 1.18, 1.22) : vec3(1.16, 1.08, 0.95);
            vec3 iron_stain = vec3(0.86, 0.66, 0.48);
            vec3 mineral = mix(band_lo, band_hi, strata);
            mineral = mix(mineral, mineral * 0.82, thin_bed * 0.38);
            mineral = mix(mineral, mineral * iron_stain, smoothstep(0.55, 0.85, warp_hi) * 0.35);
            mineral *= mix(0.82, 1.14, h_c * 0.5 + 0.5) * mix(0.91, 1.09, grit) * hairline;
            ao *= mix(0.82, 1.0, hairline);

            // Vertical mineral drip / flowstone curtain streaks & capillary moisture near water
            float drip = smoothstep(0.48, 0.84, fbm2(q * vec3(504.0, 72.0, 504.0), vec3(504.0, 72.0, 504.0), 72.0));
            float wet = clamp(max(v_rgba.a * 0.65 + drip * 0.32, water_wet_band * 0.95), 0.0, 1.0);
            if (mat_id == 7) {
                // Ribbed lustrous wet travertine / calcite sheen with subtle crystal micro-sparkle
                float rib = sin((q.x + q.z) * 217.0 * TAU + warp_hi * 4.5) * 0.5 + 0.5;
                mineral *= mix(0.86, 1.12, rib);
                mineral += vec3(0.18, 0.24, 0.28) * speck * wet;
            }
            albedo *= mineral * mix(1.0, 0.58, wet);
            roughness = (mat_id == 7) ? 0.16 : mix(0.92, 0.24, wet); // §7.4 #5 Flowstone roughness = 0.16 (AP3-B10)
            sss = (mat_id == 7) ? 0.22 : 0.0;
            wet_coat = (mat_id == 7) ? clamp(0.45 + wet * 0.55, 0.0, 1.0) : (wet * 0.85);

            // Subtle shoreline meniscus & underwater refracted caustics on submerged basin rock.
            if (water_y > -90.0) {
                float shore_meniscus = exp(-abs(wp.y - water_y) * 18.0);
                albedo = mix(albedo, albedo + vec3(0.08, 0.14, 0.16), shore_meniscus * 0.55);
                if (wp.y < water_y && detail_fade > 0.05) {
                    float sub_c = voronoi2_caustic(q.xz * 432.0 + vec2(time_s * 0.25, -time_s * 0.19), 432.0, time_s * 1.05);
                    albedo += vec3(0.03, 0.11, 0.14) * pow(clamp(sub_c * 1.3, 0.0, 1.0), 3.4) * exp(-(water_y - wp.y) * 0.7);
                }
            }

            // Fine branching metallic sulfide & quartz ore veins naturally emerging on mine walls (mat_id == 8)
            if (mat_id == 8 && lod_tier <= 1 && detail_fade > 0.08) {
                float wall_mask = smoothstep(0.68, 0.28, abs(n_geom.y));
                vec3 ov_warp = vec3(warp_lo, warp_hi, gr_d.x) * 0.85;
                vec2 ov = voronoi3(q * 115.0 + ov_warp, 115.0);
                float vein_core = (1.0 - smoothstep(0.010, 0.044, ov.y)) * wall_mask;
                float quartz_rim = (1.0 - smoothstep(0.036, 0.088, ov.y)) * (1.0 - vein_core) * wall_mask;
                float iri = dot(n, view_dir) * 4.6 + gr_d.x * 3.5;
                vec3 ore_col = vec3(0.78 + 0.20 * sin(iri), 0.60 + 0.18 * sin(iri + 1.4), 0.24 + 0.16 * sin(iri + 3.6));
                albedo = mix(albedo, vec3(0.72, 0.70, 0.66), quartz_rim * 0.52);
                albedo = mix(albedo, ore_col, vein_core);
                metallic = mix(metallic, 0.88, vein_core);
                roughness = mix(roughness, 0.18, vein_core);
            }
        }
    } else { // Full Multi-Channel Synthesized PBR Material Sampling (uAlbedoAo + uNormalRoughMetal)
        vec4 aa = texture(uAlbedoAo, v_uv);
        vec4 nrm_rm = texture(uNormalRoughMetal, v_uv);
        vec3 tex_alb = pow(clamp(aa.rgb, 0.0, 1.0), vec3(2.2));
        if (pc.camera_pos_mode.w > 0.5) {
            albedo = is_emissive ? pow(clamp(v_color * 0.52, 0.0, 1.0), vec3(2.0))
                                 : mix(tex_alb, tex_alb * clamp(albedo * 1.45, 0.25, 1.65), 0.65);
        } else {
            albedo = tex_alb;
        }
        ao = clamp(aa.a, 0.12, 1.0);
        n = perturb_normal_cotangent(n, wp, v_uv, nrm_rm.rg);
        roughness = is_emissive ? 0.24 : clamp(nrm_rm.b, 0.05, 1.0);
        metallic = is_emissive ? 0.0 : clamp(nrm_rm.a, 0.0, 1.0);
        if (is_emissive) sss = 0.55;
    }

    float shade_mode = pc.key_color_shade.w;
    if (shade_mode > 0.5 && shade_mode < 1.5) {
        vec3 nc = n * 0.5 + 0.5;
        out_color = vec4(pow(nc, vec3(2.2)), 1.0); return;
    }
    if (shade_mode >= 1.5 && shade_mode < 2.5) {
        vec3 ac = clamp(albedo, 0.0, 1.0);
        out_color = vec4(ac, 1.0); return;
    }
    if (shade_mode >= 2.5 && shade_mode < 3.5) {
        vec3 dc = vec3(exp(-cam_dist * 0.042));
        out_color = vec4(pow(dc, vec3(2.2)), 1.0); return;
    }
    if (shade_mode >= 3.5) { // Shade Mode 4: Real-Time 3-Tier LOD Visualizer (LOD0=Emerald, LOD1=Amber, LOD2=Azure)
        vec3 lod_c = (lod_tier == 0) ? vec3(0.16, 0.85, 0.42)
                   : ((lod_tier == 1) ? vec3(0.95, 0.68, 0.16)
                                      : vec3(0.22, 0.56, 0.96));
        float lam = 0.35 + 0.65 * max(dot(n, normalize(vec3(0.4, 0.8, 0.4))), 0.0);
        vec3 c = lod_c * lam * ao;
        out_color = vec4(pow(c, vec3(2.2)), 1.0); return;
    }

    // Primary Player Lantern + 6-Face Omnidirectional Cubemap 12-Tap Vogel PCF Shadow
    vec3 to_light = pc.light_pos_radius.xyz - wp;
    float ldist = length(to_light);
    vec3 ldir = ldist > 1e-4 ? (to_light / ldist) : vec3(0.0, 1.0, 0.0);
    float max_sh_r = max(pc.light_pos_radius.w * 2.0, 10.0);
    float r_norm = ldist / max(pc.light_pos_radius.w, 4.0);
    float atten = 1.0 / (1.0 + 4.4 * r_norm * r_norm);
    float ndotl_key = max(dot(n, ldir), 0.0);
    vec3 lamp_col = mix(pc.key_color_shade.rgb, vec3(0.25, 0.65, 1.85), clamp(uLights.env_params.z, 0.0, 0.65));
    vec3 direct = vec3(0.0);
    if (ndotl_key > 0.001 || sss > 0.01) {
        float sh = shadows_on ? sample_cube_shadow_pcf(-to_light, max_sh_r, ndotl_key, q) : 1.0;
        direct = eval_ggx_direct(n, view_dir, ldir, albedo, roughness, metallic, sss, wet_coat) * lamp_col * (atten * sh * PI);
    }

    // 16 Dynamic World Lights (Braziers, XPBD Hanging Lanterns, Crystals, Bioluminescence, Forges) + Rippled Water Mirror Glints
    vec3 water_refl_accum = vec3(0.0);
    vec3 refl_view = reflect(-view_dir, n);
    int n_lights = clamp(int(uLights.meta.x + 0.5), 0, 16);
    for (int i = 0; i < n_lights; ++i) {
        vec3 dl = uLights.pos_rad[i].xyz - wp;
        float lr = max(uLights.pos_rad[i].w, 1.5);
        float max_d = lr * 2.3;
        float d2 = dot(dl, dl);
        if (d2 < max_d * max_d) {
            float ld = sqrt(d2);
            vec3 li_dir = ld > 1e-4 ? (dl / ld) : vec3(0.0, 1.0, 0.0);
            float ndl_i = dot(n, li_dir);
            if (ndl_i <= 0.0 && sss <= 0.01 && mat_id != 5) continue;
            float wn = ld / lr;
            float sc = clamp(1.0 - wn * wn * 0.19, 0.0, 1.0);
            float la = (sc * sc) / (1.0 + 5.6 * wn * wn);
            vec3 lcol = uLights.col_int[i].rgb;
            float flick = 1.0 + step(lcol.b * 1.35, lcol.r) * (flick_amp * sin(time_s * 7.3 + float(i) * 2.1));
            if (ndl_i > 0.0 || sss > 0.01) {
                direct += eval_ggx_direct(n, view_dir, li_dir, albedo, roughness, metallic, sss, wet_coat)
                        * lcol * (uLights.col_int[i].w * la * flick * PI);
            }
            if (mat_id == 5 || mat_id == 12) {
                float spec_mir = pow(max(dot(refl_view, li_dir), 0.0), (mat_id == 5) ? 42.0 : 56.0);
                water_refl_accum += lcol * (uLights.col_int[i].w * la * flick * spec_mir * ((mat_id == 5) ? 1.85 : 0.85));
            }
        }
    }

    float fresnel = pow(1.0 - max(dot(n, view_dir), 0.0), 5.0);
    vec3 ambient = albedo * mix(vec3(0.010, 0.011, 0.016), vec3(0.022, 0.032, 0.048), n.y * 0.5 + 0.5) * ao;
    if (mat_id == 5) {
        float f_water = 0.021 + 0.979 * fresnel;
        ambient += (vec3(0.022, 0.082, 0.112) + water_refl_accum) * (0.28 + 1.15 * f_water);
    } else if (mat_id == 4) {
        ambient += albedo * (0.30 + 0.82 * fresnel);
    } else if (mat_id == 12) {
        const float f0_ice = 0.018009; // ((1.310 - 1.0) / (1.310 + 1.0))^2 (§5.2, §13.2)
        float f_ice = f0_ice + (1.0 - f0_ice) * fresnel;
        float ice_thick = clamp(1.25 - abs(dot(n, view_dir)) * 0.85, 0.25, 1.50);
        vec3 ice_trans = exp(-ice_thick * vec3(0.42, 0.12, 0.05));
        ambient += (albedo * ice_trans * 0.24 + (vec3(0.045, 0.145, 0.215) + water_refl_accum * 0.45) * f_ice);
    }

    vec3 piezo = (uLights.env_params.y > 0.0001)
               ? (vec3(0.32, 0.48, 1.95) * (uLights.env_params.y * pow(fbm2(q, 918.0), 4.0)))
               : vec3(0.0);
    // 4-step Volumetric Shadow-Masked Cave Mist & Dust Mie Scattering (skipped when dust_scatter <= 0)
    float vol_scatter = 0.0;
    if (uLights.env_params.x > 0.0001) {
        float ray_max = min(cam_dist, 15.0);
        float vol_acc = 0.0;
        const float t_fracs[4] = float[4](0.18, 0.42, 0.66, 0.88);
        vec3 cam_p = pc.camera_pos_mode.xyz;
        vec3 ray_d = -view_dir;
        for (int s = 0; s < 4; ++s) {
            vec3 sp = cam_p + ray_d * (ray_max * t_fracs[s]);
            vec3 l_vec = sp - pc.light_pos_radius.xyz;
            float ld_s = length(l_vec);
            float att_s = 1.0 / (1.0 + 0.16 * ld_s * ld_s);
            float sh_s = 1.0;
            if (shadows_on && ld_s > 0.25 && ld_s < max_sh_r) {
                float occ_s = texture(uLanternShadow, l_vec / ld_s).r;
                sh_s = ((ld_s / max_sh_r) <= occ_s + 0.008) ? 1.0 : 0.08;
            }
            vol_acc += att_s * sh_s;
        }
        vol_scatter = uLights.env_params.x * 0.048 * (vol_acc * 0.25) * (ray_max / 15.0);
    }
    vec3 emissive = is_emissive ? pow(v_color / max(max_c, 1.0), vec3(1.6)) * clamp((max_c - 1.0) * 1.35, 0.25, 2.4) : vec3(0.0);
    vec3 lit = direct * mix(0.24, 1.0, ao) + ambient + emissive + piezo + lamp_col * vol_scatter;

    // Distance-matched subterranean depth fog + single-application underwater Beer-Lambert absorption & silt-out turbidity (D11).
    float eff_fog_d = max(pc.fog_color_density.w, 0.0);
    vec3 eff_fog_c = pc.fog_color_density.rgb;
    if (cam_underwater) {
        vec3 beer = exp(-cam_dist * vec3(0.26, 0.085, 0.068));
        lit *= beer;
        eff_fog_d = max(eff_fog_d, 0.11 + uLights.env_params.w * 0.95);
        eff_fog_c = mix(vec3(0.008, 0.048, 0.064), vec3(0.09, 0.072, 0.042), clamp(uLights.env_params.w, 0.0, 0.90));
    }
    float horizon_veil = 1.0 - smoothstep(64.0, 96.0, cam_dist);
    float fog_t = clamp(exp(-cam_dist * eff_fog_d) * horizon_veil, 0.0, 1.0);
    out_color = vec4(mix(eff_fog_c, lit, fog_t), 1.0);
}
