#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 color;
layout(set = 2, binding = 0) uniform sampler2D scene_color;
layout(set = 2, binding = 1) uniform sampler2D scene_depth;
layout(set = 2, binding = 2) uniform sampler2D bloom_half;
layout(set = 2, binding = 3) uniform sampler2D bloom_quarter;
layout(set = 3, binding = 0, std140) uniform PostSettings {
    vec4 effects; // x = bloom, y = dof, z = tilt_shift, w = hd_enabled
};

vec3 aces_filmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 rgb = texture(scene_color, texcoord).rgb;
    if (effects.w == 0.0 || (effects.x == 0.0 && effects.y == 0.0 && effects.z == 0.0)) {
        color = vec4(rgb, 1.0);
        return;
    }

    vec2 texel_size = 1.0 / vec2(textureSize(scene_color, 0));

    // 20-tap Golden-Angle Vogel Disk Macro Bokeh Tilt-Shift Depth of Field.
    // Sprites (encoded with negative scene_depth) stay razor-sharp everywhere on screen.
    if (effects.y > 0.0 || effects.z > 0.0) {
        float raw_depth = texture(scene_depth, texcoord).r;
        float focus = abs(texture(scene_depth, vec2(0.5, 0.50)).r);
        if (raw_depth >= 0.0) {
            float depth_error = (raw_depth > 0.0 && focus > 0.0) ? abs(raw_depth - focus) : 0.0;
            float tilt_band = smoothstep(0.27, 0.52, abs(texcoord.y - 0.49));
            float coc = clamp(effects.y * depth_error * 0.55 + effects.z * tilt_band * 1.05, 0.0, 1.0);

            if (coc > 0.015) {
                float max_radius = 7.0 * coc;
                vec3 acc = rgb;
                float w_sum = 1.0;
                const float golden = 2.39996323;
                for (int i = 1; i <= 20; ++i) {
                    float fi = float(i);
                    float r = sqrt(fi / 20.0) * max_radius;
                    float a = fi * golden;
                    vec2 sample_uv = clamp(texcoord + vec2(cos(a), sin(a)) * r * texel_size, vec2(0.001), vec2(0.999));
                    if (texture(scene_depth, sample_uv).r < 0.0) continue;
                    vec3 s = texture(scene_color, sample_uv).rgb;
                    float luma = dot(s, vec3(0.2126, 0.7152, 0.0722));
                    float w = 1.0 + 1.5 * luma * luma;
                    acc += s * w;
                    w_sum += w;
                }
                rgb = mix(rgb, acc / w_sum, smoothstep(0.015, 0.24, coc));
            }
        }
    }

    // Dual-radius linear HDR Gaussian bloom + localized bounce-light spill from glowing lanterns/crystals/shafts.
    if (effects.x > 0.0) {
        vec3 b_half = texture(bloom_half, texcoord).rgb;
        vec3 b_quarter = texture(bloom_quarter, texcoord).rgb;
        rgb += rgb * b_quarter * (effects.x * 0.55);
        rgb += effects.x * (0.45 * b_half + 0.65 * b_quarter);
    }

    // Octopath-style theatrical miniature vignette framing the center diorama.
    vec2 centered = (texcoord - vec2(0.5)) * vec2(1.12, 1.0);
    float vig = mix(1.0, 0.62, smoothstep(0.46, 1.08, length(centered)));
    rgb *= vig;

    // Gentle linear-space vibrance, ACES filmic tone curve, and sRGB gamma encode.
    float luma = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    rgb = mix(vec3(luma), rgb, 1.10);
    rgb = aces_filmic(max(rgb, vec3(0.0)) * 1.18);
    rgb = pow(rgb, vec3(1.0 / 2.1));

    color = vec4(rgb, 1.0);
}
