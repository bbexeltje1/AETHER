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
    vec4 body_rotation_xyzw;
} frame;

// Rotate by a unit quaternion (x, y, z, w). Cheaper than uploading a matrix
// and keeps the push-constant block below Vulkan's 128-byte minimum.
vec3 rotate_by_quaternion(vec4 q, vec3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

void main() {
    vec3 rotated_local = rotate_by_quaternion(frame.body_rotation_xyzw, local_position_m);
    vec3 relative_position = frame.patch_origin_relative_m.xyz + rotated_local;
    gl_Position = frame.view_projection * vec4(relative_position, 1.0);
    world_normal = normalize(rotate_by_quaternion(frame.body_rotation_xyzw, local_normal));
    direction = normalize(rotate_by_quaternion(frame.body_rotation_xyzw, terrain_direction));
    normalized_height = terrain_height_normalized;
}
