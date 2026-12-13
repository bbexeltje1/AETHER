#version 450

layout(location = 0) in vec3 world_normal;
layout(location = 1) in vec3 direction;
layout(location = 2) in float normalized_height;
layout(location = 0) out vec4 out_color;

layout(push_constant) uniform TerrainFrame {
    mat4 view_projection;
    vec4 patch_origin_relative_m;
    vec4 light_direction_and_height_scale;
    vec4 body_rotation_xyzw;
} frame;

void main() {
    vec3 n = normalize(world_normal);
    vec3 sun = normalize(frame.light_direction_and_height_scale.xyz);
    float slope = 1.0 - max(dot(n, normalize(direction)), 0.0);
    float elevation = clamp(normalized_height * 0.5 + 0.5, 0.0, 1.0);
    vec3 lowland = vec3(0.12, 0.24, 0.17);
    vec3 highland = vec3(0.39, 0.34, 0.27);
    vec3 rock = vec3(0.42, 0.40, 0.36);
    vec3 albedo = mix(lowland, highland, smoothstep(0.28, 0.72, elevation));
    albedo = mix(albedo, rock, smoothstep(0.18, 0.55, slope));
    float diffuse = 0.14 + 0.86 * max(dot(n, sun), 0.0);
    out_color = vec4(albedo * diffuse, 1.0);
}
