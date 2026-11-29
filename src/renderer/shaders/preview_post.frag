#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 color;
layout(set = 2, binding = 0) uniform sampler2D scene_color;
layout(set = 2, binding = 1) uniform sampler2D scene_depth;
layout(set = 3, binding = 0, std140) uniform PostSettings {
    vec4 effects;
};

vec3 bright(vec3 rgb) {
    float peak = max(max(rgb.r, rgb.g), rgb.b);
    return rgb * max((peak - 0.7) / 0.3, 0.0);
}

void main() {
    vec3 rgb = texture(scene_color, texcoord).rgb;
    if (effects.w == 0.0) {
        color = vec4(rgb, 1.0);
        return;
    }

    vec2 texel_size = 1.0 / vec2(textureSize(scene_color, 0));
    if (effects.y > 0.0 || effects.z > 0.0) {
        float depth = texture(scene_depth, texcoord).r;
        float focus = texture(scene_depth, vec2(0.5)).r;
        float depth_error = (depth > 0.0 && focus > 0.0) ? abs(depth - focus) : 0.0;
        float tilt = smoothstep(0.12, 0.5, abs(texcoord.y - 0.5));
        float blur = clamp(effects.y * depth_error * 0.2 + effects.z * tilt, 0.0, 1.0);
        vec2 r = texel_size * (1.0 + 5.0 * blur);
        vec3 soft = (texture(scene_color, texcoord + vec2(r.x, 0.0)).rgb
                   + texture(scene_color, texcoord - vec2(r.x, 0.0)).rgb
                   + texture(scene_color, texcoord + vec2(0.0, r.y)).rgb
                   + texture(scene_color, texcoord - vec2(0.0, r.y)).rgb) * 0.25;
        rgb = mix(rgb, soft, blur);
    }
    if (effects.x > 0.0) {
        vec2 r = texel_size * 3.0;
        vec3 glow = bright(texture(scene_color, texcoord + vec2(r.x, 0.0)).rgb)
                  + bright(texture(scene_color, texcoord - vec2(r.x, 0.0)).rgb)
                  + bright(texture(scene_color, texcoord + vec2(0.0, r.y)).rgb)
                  + bright(texture(scene_color, texcoord - vec2(0.0, r.y)).rgb);
        rgb += effects.x * 0.0625 * glow;
    }
    color = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}
