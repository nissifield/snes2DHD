#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in float view_depth;
layout(set = 2, binding = 0) uniform sampler2D image;
layout(set = 3, binding = 0, std140) uniform DrawSettings {
    vec4 light;
    vec4 flags;
};

layout(location = 0) out vec4 color;
layout(location = 1) out float depth;

void main() {
    vec4 texel = texture(image, flags.w > 0.0 ? fract(texcoord) : texcoord);
    if (flags.z == 0.0) {
        color = vec4(texel.rgb, 1.0);
        depth = 0.0;
        return;
    }

    if (flags.x > 0.0) {
        if (round(texel.a * 255.0) != flags.x) discard;
        texel.a = 1.0;
    }
    if (texel.a == 0.0) discard;

    float diffuse = max(dot(normalize(world_normal), -normalize(light.yzw)), 0.0);
    float intensity = mix(light.x, 1.0, diffuse);
    color = flags.y > 0.0 ? vec4(0.0, 0.0, 0.0, texel.a * 0.42)
                          : vec4(texel.rgb * intensity, texel.a);
    depth = view_depth;
}
