#version 450

layout(location = 0) in vec3 local_position_m;
layout(location = 1) in vec3 local_normal;
layout(location = 2) in vec3 terrain_direction;
layout(location = 3) in float terrain_height_normalized;
layout(location = 0) out vec3 world_normal;
layout(location = 1) out vec3 direction;
layout(location = 2) out float normalized_height;

layout(push_constant) uniform TerrainFrame {
    mat4 view_projection;
    vec4 patch_origin_relative_m;
    vec4 light_direction_and_height_scale;
} frame;

void main() {
    vec3 relative_position = frame.patch_origin_relative_m.xyz + local_position_m;
    gl_Position = frame.view_projection * vec4(relative_position, 1.0);
    world_normal = normalize(local_normal);
    direction = normalize(terrain_direction);
    normalized_height = terrain_height_normalized;
}
