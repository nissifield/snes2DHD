#version 450

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 normal;
layout(set = 1, binding = 0, std140) uniform Camera {
    mat4 view_projection;
};

layout(location = 0) out vec2 texcoord;
layout(location = 1) out vec3 world_normal;
layout(location = 2) out float view_depth;
layout(location = 3) out vec3 world_pos;

void main() {
    gl_Position = view_projection * vec4(position, 1.0);
    texcoord = uv;
    world_normal = normal;
    view_depth = gl_Position.w;
    world_pos = position;
}
