#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in float view_depth;
layout(location = 3) in vec3 world_pos;
layout(set = 2, binding = 0) uniform sampler2D image;
layout(set = 3, binding = 0, std140) uniform DrawSettings {
    vec4 light;
    vec4 flags; // sprite ID, shadow, sampling (0 stock, 1 pixel, 2 terrain, 3 anisotropic), repeat
    vec4 sunlight;
};

layout(location = 0) out vec4 color;
layout(location = 1) out float depth;

float sample_luma(vec4 t) {
    return dot(t.rgb, vec3(0.2126, 0.7152, 0.0722)) * t.a;
}

// Integrate a compact cosine kernel across each texel boundary. Only the
// edge straddling a display pixel blends, so square steps survive magnification.
vec2 edge_weight(vec2 offset, vec2 radius) {
    vec2 edge = clamp((0.5 - abs(offset)) / radius, 0.0, 1.0);
    return 0.5 - 0.5 * sin(1.570796327 * edge);
}

vec3 bandlimited_pixel(vec4 center, vec4 x, vec4 y, vec2 uv, vec2 offset, vec2 w, vec2 step_uv) {
    // Alpha holds the sprite ID. Never mix tags, transparent holes or layer edges.
    if (x.a != center.a) w.x = 0.0;
    if (y.a != center.a) w.y = 0.0;
    vec3 row = mix(center.rgb, x.rgb, w.x);
    vec3 other = y.rgb;
    if (w.x * w.y > 0.0) {
        vec4 corner = textureLod(image, uv + sign(offset) * step_uv, 0.0);
        if (corner.a == center.a) other = mix(other, corner.rgb, w.x);
    }
    return mix(row, other, w.y);
}

// Only soften local peaks and troughs. A step or ramp has no reversal,
// so an isolated boundary keeps its original colour on each side.
vec3 reversal(vec4 lo, vec4 mid, vec4 hi) {
    if (lo.a != mid.a || hi.a != mid.a) return vec3(0.0);
    // Limit the correction to the weaker side to avoid colour halos.
    vec3 a = lo.rgb - mid.rgb, b = hi.rgb - mid.rgb;
    return 0.5 * (sign(a) + sign(b)) * min(abs(a), abs(b));
}

// All source images have one mip level. Only anisotropic sampling needs
// explicit gradients, taken before the coordinate wraps at the map edge.
vec4 sample_layer(vec2 uv, vec2 dx, vec2 dy) {
    if (flags.z == 3.0) return textureGrad(image, uv, dx, dy);
    return textureLod(image, uv, 0.0);
}

