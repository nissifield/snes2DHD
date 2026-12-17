#version 450
#extension GL_EXT_control_flow_attributes : require

layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 color;
layout(set = 2, binding = 0) uniform sampler2D scene_color;
layout(set = 2, binding = 1) uniform sampler2D scene_depth;
layout(set = 2, binding = 2) uniform sampler2D bloom_half;
layout(set = 2, binding = 3) uniform sampler2D bloom_quarter;
layout(set = 3, binding = 0, std140) uniform PostSettings {
    vec4 effects; // x = bloom, y = dof, z = tilt_shift, w = focus distance (zero for stock)
    vec4 sunlight; // Source UV, lighting mode and emulated seconds.
};

float dust(vec2 uv, float time) {
    vec2 g = uv * vec2(17.0, 13.0) + time * vec2(0.075, 0.14);
    vec2 cell = floor(g);
    vec3 seed = fract(vec3(cell.xyx) * vec3(0.1031, 0.11369, 0.13787));
    seed += dot(seed, seed.yzx + 19.19);
    vec3 rnd = fract((seed.xxy + seed.yzz) * seed.zyx);
    vec2 pos = 0.2 + 0.6 * rnd.xy + 0.1 * sin(time * 0.8 + rnd.yz * 6.28);
    vec2 delta = fract(g) - pos;
    return exp(-dot(delta, delta) * 460.0) * rnd.z * rnd.z;
}

vec3 sunlit(vec3 rgb, float depth, float focus) {
    vec2 p = texcoord - sunlight.xy;
    bool window = sunlight.z == 3.0;
    bool day = sunlight.z == 2.0;
    bool sprite = depth < 0.0;
    float tone = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    float visible = smoothstep(0.0002, 0.013, tone);
    float far = smoothstep(0.01, 0.46, abs(depth) - focus);
    vec3 amber = vec3(1.0, 0.62, 0.26);
    if (!day && sunlight.z < 4.0) {
        rgb = mix(rgb, vec3(0.15, 0.18, 0.34), visible * far * (sprite ? 0.02 : 0.085));
    }
    if (window) {
        float reach = max(p.y, 0.0);
        float x = p.x + reach * 0.24;
        float width = 0.078 + reach * 0.15;
        float u = x / width;
        float shafts = exp(-u*u) * smoothstep(-0.06, 0.05, p.y) * exp(-reach * 2.8);
        float bars = smoothstep(0.06, 0.34, abs(sin(u * 4.8 + 0.12)));
        shafts *= (0.39 + 0.61 * bars) * (0.87 + 0.13 * sin(25.0*u));
        float halo = exp(-length(p * vec2(1.25, 1.0)) * 12.0);
        float scatter = 0.18 * shafts + 0.36 * halo;
        float mote = dust(texcoord, sunlight.w) * min(1.0, (shafts + halo) * 4.0);
        float floorLight = exp(-u*u * 1.55 - 20.0 * pow(abs(p.y - 0.43), 2.0));
        rgb *= 1.0 + amber * (floorLight * 1.3 + halo * 0.7);
        rgb += amber * (scatter + 0.56 * mote) * (sprite ? 0.18 : 1.0) * smoothstep(0.0, 0.0006, tone);
    }
    if (!sprite) {
        // Raised details occlude the nearby ground on the side opposite the sun.
        vec2 stepUV = vec2(window ? 0.004 : -0.004, -0.006);
        float shade = 0.0;
        for (int i = 1; i <= 5; ++i) {
            float z = texture(scene_depth, texcoord + stepUV * float(i)).r;
            if (z > 0.0) shade += smoothstep(0.02, 0.075, depth - z) * (0.18 - float(i)*0.02);
        }
        rgb *= 1.0 - vec3(1.0, 0.93, 0.74) * shade;
    }
    float vignette = smoothstep(0.27, 0.73, length((texcoord - 0.5) * vec2(1.1, 1.0)));
    if (day || sunlight.z >= 4.0) vignette *= 0.40;
    rgb *= mix(vec3(1.0), vec3(0.38, 0.45, 0.62), vignette);
    return rgb;
}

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
    // Sunlit scenes need tone mapping even with bloom and lens blur disabled.
    if (effects.w == 0.0 || (sunlight.z == 0.0 && effects.x == 0.0 && effects.y == 0.0 && effects.z == 0.0)) {
        color = vec4(rgb, 1.0);
        return;
    }

    vec2 texel_size = 1.0 / vec2(textureSize(scene_color, 0));

    float raw_depth = texture(scene_depth, texcoord).r;
    // Sample a Vogel disk on the scenery, keeping the focus plane fixed.
    // Negative depth keeps character silhouettes sharp.
    if (effects.y > 0.0 || effects.z > 0.0) {
        // A sprite or doorway crossing screen center must not refocus the whole scene.
        float focus = effects.w;
        if (raw_depth > 0.0) {
            // Keep the play area in focus for every lighting mode. The
            // receding scenery softens sooner than the foreground edge.
            float depth_error = max(raw_depth - focus - 0.08, 0.0);
            float tilt_band = smoothstep(0.14, 0.50, 0.51 - texcoord.y)
                            + 0.68 * smoothstep(0.22, 0.50, texcoord.y - 0.51);
            float coc = clamp(effects.y * depth_error * 0.55 + effects.z * tilt_band * 1.05, 0.0, 1.0);

            if (coc > 0.015) {
                float max_radius = clamp(0.010 / texel_size.y, 3.0, 16.0) * coc;
                vec3 acc = rgb;
                float w_sum = 1.0;
                const float golden = 2.39996323;
                const int taps = 16;
                // Constant disk offsets let the driver fold the trig and square roots.
                [[unroll]] for (int i = 1; i <= taps; ++i) {
                    float fi = float(i);
                    float r = sqrt(fi / float(taps)) * max_radius;
                    float a = fi * golden;
                    vec2 sample_uv = texcoord + vec2(cos(a), sin(a)) * r * texel_size;
                    // Check all four texels used by the linear colour sampler.
                    // Even a single sprite texel would leave a halo in the blur.
                    if (any(lessThan(textureGather(scene_depth, sample_uv), vec4(0.0)))) continue;
                    vec3 s = textureLod(scene_color, sample_uv, 0.0).rgb;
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

    if (sunlight.z > 0.0) {
        float z = raw_depth;
        float exposure = 0.68;
        if (sunlight.z == 4.0 || sunlight.z == 6.0 || sunlight.z == 10.0) exposure = 0.78;
        if (sunlight.z == 7.0 || sunlight.z == 11.0) exposure = 0.60;
        rgb = sunlit(max(rgb, vec3(0.0)) * (z < 0.0 ? 0.94 : exposure), z, effects.w);
        // Invert the scene's palette transfer directly, compressing only bright highlights.
        vec3 excess = max(rgb - 0.72, vec3(0.0));
        rgb = min(rgb, vec3(0.72)) + excess / (1.0 + excess / 0.28);
        color = vec4(pow(rgb, vec3(1.0 / 2.1)), 1.0);
        return;
    }
    // Octopath-style theatrical miniature vignette framing the center diorama.
    vec2 centered = (texcoord - vec2(0.5)) * vec2(1.12, 1.0);
    float vig = mix(1.0, 0.76, smoothstep(0.46, 1.08, length(centered)));
    rgb *= vig;

    // Blend in the native palette to retain dark outlines and midtone detail.
    rgb = max(rgb, vec3(0.0));
    rgb = mix(min(rgb, vec3(1.0)), aces_filmic(rgb), 0.48);
    rgb = pow(rgb, vec3(1.0 / 2.1));

    color = vec4(rgb, 1.0);
}
