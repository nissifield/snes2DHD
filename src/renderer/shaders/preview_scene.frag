#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in float view_depth;
layout(location = 3) in vec3 world_pos;
layout(set = 2, binding = 0) uniform sampler2D image;
layout(set = 3, binding = 0, std140) uniform DrawSettings {
    vec4 light;
    vec4 flags;
};

layout(location = 0) out vec4 color;
layout(location = 1) out float depth;

float sample_luma(vec2 uv) {
    vec4 t = texture(image, uv);
    return dot(t.rgb, vec3(0.2126, 0.7152, 0.0722)) * t.a;
}

void main() {
    vec2 uv = flags.w > 0.0 ? fract(texcoord) : texcoord;
    vec4 texel = texture(image, uv);
    if (flags.z == 0.0) {
        color = vec4(texel.rgb, 1.0);
        depth = 0.0;
        return;
    }

    if (flags.y > 0.0) {
        // Soft procedural elliptical contact shadow grounded under character clusters.
        if (world_normal.z < -0.5) {
            vec2 p = (texcoord - vec2(0.5, 0.56)) * vec2(2.0, 2.05);
            float r2 = dot(p, p);
            if (r2 >= 1.0) discard;
            float a = smoothstep(1.0, 0.08, r2) * 0.80;
            color = vec4(0.004, 0.007, 0.025, a);
            depth = view_depth;
            return;
        }
        // Legacy cutout shadow fallback for non-tilted unit tests.
        if (flags.x > 0.0) {
            if (round(texel.a * 255.0) != flags.x) discard;
            texel.a = 1.0;
        }
        if (texel.a == 0.0) discard;
        color = vec4(0.0, 0.0, 0.0, texel.a * 0.42);
        depth = view_depth;
        return;
    }

    if (flags.x > 0.0) {
        if (round(texel.a * 255.0) != flags.x) discard;
        texel.a = 1.0;
    }
    if (texel.a == 0.0) discard;

    // Full ambient (1.0) passes unattenuated sRGB through for crisp BG3 overlays and unlit scenes.
    if (light.x >= 0.999 && light.x <= 1.001) {
        color = vec4(texel.rgb, texel.a);
        depth = view_depth;
        return;
    }

    // Additive volumetric light layers (window sunbeams, floating magic rings):
    // preserve natural hues with soft feathered fringes and a warm sunlit glow.
    if (light.x > 1.05) {
        vec3 glow_lin = pow(max(texel.rgb, vec3(0.0)), vec3(1.35)) * vec3(1.10, 1.02, 0.88) * 0.88;
        color = vec4(glow_lin, texel.a);
        depth = view_depth;
        return;
    }

    // Convert SNES sRGB pixel art into linear space for rich physically-based Octopath lighting.
    vec3 albedo = pow(max(texel.rgb, vec3(0.0)), vec3(2.1));
    float luma = dot(texel.rgb, vec3(0.2126, 0.7152, 0.0722));
    float peak = max(max(texel.r, texel.g), texel.b);
    float valley = min(min(texel.r, texel.g), texel.b);
    float sat = peak - valley;

    vec3 N = normalize(world_normal);
    vec3 L = normalize(-light.yzw);
    bool is_sprite = flags.x > 0.0;

    // Derive real-time Sobel micro-normal relief from native SNES pixels (zero redrawn art).
    vec2 ts = 1.0 / vec2(textureSize(image, 0));
    float bump_scale = is_sprite ? 0.55 : 1.35;
    float hL = sample_luma(uv - vec2(ts.x, 0.0));
    float hR = sample_luma(uv + vec2(ts.x, 0.0));
    float hU = sample_luma(uv - vec2(0.0, ts.y));
    float hD = sample_luma(uv + vec2(0.0, ts.y));
    vec3 ref_axis = abs(N.x) > 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(N, ref_axis));
    vec3 B = normalize(cross(N, T));
    vec3 N_bump = normalize(N + T * ((hL - hR) * bump_scale) + B * ((hD - hU) * bump_scale));

    float ndotl = max(dot(N_bump, L), 0.0);
    float wrap = clamp(dot(N_bump, L) * 0.5 + 0.5, 0.0, 1.0);

    // Octopath-style moody cool-indigo shadows vs warm golden key light in linear space.
    float amb_lin = light.x * light.x;
    vec3 cool_shadow = vec3(0.46, 0.55, 0.84) * (is_sprite ? mix(amb_lin, 0.65, 0.40) : amb_lin);
    vec3 warm_key = vec3(1.16, 1.02, 0.84);
    vec3 lighting = cool_shadow + warm_key * mix(wrap * 0.22, ndotl * 0.82, 0.78);

    // Theatrical miniature stage pool: bright warm center, moody shaded periphery.
    float radial = length(world_pos.xy * vec2(0.55, 0.75));
    float stage_pool = mix(1.08, 0.54, smoothstep(0.24, 1.25, radial));
    if (is_sprite) {
        // Upright characters catch crisp directional key + warm rim pop against the floor.
        lighting *= mix(1.06, 0.90, smoothstep(0.55, 1.35, radial));
    } else {
        lighting *= stage_pool;
    }

    // Subtle Blinn-Phong specular glints on stone brick bevels, wood trim, and water/metal.
    vec3 V = normalize(vec3(0.0, 0.18, 1.0));
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(N_bump, H), 0.0), 32.0);
    vec3 spec_col = warm_key * spec * (is_sprite ? 0.06 : 0.18) * smoothstep(0.20, 0.85, luma);

    vec3 lit = albedo * lighting + spec_col;

    // Gentle cool aerial perspective haze on distant upper diorama background.
    if (!is_sprite) {
        float haze = smoothstep(2.35, 3.35, view_depth) * 0.14;
        vec3 haze_tint = vec3(0.03, 0.045, 0.11);
        lit = mix(lit, haze_tint, haze);
    }

    // Selective HDR emissive boost ONLY for true intense light sources (lantern flames, crystals, fire),
    // keeping sunlit grass, dirt paths, wood walls, and cottages natural and un-blown-out.
    float is_emitter = smoothstep(0.72, 0.94, sat) * smoothstep(0.86, 0.98, peak);
    lit += albedo * is_emitter * 0.85;

    color = vec4(lit, texel.a);
    // Negative depth tags sprites (Ark, NPCs, floating sign/banner text) so DoF keeps them razor-sharp.
    depth = is_sprite ? -view_depth : view_depth;
}