void main() {
    vec2 uv = flags.w > 0.0 ? fract(texcoord) : texcoord;
    ivec2 dims = textureSize(image, 0);
    vec2 size = vec2(dims);
    vec2 dx = dFdx(texcoord), dy = dFdy(texcoord);
    // Ownership and holes always come from an exact source pixel.
    bool terrain = flags.z >= 2.0;
    vec4 texel = terrain ? texelFetch(image, clamp(ivec2(uv * size), ivec2(0), dims - 1), 0)
                         : texture(image, uv);
    vec2 footprint = fwidth(texcoord * size);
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
            float a = (1.0 - smoothstep(0.08, 1.0, r2)) * 0.65;
            color = vec4(0.004, 0.007, 0.025, a);
            depth = view_depth;
            return;
        }
        // Filter the projected silhouette without picking up adjacent sprite tags.
        if (sunlight.z > 0.0 && flags.x > 0.0) {
            vec2 stepUV = 0.92 / vec2(textureSize(image, 0));
            float coverage = 0.0;
            for (int i = -1; i <= 1; ++i)
                for (int j = -1; j <= 1; ++j)
                    coverage += float(round(texture(image, uv + vec2(i,j) * stepUV).a * 255.0) == flags.x);
            if (coverage == 0.0) discard;
            color = vec4(0.002, 0.004, 0.014, coverage * 0.067);
            depth = view_depth;
            return;
        }
        if (flags.x > 0.0) {
            if (round(texel.a * 255.0) != flags.x) discard;
            texel.a = 1.0;
        }
        if (texel.a == 0.0) discard;
        color = vec4(0.0, 0.0, 0.0, texel.a * 0.42);
        depth = view_depth;
        return;
    }

    if (flags.x > 0.0 && round(texel.a * 255.0) != flags.x) discard;
    if (texel.a == 0.0) discard;
    bool is_sprite = flags.x > 0.0;
    float alpha = is_sprite ? 1.0 : texel.a;

    // Full ambient (1.0) passes unattenuated sRGB through for crisp BG3 overlays and unlit scenes.
    // A solid black backdrop also has zero reflectance, haze and emission.
    if ((light.x >= 0.999 && light.x <= 1.001) ||
        (!is_sprite && dims == ivec2(1) && texel.rgb == vec3(0.0))) {
        color = vec4(texel.rgb, alpha);
        depth = is_sprite ? -view_depth : view_depth;
        return;
    }

    // Additive volumetric light layers (window sunbeams, floating magic rings):
    // preserve natural hues with soft feathered fringes and a warm sunlit glow.
    if (light.x > 1.05) {
        vec3 glow_lin = pow(max(texel.rgb, vec3(0.0)), vec3(1.35)) * vec3(1.10, 1.02, 0.88) * 0.88;
        color = vec4(glow_lin, alpha);
        depth = view_depth;
        return;
    }

    vec2 ts = 1.0 / size;
    vec4 left = texel, right = texel, up = texel, down = texel;
    // Uniform backdrops have no texture edges or surface relief.
    if (dims != ivec2(1)) {
        left = sample_layer(uv - vec2(ts.x, 0.0), dx, dy);
        right = sample_layer(uv + vec2(ts.x, 0.0), dx, dy);
        up = sample_layer(uv - vec2(0.0, ts.y), dx, dy);
        down = sample_layer(uv + vec2(0.0, ts.y), dx, dy);
        vec2 offset = fract(uv * size) - 0.5;
        vec2 radius = clamp(footprint * (is_sprite ? 0.5 : 0.85), vec2(0.001), vec2(0.5));
        if (terrain) {
            // Follow the compressed axis, with a gradual transition as the
            // projected footprint grows. Remap within each pixel before sampling.
            vec2 span = sqrt(dx * dx + dy * dy) * size;
            vec2 stretch = span / max(min(span.x, span.y), 0.001);
            vec2 compression = smoothstep(1.02, 1.65, stretch);
            radius = mix(radius, vec2(0.5), compression);
            vec2 weight = edge_weight(offset, radius);
            vec2 coord = uv + (sign(offset) * weight - offset) * ts;
            vec4 filtered = sample_layer(coord, dx, dy);
            if (filtered.a == texel.a) {
                // Reuse the four lighting taps to damp alternating detail without
                // spreading hidden colours across holes or layer boundaries.
                vec2 amount = 0.065 + 0.15 * compression + 0.10 * smoothstep(0.20, 0.60, span);
                texel.rgb = filtered.rgb + amount.x * reversal(left, filtered, right)
                                         + amount.y * reversal(up, filtered, down);
            }
        } else {
            vec2 weight = edge_weight(offset, radius);
            texel.rgb = bandlimited_pixel(texel, offset.x < 0.0 ? left : right,
                                          offset.y < 0.0 ? up : down, uv, offset, weight, ts);
        }
    }

    // Convert SNES sRGB pixel art into linear space for rich physically-based Octopath lighting.
    vec3 albedo = pow(max(texel.rgb, vec3(0.0)), vec3(2.1));
    float luma = dot(texel.rgb, vec3(0.2126, 0.7152, 0.0722));
    float peak = max(max(texel.r, texel.g), texel.b);
    float valley = min(min(texel.r, texel.g), texel.b);
    float sat = peak - valley;

    vec3 N = normalize(world_normal);
    vec3 L = normalize(-light.yzw);

    // Derive real-time Sobel micro-normal relief from native SNES pixels (zero redrawn art).
    float bump_scale = is_sprite ? 0.35 : 0.80;
    float hL = sample_luma(left);
    float hR = sample_luma(right);
    float hU = sample_luma(up);
    float hD = sample_luma(down);
    vec3 ref_axis = abs(N.x) > 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(N, ref_axis));
    vec3 B = normalize(cross(N, T));
    vec3 N_bump = normalize(N + T * ((hL - hR) * bump_scale) + B * ((hD - hU) * bump_scale));

    float ndotl = max(dot(N_bump, L), 0.0);
    float wrap = clamp(dot(N_bump, L) * 0.5 + 0.5, 0.0, 1.0);

    // Octopath-style moody cool-indigo shadows vs warm golden key light in linear space.
    float amb_lin = light.x * light.x;
    vec3 cool_shadow = vec3(0.46, 0.55, 0.84) * (is_sprite ? mix(amb_lin, 0.65, 0.40) : amb_lin);
    vec3 warm_key = vec3(1.08, 1.01, 0.94);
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
    vec3 spec_col = warm_key * spec * (is_sprite ? 0.025 : 0.07) * smoothstep(0.20, 0.85, luma);

    vec3 lit = albedo * lighting + spec_col;

    // Gentle cool aerial perspective haze on distant upper diorama background.
    if (!is_sprite) {
        float haze = smoothstep(2.35, 3.35, view_depth) * 0.14;
        vec3 haze_tint = vec3(0.03, 0.045, 0.11);
        lit = mix(lit, haze_tint, haze * smoothstep(0.0, 0.16, luma));
    }

    // Selective HDR emissive boost ONLY for true intense light sources (lantern flames, crystals, fire),
    // keeping sunlit grass, dirt paths, wood walls, and cottages natural and un-blown-out.
    float is_emitter = smoothstep(0.72, 0.94, sat) * smoothstep(0.86, 0.98, peak);
    lit += albedo * is_emitter * 0.48;

    if (sunlight.z > 0.0) {
        vec3 gold = vec3(1.0, 0.69, 0.34);
        if (is_sprite) {
            // Catch the sun only along exposed top and side edges of the whole silhouette.
            vec2 edge = vec2(sign(light.y), 1.0) * ts;
            float rim = sunlight.z == 2.0 || sunlight.z >= 4.0 ? 0.0 : 1.0 - step(0.001, texture(image, uv - edge).a);
            lit = albedo * vec3(1.08, 1.05, 1.02) + gold * rim * (0.052 + luma * 0.35);
        } else {
            float relief = smoothstep(0.04, 0.65, ndotl);
            vec3 shade = vec3(0.34, 0.43, 0.72);
            vec3 direct = vec3(1.23, 1.06, 0.78);
            float key = mix(0.22, 0.93, relief) * stage_pool;
            if (sunlight.z == 3.0) key *= 0.34;
            if (sunlight.z >= 4.0) {
                shade = vec3(0.49, 0.55, 0.70);
                direct = vec3(1.12, 1.02, 0.86);
                key = mix(0.36, 0.88, relief) * mix(1.0, stage_pool, 0.55);
            }
            if (sunlight.z == 2.0 || sunlight.z == 4.0 || sunlight.z == 5.0 || sunlight.z == 6.0) {
                vec2 p = world_pos.xy;
                float canopy = sin(4.5*p.x + 3.7*p.y + 0.23*sunlight.w)
                             + 0.6*sin(7.2*p.x - 4.8*p.y - 0.17*sunlight.w);
                float sun = smoothstep(-1.2, 0.8, canopy);
                key *= sunlight.z == 6.0 ? 0.40 + 0.84 * sun : 0.76 + 0.39 * sun;
            } else if (sunlight.z == 7.0 || sunlight.z == 11.0) {
                // Warm light follows bright torch and hearth pixels, leaving unlit rock cool.
                float fire = smoothstep(0.24, 0.85, peak) * smoothstep(0.07, 0.44, texel.r - texel.b);
                float flicker = 0.08 * sin(7.4 * sunlight.w) + 0.05 * sin(11.3 * sunlight.w + world_pos.x * 5.0);
                direct += vec3(0.38, 0.20, 0.05) * fire * (1.0 + flicker);
            } else if (sunlight.z == 8.0 || sunlight.z == 9.0 || sunlight.z == 10.0) {
                direct = vec3(0.92, 1.08, 1.26);
                if (sunlight.z == 9.0) shade = vec3(0.42, 0.48, 0.81);
                if (sunlight.z == 10.0) direct = vec3(0.98, 0.91, 0.87);
            }
            lit = albedo * (shade * light.x + direct * key) + spec_col * 0.5;
            lit += albedo * is_emitter * 0.12;
        }
    }
    color = vec4(lit, alpha);
    // Negative depth tags sprites (Ark, NPCs, floating sign/banner text) so DoF keeps them razor-sharp.
    depth = is_sprite ? -view_depth : view_depth;
}
