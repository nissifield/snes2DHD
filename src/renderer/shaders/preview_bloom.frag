#version 450

layout(location = 0) in vec2 texcoord;
layout(location = 0) out vec4 color;
layout(set = 2, binding = 0) uniform sampler2D src_image;
layout(set = 3, binding = 0, std140) uniform BloomSettings {
    vec4 params; // xy = blur step direction in UV space, z = threshold, w = mode (0=extract, 1=blur)
};

vec3 extract_bright(vec3 c, float threshold) {
    float peak = max(max(c.r, c.g), c.b);
    float knee = 0.25;
    float soft = clamp(peak - threshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 1e-5);
    float contrib = max(peak - threshold, soft) / max(peak, 1e-5);
    return max(c * contrib, vec3(0.0));
}

void main() {
    if (params.w < 0.5) {
        vec2 d = params.xy;
        vec3 s = (texture(src_image, texcoord + vec2(-d.x, -d.y)).rgb
                + texture(src_image, texcoord + vec2( d.x, -d.y)).rgb
                + texture(src_image, texcoord + vec2(-d.x,  d.y)).rgb
                + texture(src_image, texcoord + vec2( d.x,  d.y)).rgb) * 0.25;
        color = vec4(extract_bright(s, params.z), 1.0);
        return;
    }

    vec2 step_uv = params.xy;
    vec3 acc = texture(src_image, texcoord).rgb * 0.22702703;
    acc += (texture(src_image, texcoord + step_uv * 1.38461538).rgb
          + texture(src_image, texcoord - step_uv * 1.38461538).rgb) * 0.31621622;
    acc += (texture(src_image, texcoord + step_uv * 3.23076923).rgb
          + texture(src_image, texcoord - step_uv * 3.23076923).rgb) * 0.07027027;
    color = vec4(acc, 1.0);
}
